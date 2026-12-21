#include <math.h>
#include <stdio.h>
#include <stdarg.h>
#include "bsp_chassis.h"

static ChassisState_T s_State;

/* 目标轮速 m/s，由 SetVelocity 逆解得到 */
static float s_TargetWheelMps[2];

/* 底盘目标速度，仅用于回读 */
static float s_TargetLinear  = 0.0f;
static float s_TargetAngular = 0.0f;

/* 速度环状态 */
static float s_Integral[2];
static float s_OutputPercent[2];

/* 上一次采样时刻与使能标志 */
static uint64_t s_LastUs  = 0U;
static uint8_t  s_Active  = 0U;
static uint8_t  s_Started = 0U;

/*
 * 每米计数，左右轮各一份。
 *
 * 原来只用 countsPerMeter[0] 给两个轮子共用，参数区里 [1] 形同虚设。
 * 左右轮胎压、磨损、甚至编码器磁环比都不可能完全一致，共用一个值的结果是
 * 直线跑偏被速度环"照单全收"，odom 的航向会一路缓慢漂。分开存才谈得上标定。
 * 参数区对应 countsPerMeter[CHASSIS_LEFT] / [CHASSIS_RIGHT]，
 * 哪个是 0 哪个退回理论值。
 */
static float s_CountsPerMeter[2] = { CHASSIS_COUNTS_PER_METER, CHASSIS_COUNTS_PER_METER };
static uint8_t s_Calibrated = 0U;

/* 上一拍安全闸是否开放，用于检测 0 -> 1 的恢复边沿 */
static uint8_t s_SafetyOk = 1U;

/* 控制源与上位机心跳 */
static ChassisSource_T s_Source       = CHASSIS_SRC_LOCAL;
static uint64_t        s_HostLastUs   = 0U;
static uint32_t        s_HostTimeouts = 0U;

/* 校准报告缓冲：底盘任务跑在 TIM6 中断里，不能直接串口打印。
   状态机把结果写进这里，由 Chassis_PollReport() 在主循环发出去。 */
#define CHASSIS_REPORT_SIZE     768U

static char     s_RptBuf[CHASSIS_REPORT_SIZE];
static uint16_t s_RptLen     = 0U;
static uint8_t  s_RptCom     = 0U;
static uint8_t  s_RptPending = 0U;

/**
  * @brief  取某一路的编码器符号
  * @param  index 0=左 1=右
  * @retval +1 或 -1
  * @note   编码器极性与电机方向分开标定：电机反接改 motorDir，编码器 A/B 相序反了
  *         改 encoderSign，两者互不牵连。默认值是 -motorDir，只是常见情形下的起点。
  */
static float Chassis_EncoderSign(uint8_t index)
{
    const Param_T *p = Param_Get();

    if (index >= PARAM_MOTOR_COUNT)
    {
        return 1.0f;
    }
    return (p->encoderSign[index] < 0) ? -1.0f : 1.0f;
}

/**
  * @brief  从参数区刷新换算常数
  * @param  无
  * @retval 无
  * @note   参数区的每米计数为 0 时退回理论值，并标记为未标定，
  *         保证速度不至于因为漏标定而恒为 0。
  */
static void Chassis_LoadCalibration(void)
{
    const Param_T *p = Param_Get();
    float   cpm;
    uint8_t i;
    uint8_t any;

    any = 0U;
    for (i = 0U; i < 2U; i++)
    {
        cpm = p->countsPerMeter[i];
        if (cpm < 1.0f)
        {
            s_CountsPerMeter[i] = CHASSIS_COUNTS_PER_METER;
        }
        else
        {
            s_CountsPerMeter[i] = cpm;
            any = 1U;
        }
    }

    /* 严格说是"任一轮标过就算标过"：单轮标定虽然不完美，
       但总比整份当未标定、让人重跑一遍强 */
    s_Calibrated = any;
}

/**
  * @brief  读两路编码器增量并换算成轮速
  * @param  dtSec 实际采样间隔，单位秒
  * @retval 无
  */
static void Chassis_UpdateWheelSpeed(float dtSec)
{
    uint8_t i;
    int16_t counts;

    for (i = 0U; i < 2U; i++)
    {
        /* Encoder_GetCounter() 读后清零，每次调用得到的就是本周期增量 */
        counts = Encoder_GetCounter((EncoderSelect_T)i);

        s_State.lastCounts[i] = counts;
        s_State.wheelMps[i] = (float)counts * Chassis_EncoderSign(i)
                               / (s_CountsPerMeter[i] * dtSec);
    }
}

/**
  * @brief  由轮速做运动学正解，并推进航迹推算
  * @param  dtSec 实际采样间隔，单位秒
  * @retval 无
  */
static void Chassis_UpdateKinematics(float dtSec)
{
    float vLeft  = s_State.wheelMps[CHASSIS_LEFT];
    float vRight = s_State.wheelMps[CHASSIS_RIGHT];
    float dYaw;

    s_State.linearMps  = (vLeft + vRight) * 0.5f;
    s_State.angularRps = (vRight - vLeft) / CHASSIS_WHEEL_BASE_M;

    dYaw = s_State.angularRps * dtSec;
    s_State.odomYaw += dYaw;

    /* 航向归一到 (-pi, pi]：不限幅的话绕几圈后数值涨到几百弧度，
       float 在 100 rad 附近的有效位只剩 1e-5，cos/sin 的相位精度跟着掉。
       里程 odomX/odomY 是绝对位置，不归零。 */
    while (s_State.odomYaw > CHASSIS_PI)
    {
        s_State.odomYaw -= CHASSIS_TWO_PI;
    }
    while (s_State.odomYaw < -CHASSIS_PI)
    {
        s_State.odomYaw += CHASSIS_TWO_PI;
    }

    /* 用航向中点积分，比直接用起始航向少一半离散误差 */
    s_State.odomX += s_State.linearMps * cosf(s_State.odomYaw - dYaw * 0.5f) * dtSec;
    s_State.odomY += s_State.linearMps * sinf(s_State.odomYaw - dYaw * 0.5f) * dtSec;

    s_State.distanceM += (fabsf(vLeft) + fabsf(vRight)) * 0.5f * dtSec;
}

/**
  * @brief  单轮速度环：前馈 + PI
  * @param  index  轮序
  * @param  dtSec  实际采样间隔
  * @retval 输出占空比百分比，-100 ~ 100
  */
static float Chassis_SpeedLoop(uint8_t index, float dtSec)
{
    const Param_T *p = Param_Get();
    float target = s_TargetWheelMps[index];
    float actual = s_State.wheelMps[index];
    float err = target - actual;
    float out;
    float trial;
    float feedforward;
    uint16_t deadZone;

    /* 前馈只补偿标定过的启转死区，未标定（0）就不加，避免引入未测量值。
       注意 target 为 0 时绝不能加：原地转向的内轮目标就是 0，
       若按"target >= 0 走正向死区"，内轮反而会拿到一个正的占空比往前爬。 */
    deadZone = 0U;
    if (target > 0.0f)
    {
        deadZone = p->deadZone[index][0];
    }
    else if (target < 0.0f)
    {
        deadZone = p->deadZone[index][1];
    }
    feedforward = ((float)deadZone * 0.1f) * ((target > 0.0f) ? 1.0f : ((target < 0.0f) ? -1.0f : 0.0f));

    /* 先用"上一拍的积分 + 本拍增量"试算，判断是否会饱和，
       饱和且误差还在把输出往同方向推时就冻结积分（clamping anti-windup）。
       只做积分限幅是不够的：Kp=100、Ki=400 时 0.5 的积分上限足以产生 200% 的输出，
       车轮真被卡住时会一直顶在饱和里，松开的瞬间冲出去。 */
    trial = s_Integral[index] + (err * dtSec);
    if (trial > CHASSIS_INTEGRAL_LIMIT)
    {
        trial = CHASSIS_INTEGRAL_LIMIT;
    }
    else if (trial < -CHASSIS_INTEGRAL_LIMIT)
    {
        trial = -CHASSIS_INTEGRAL_LIMIT;
    }

    out = (p->speedKp * err) + (p->speedKi * trial) + feedforward;

    if (((out > 100.0f) && (err > 0.0f)) || ((out < -100.0f) && (err < 0.0f)))
    {
        /* 饱和且误差同向：保留旧积分，不再累加 */
    }
    else
    {
        s_Integral[index] = trial;
    }

    out = (p->speedKp * err) + (p->speedKi * s_Integral[index]) + feedforward;

    if (out > 100.0f)       { out = 100.0f; }
    else if (out < -100.0f) { out = -100.0f; }

    return out;
}

/* ==================== 速度环自动校准 ==================== */

/*
 * 开环阶跃辨识，不做继电振荡。
 *
 * 前提：车轮架空。校准时逐轮单独驱动，另一轮保持 0 输出；
 *       架空状态下整车不动，也不会有跑偏风险。
 *
 * 流程（A 左轮先做，再做 B 右轮）：
 *   1. 正向死区：占空比每次加 2%，每档保持 100ms，记录车轮起转的那一档；
 *   2. 反向死区：同上，负方向；
 *   3. 低频点：占空比取 死区值 + 20%，等速度稳定，记 (uLow, vLow)；
 *   4. 高频点：占空比取 死区值 + 45%，等速度稳定，记 (uHigh, vHigh)。
 *
 * 两点法求增益可以抵掉死区偏置，不必先减死区再算：
 *   K = (vHigh - vLow) / (uHigh - uLow)        单位 (m/s)/%
 *
 * 再用 lambda 整定换算 PI：
 *   Kp = 1 / K                                 单位 %/(m/s)，环路增益取 1
 *   Ki = Kp / tau                              积分时间取 tau
 *
 * tau 不现场辨识。这类小电机加 30:1 减速箱的时间常数集中在 0.1~0.3s，
 * 而 Ki 对 tau 是一比一关系，tau 差一倍只影响收敛快慢、不影响稳定性，
 * 为它加一套轨迹缓存不划算，直接用固定值。
 *
 * 全程非阻塞：由 Chassis_Step() 每 20ms 推进一步，不占命令解析的前台时间，
 * 超声波、按键、急停在此期间照常响应。
 */

#define CAL_DEAD_STEP_PCT       2       /* 死区扫描每档步长 */
#define CAL_DEAD_HOLD_TICKS     5       /* 每档保持 5 拍 = 100ms */
#define CAL_DEAD_MAX_PCT        40      /* 死区扫描上限，超过判定为卡死 */
#define CAL_MOVE_THRESH_MPS     0.02f   /* 判定起转的速度阈值 */
#define CAL_MOVE_CONFIRM        3       /* 连续 3 拍超阈值才认 */
#define CAL_GAIN_LOW_OFFSET     20      /* 低频点相对死区的偏移 */
#define CAL_GAIN_HIGH_OFFSET    45      /* 高频点相对死区的偏移 */
#define CAL_GAIN_MAX_PCT        70      /* 高频点占空比上限 */
#define CAL_SETTLE_MIN_TICKS    20      /* 至少等 0.4s 再判稳态 */
#define CAL_SETTLE_MAX_TICKS    75      /* 最多等 1.5s，超时按当前值收 */
#define CAL_SETTLE_DV_MPS       0.005f  /* 相邻两拍速度变化小于此值算稳定 */
#define CAL_TIMEOUT_TICKS       1400    /* 总超时 28s */
#define CAL_TAU_FALLBACK_S      0.25f   /* 时间常数固定值，见上文说明 */
#define CAL_KP_MIN              20.0f
#define CAL_KP_MAX              1000.0f
#define CAL_KI_MIN              50.0f
#define CAL_KI_MAX              20000.0f
/*
 * 死区扫描失败时写 0（= 未标定），而不是写一个 15% 的"保守值"。
 * 写入未测量值的后果：速度环前馈会按 15% 硬顶，而真实死区可能只有 8%，
 * 于是零附近的每一拍都被多推 7%，表现为低速顿挫、停车后还往前挪一点。
 * 0 的语义是"没量过，别用"，和 SpeedLoop 里 deadZone > 0 才加前馈一致。
 */

/**
  * @brief  底盘标定流程状态枚举
  */
typedef enum __CalState_T
{
    CAL_STATE_IDLE = 0,
    CAL_STATE_DEAD_FWD,
    CAL_STATE_DEAD_REV,
    CAL_STATE_GAIN_LOW,
    CAL_STATE_GAIN_HIGH
} CalState_T;

static CalState_T s_CalState    = CAL_STATE_IDLE;
static uint8_t    s_CalWheel    = 0U;
static int16_t    s_CalDuty     = 0;
static uint16_t   s_CalTicks    = 0U;   /* 当前阶段已过拍数 */
static uint16_t   s_CalTotal    = 0U;   /* 总拍数，用于超时 */
static uint8_t    s_CalConfirm  = 0U;
static uint8_t    s_CalSettle   = 0U;
static float      s_CalLastV    = 0.0f;
static float      s_CalVLow     = 0.0f;
static float      s_CalVHigh    = 0.0f;
static uint16_t   s_CalULow     = 0U;
static uint16_t   s_CalUHigh    = 0U;
static float      s_CalDeadFwd[2];
static float      s_CalDeadRev[2];
static float      s_CalGain[2];
static uint8_t    s_CalOk[2];
static uint8_t    s_CalReportCom   = 0U;
static uint8_t    s_CalReportValid = 0U;

/**
  * @brief  向校准报告缓冲追加一段格式化文本
  * @param  format 格式串，与 printf 一致
  * @note   缓冲写满后丢弃后续内容。报告长度约 400 字节，正常不会触发。
  */
static void Cal_Rpt(const char *format, ...)
{
    va_list arg;
    int written;

    if (s_RptLen >= (uint16_t)(CHASSIS_REPORT_SIZE - 1U))
    {
        return;
    }

    va_start(arg, format);
    written = vsnprintf(&s_RptBuf[s_RptLen],
                        (size_t)(CHASSIS_REPORT_SIZE - s_RptLen), format, arg);
    va_end(arg);

    if (written > 0)
    {
        s_RptLen = (uint16_t)(s_RptLen + (uint16_t)written);
        if (s_RptLen >= (uint16_t)CHASSIS_REPORT_SIZE)
        {
            s_RptLen = (uint16_t)(CHASSIS_REPORT_SIZE - 1U);
        }
    }
}

/**
  * @brief  向报告缓冲追加一个带三位小数的浮点，避开 %f
  */
static void Cal_Rpt3(const char *label, float value)
{
    int32_t milli = (int32_t)(value * 1000.0f);
    int32_t absMilli = (milli < 0) ? -milli : milli;

    Cal_Rpt("%s%s%ld.%03ld", label, (milli < 0) ? "-" : "",
            (long)(absMilli / 1000), (long)(absMilli % 1000));
}

/**
  * @brief  开始一份新报告
  */
static void Cal_RptBegin(uint8_t com)
{
    s_RptLen   = 0U;
    s_RptBuf[0] = '\0';
    s_RptCom    = com;
}

/**
  * @brief  报告写完，标记待发送
  */
static void Cal_RptEnd(void)
{
    s_RptPending = 1U;
}

/**
  * @brief  只驱动当前标定的这一路，另一路保持 0
  * @param  duty 占空比百分比，-100 ~ 100
  */
static void Chassis_CalibDrive(int16_t duty)
{
    uint8_t other = (uint8_t)(1U - s_CalWheel);

    (void)Motor_SetPercent((MotorSelect_T)s_CalWheel, (float)duty);
    (void)Motor_SetPercent((MotorSelect_T)other, 0.0f);
}

/**
  * @brief  切到指定阶段并清零该阶段的计时
  */
static void Chassis_CalibGoto(CalState_T next, int16_t duty)
{
    s_CalState   = next;
    s_CalDuty    = duty;
    s_CalTicks   = 0U;
    s_CalConfirm = 0U;
    s_CalSettle  = 0U;
    s_CalLastV   = 0.0f;
    Chassis_CalibDrive(duty);
}

/**
  * @brief  收尾：算参数、写进参数区、打印结论
  * @param  aborted 非 0 表示中途失败
  * @param  reason  失败原因
  */
static void Chassis_CalibFinish(const char *reason)
{
    Param_T *p = Param_Working();
    float gainSum = 0.0f;
    uint8_t gainCount = 0U;
    uint8_t i;

    Motor_Stop();

    /* 本函数可能运行在 TIM6 中断里，报告一律先写缓冲 */
    Cal_RptBegin(s_CalReportCom);

    if (reason != 0)
    {
        Cal_Rpt("\r\n校准中止：%s\r\n", reason);
        Cal_Rpt("参数区未改动。\r\n");
        s_CalState       = CAL_STATE_IDLE;
        s_CalReportValid = 0U;
        Cal_RptEnd();
        return;
    }

    for (i = 0U; i < 2U; i++)
    {
        if (s_CalOk[i] != 0U)
        {
            gainSum += s_CalGain[i];
            gainCount++;
        }

        /* 死区按 0.1% 为单位存入参数区，供速度环做前馈 */
        p->deadZone[i][0] = (uint16_t)(s_CalDeadFwd[i] * 10.0f + 0.5f);
        p->deadZone[i][1] = (uint16_t)(s_CalDeadRev[i] * 10.0f + 0.5f);
    }

    Cal_Rpt("\r\n==== 速 度 环 校 准 结 果 ====\r\n");
    Cal_Rpt("  轮  正转死区  反转死区  增益(m/s per %%)\r\n");
    for (i = 0U; i < 2U; i++)
    {
        Cal_Rpt("  %c   ", (char)('A' + i));
        Cal_Rpt3("", s_CalDeadFwd[i]);
        Cal_Rpt("%%   ");
        Cal_Rpt3("", s_CalDeadRev[i]);
        Cal_Rpt("%%   ");
        if (s_CalOk[i] != 0U)
        {
            Cal_Rpt3("", s_CalGain[i] * 1000.0f);
            Cal_Rpt("e-3\r\n");
        }
        else
        {
            Cal_Rpt("测量失败\r\n");
        }
    }

    if (gainCount == 0U)
    {
        Cal_Rpt("两轮增益都没测出来，速度环参数保持原值。\r\n");
        s_CalState = CAL_STATE_IDLE;
        Cal_RptEnd();
        return;
    }

    /* 两轮取平均做一套 PI，因为参数区只存一组增益 */
    {
        float kAvg = gainSum / (float)gainCount;
        float kp;
        float ki;

        kp = 1.0f / kAvg;
        if (kp < CAL_KP_MIN) { kp = CAL_KP_MIN; }
        if (kp > CAL_KP_MAX) { kp = CAL_KP_MAX; }

        ki = kp / CAL_TAU_FALLBACK_S;
        if (ki < CAL_KI_MIN) { ki = CAL_KI_MIN; }
        if (ki > CAL_KI_MAX) { ki = CAL_KI_MAX; }

        p->speedKp = kp;
        p->speedKi = ki;

        Cal_Rpt3("  Kp = ", kp);
        Cal_Rpt(" %%/ (m/s)\r\n");
        Cal_Rpt3("  Ki = ", ki);
        Cal_Rpt(" %%/ (m/s*s)  (tau 取 %.2f s 固定值)\r\n",
                (double)CAL_TAU_FALLBACK_S);
    }

    Cal_Rpt("结果只写进了 RAM。确认可用后再发 param save 固化。\r\n");
    Cal_Rpt("下一步：motor 0.1 0 看实测速度跟不跟得上，跟不上就手工微调 Kp/Ki。\r\n");

    s_CalState       = CAL_STATE_IDLE;
    s_CalReportValid = 0U;
    Cal_RptEnd();
}

/**
  * @brief  推进校准状态机，由 Chassis_Step() 每拍调用一次
  */
static void Chassis_CalibStep(void)
{
    float v;

    if (s_CalState == CAL_STATE_IDLE)
    {
        return;
    }

    s_CalTicks++;
    s_CalTotal++;

    if (s_CalTotal > CAL_TIMEOUT_TICKS)
    {
        Chassis_CalibFinish("总超时");
        return;
    }
    if (Safety_IsMotorEnabled() == 0U)
    {
        Chassis_CalibFinish("安全闸未开放（使能开关关闭或急停锁存）");
        return;
    }

    v = s_State.wheelMps[s_CalWheel];

    /* 只保存前两个轮子的测量结果，i 越界保护 */
    if (s_CalWheel > 1U)
    {
        Chassis_CalibFinish("轮序异常");
        return;
    }

    switch (s_CalState)
    {
    case CAL_STATE_DEAD_FWD:
    {
        if ((s_CalTicks % CAL_DEAD_HOLD_TICKS) == 0U)
        {
            s_CalDuty = (int16_t)(s_CalDuty + CAL_DEAD_STEP_PCT);
            if (s_CalDuty > CAL_DEAD_MAX_PCT)
            {
                s_CalDeadFwd[s_CalWheel] = 0.0f;
                s_CalOk[s_CalWheel] = 0U;
                Chassis_CalibGoto(CAL_STATE_DEAD_REV, 0);
                break;
            }
            Chassis_CalibDrive(s_CalDuty);
        }

        if (v > CAL_MOVE_THRESH_MPS)
        {
            if (++s_CalConfirm >= CAL_MOVE_CONFIRM)
            {
                s_CalDeadFwd[s_CalWheel] = (float)s_CalDuty;
                Chassis_CalibGoto(CAL_STATE_DEAD_REV, 0);
            }
        }
        else
        {
            s_CalConfirm = 0U;
        }
        break;
    }

    case CAL_STATE_DEAD_REV:
    {
        if ((s_CalTicks % CAL_DEAD_HOLD_TICKS) == 0U)
        {
            s_CalDuty = (int16_t)(s_CalDuty - CAL_DEAD_STEP_PCT);
            if (s_CalDuty < -CAL_DEAD_MAX_PCT)
            {
                s_CalDeadRev[s_CalWheel] = 0.0f;
                Chassis_CalibGoto(CAL_STATE_GAIN_LOW,
                                  (int16_t)(s_CalDeadFwd[s_CalWheel] + (float)CAL_GAIN_LOW_OFFSET));
                break;
            }
            Chassis_CalibDrive(s_CalDuty);
        }

        if (v < -CAL_MOVE_THRESH_MPS)
        {
            if (++s_CalConfirm >= CAL_MOVE_CONFIRM)
            {
                s_CalDeadRev[s_CalWheel] = (float)(-s_CalDuty);
                Chassis_CalibGoto(CAL_STATE_GAIN_LOW,
                                  (int16_t)(s_CalDeadFwd[s_CalWheel] + (float)CAL_GAIN_LOW_OFFSET));
            }
        }
        else
        {
            s_CalConfirm = 0U;
        }
        break;
    }

    case CAL_STATE_GAIN_LOW:
    {
        /* 进入本阶段时 Goto 已经把占空比设好，这里只等稳态 */
        if (s_CalTicks > CAL_SETTLE_MIN_TICKS)
        {
            uint8_t settled = (fabsf(v - s_CalLastV) < CAL_SETTLE_DV_MPS) ? 1U : 0U;

            if ((settled != 0U) || (s_CalTicks > CAL_SETTLE_MAX_TICKS))
            {
                int16_t uHigh = (int16_t)(s_CalDeadFwd[s_CalWheel] + (float)CAL_GAIN_HIGH_OFFSET);

                s_CalVLow = v;
                s_CalULow = (uint16_t)s_CalDuty;

                if (uHigh > CAL_GAIN_MAX_PCT)
                {
                    uHigh = CAL_GAIN_MAX_PCT;
                }
                /* 低频点已经高于上限时无斜率可测，直接放弃这一路的增益 */
                if (uHigh <= (int16_t)s_CalULow)
                {
                    s_CalGain[s_CalWheel] = 0.0f;
                    s_CalOk[s_CalWheel]   = 0U;
                    uHigh = (int16_t)(s_CalULow);
                }

                Chassis_CalibGoto(CAL_STATE_GAIN_HIGH, uHigh);
                break;
            }
        }
        s_CalLastV = v;
        break;
    }

    case CAL_STATE_GAIN_HIGH:
    {
        if (s_CalTicks > CAL_SETTLE_MIN_TICKS)
        {
            uint8_t settled = (fabsf(v - s_CalLastV) < CAL_SETTLE_DV_MPS) ? 1U : 0U;

            if ((settled != 0U) || (s_CalTicks > CAL_SETTLE_MAX_TICKS))
            {
                s_CalVHigh = v;
                s_CalUHigh = (uint16_t)s_CalDuty;

                /* 两点法：偏置被差分抵掉，只剩斜率 */
                if ((s_CalUHigh > s_CalULow) && ((s_CalVHigh - s_CalVLow) > 0.005f))
                {
                    s_CalGain[s_CalWheel] = (s_CalVHigh - s_CalVLow) /
                                            (float)(s_CalUHigh - s_CalULow);
                    s_CalOk[s_CalWheel] = 1U;
                }
                else
                {
                    s_CalGain[s_CalWheel] = 0.0f;
                    s_CalOk[s_CalWheel] = 0U;
                }

                /* 本轮做完，换下一轮；两轮都做完就收尾 */
                if (s_CalWheel == 0U)
                {
                    s_CalWheel = 1U;
                    s_CalVLow = 0.0f;
                    s_CalVHigh = 0.0f;
                    Chassis_CalibGoto(CAL_STATE_DEAD_FWD, 0);
                }
                else
                {
                    Chassis_CalibFinish(0);
                }
                break;
            }
        }
        s_CalLastV = v;
        break;
    }

    default:
    {
        Chassis_CalibFinish("状态异常");
        break;
    }
    }
}

/**
  * @brief  启动底盘速度环标定
  * @param  reportCom 标定报告输出串口
  * @return 1=已启动，0=正被遥控占用
  */
uint8_t Chassis_CalibStart(uint8_t reportCom)
{
    uint8_t i;

    if (s_CalState != CAL_STATE_IDLE)
    {
        return 3U;          /* 已在标定中 */
    }
    if (s_Active != 0U)
    {
        return 1U;          /* 车正在按速度指令运行 */
    }
    if (Safety_IsMotorEnabled() == 0U)
    {
        return 2U;          /* 使能开关关闭或急停锁存 */
    }

    for (i = 0U; i < 2U; i++)
    {
        s_CalDeadFwd[i] = 0.0f;
        s_CalDeadRev[i] = 0.0f;
        s_CalGain[i]    = 0.0f;
        s_CalOk[i]      = 0U;
    }

    s_CalWheel       = 0U;
    s_CalTotal       = 0U;
    s_CalReportCom   = reportCom;
    s_CalReportValid = 1U;

    Chassis_CalibGoto(CAL_STATE_DEAD_FWD, 0);

    return 0U;
}

/**
  * @brief  中止当前标定
  * @return 无返回值
  */
void Chassis_CalibAbort(void)
{
    if (s_CalState == CAL_STATE_IDLE)
    {
        return;
    }

    if (s_CalReportValid != 0U)
    {
        Chassis_CalibFinish("被主动中止");
    }
    else
    {
        Motor_Stop();
        s_CalState = CAL_STATE_IDLE;
    }
}

/**
  * @brief  判断是否处于标定中
  * @return 1=标定中，0=否
  */
uint8_t Chassis_IsCalibrating(void)
{
    return (s_CalState == CAL_STATE_IDLE) ? 0U : 1U;
}

/**
  * @brief  初始化差速底盘：加载标定参数与里程清零
  * @return 无返回值
  */
void Chassis_Init(void)
{
    uint8_t i;

    for (i = 0U; i < 2U; i++)
    {
        s_TargetWheelMps[i] = 0.0f;
        s_Integral[i]       = 0.0f;
        s_OutputPercent[i]  = 0.0f;
    }

    Memory_Set(&s_State, 0, sizeof(s_State));

    s_TargetLinear  = 0.0f;
    s_TargetAngular = 0.0f;
    s_Active  = 0U;
    s_Started = 1U;

    Chassis_LoadCalibration();

    /* 上电时记下当前安全状态，避免开机第一拍照样触发一次"恢复边沿" */
    s_SafetyOk = (Safety_IsMotorEnabled() != 0U) ? 1U : 0U;

    /* 清掉上电前残留的计数，否则第一拍会出现一个假的速度尖峰 */
    (void)Encoder_GetCounter(ENCODER_A);
    (void)Encoder_GetCounter(ENCODER_B);
    Encoder_Clear();

    s_LastUs = Timer_GetUsTicks();
}

/**
  * @brief  底盘速度环步进，由 20 ms 硬实时任务调用
  * @return 无返回值
  */
void Chassis_Step(void)
{
    uint64_t nowUs;
    uint32_t dtUs;
    float dtSec;
    uint8_t i;
    uint8_t safeNow;

    if (s_Started == 0U)
    {
        return;
    }

    nowUs = Timer_GetUsTicks();
    dtUs  = (uint32_t)Timer_GetDiffUs(s_LastUs);

    /* 由硬实时底盘任务每 CHASSIS_TICK_US 精确调用一次，不再自计时。
       这里只留下限保护：被重复调用（间隔不足半个周期）时忽略，
       避免一拍被算两次，把速度算成两倍 */
    if (dtUs < CHASSIS_TICK_MIN_US)
    {
        return;
    }

    s_LastUs = nowUs;

    /* 间隔过大说明中间被长任务占住了，这一拍不可信：
       照常读掉编码器增量避免累积，但不更新速度和控制 */
    if (dtUs > (CHASSIS_TICK_US * 5U))
    {
        (void)Encoder_GetCounter(ENCODER_A);
        (void)Encoder_GetCounter(ENCODER_B);
        s_State.wheelMps[CHASSIS_LEFT]  = 0.0f;
        s_State.wheelMps[CHASSIS_RIGHT] = 0.0f;
        s_State.linearMps  = 0.0f;
        s_State.angularRps = 0.0f;
        s_State.dtUs = dtUs;

        for (i = 0U; i < 2U; i++)
        {
            s_Integral[i] = 0.0f;
        }
        return;
    }

    dtSec = (float)dtUs * 1e-6f;
    s_State.dtUs = dtUs;
    s_State.countsPerMeter = s_CountsPerMeter[CHASSIS_LEFT];
    s_State.tickCount++;

    Chassis_UpdateWheelSpeed(dtSec);
    Chassis_UpdateKinematics(dtSec);

    /*
     * 安全闸 0 -> 1 的边沿：人刚把使能开关拨回 ON，或者刚长按解除了急停。
     *
     * 必须在这里把目标和运行标志清掉。否则解锁那一拍速度环立刻按"急停前"的
     * 目标闭环输出，车会原样冲出去 —— 这比"停不下来"更常见也更伤人：
     * 人按下急停是因为车在往危险方向走，松手解锁时车却又朝同一方向走了。
     * 解锁后重新发 motor / 推摇杆才动，这是有意为之的二次确认。
     */
    safeNow = (Safety_IsMotorEnabled() != 0U) ? 1U : 0U;
    if ((safeNow != 0U) && (s_SafetyOk == 0U))
    {
        Chassis_Stop();
    }
    s_SafetyOk = safeNow;

    /* ---- 上位机通信看门狗 ----
       时基必须用本地 Timer，不能用帧头里的 timestampMs：那是上位机填的，
       上位机时钟一跳就会误判，而"判早了"意味着车在正常行驶中被刹停。 */
    if (s_Source == CHASSIS_SRC_HOST)
    {
        uint64_t guardUs = (uint64_t)Chassis_GetHostGuardMs() * 1000U;

        if (Timer_GetDiffUs(s_HostLastUs) > guardUs)
        {
            s_HostTimeouts++;
            Chassis_Stop();   /* 内部会把控制源切回 LOCAL，避免恢复瞬间暴冲 */
        }
    }

    /* 校准期间由状态机直接写占空比，不走速度环 */
    if (s_CalState != CAL_STATE_IDLE)
    {
        Chassis_CalibStep();
        return;
    }

    if (s_Active == 0U)
    {
        return;
    }

    /* 安全闸没放开就不做闭环，同时清积分，避免解锁瞬间积分顶满冲出去 */
    if (Safety_IsMotorEnabled() == 0U)
    {
        for (i = 0U; i < 2U; i++)
        {
            s_Integral[i]      = 0.0f;
            s_OutputPercent[i] = 0.0f;
        }
        Motor_Stop();
        return;
    }

    for (i = 0U; i < 2U; i++)
    {
        s_OutputPercent[i] = Chassis_SpeedLoop(i, dtSec);
        (void)Motor_SetPercent((MotorSelect_T)i, s_OutputPercent[i]);
    }
}

/**
  * @brief  主循环调用：把校准报告从内部缓冲发出去
  * @return 无返回值
  */
void Chassis_PollReport(void)
{
    if (s_RptPending == 0U)
    {
        return;
    }

    s_RptPending = 0U;
    UART_SendString((UartPort_T)s_RptCom, s_RptBuf);
}

/**
  * @brief  限幅 + 逆解 + 起步清积分，LOCAL 与 HOST 共用
  * @param  lineMps 线速度 m/s
  * @param  angularRps 角速度 rad/s
  * @retval 无
  * @note   两个控制源的运动学前半段完全一样，只在"谁设的控制源、要不要喂心跳"上分叉。
  *         抄成两份迟早会分叉，所以只留这一份。
  */
static void Chassis_ApplyTarget(float lineMps, float angularRps)
{
    uint8_t  i;
    uint32_t primask;

    if (lineMps > CHASSIS_MAX_LINEAR_MPS)       { lineMps = CHASSIS_MAX_LINEAR_MPS; }
    else if (lineMps < -CHASSIS_MAX_LINEAR_MPS) { lineMps = -CHASSIS_MAX_LINEAR_MPS; }

    if (angularRps > CHASSIS_MAX_ANGULAR_RPS)       { angularRps = CHASSIS_MAX_ANGULAR_RPS; }
    else if (angularRps < -CHASSIS_MAX_ANGULAR_RPS) { angularRps = -CHASSIS_MAX_ANGULAR_RPS; }

    /* 本函数在主循环（命令/手柄）里跑，而 Chassis_Step() 在定时器中断里读这些变量。
       不加临界区的话，中断可能读到"新目标 + 旧 s_Active"或者半更新的两轮目标，
       表现为偶发的一拍抖动。整段只有几条赋值，关中断代价可忽略。 */
    primask = __get_PRIMASK();
    __disable_irq();

    s_TargetLinear  = lineMps;
    s_TargetAngular = angularRps;

    /* 逆解：vL = v - w*L/2，vR = v + w*L/2 */
    s_TargetWheelMps[CHASSIS_LEFT]  = lineMps - (angularRps * CHASSIS_WHEEL_BASE_M * 0.5f);
    s_TargetWheelMps[CHASSIS_RIGHT] = lineMps + (angularRps * CHASSIS_WHEEL_BASE_M * 0.5f);

    /* 从静止起步或大幅改目标时清积分，防止旧的积分量造成过冲 */
    for (i = 0U; i < 2U; i++)
    {
        if (fabsf(s_TargetWheelMps[i] - s_State.wheelMps[i]) > 0.2f)
        {
            s_Integral[i] = 0.0f;
        }
    }

    s_Active = 1U;

    __set_PRIMASK(primask);
}

/**
  * @brief  设置底盘目标速度（本地控制源，无看门狗）
  * @param  lineMps 目标线速度，m/s
  * @param  angularRps 目标角速度，rad/s
  * @return 无返回值
  */
void Chassis_SetVelocity(float lineMps, float angularRps)
{
    /* 本地控制优先：命令、手柄、标定任何一处下发，都一并把控制源切回 LOCAL，
       否则上一次上位机留下的看门狗还会继续跑。 */
    s_Source = CHASSIS_SRC_LOCAL;

    if ((lineMps == 0.0f) && (angularRps == 0.0f))
    {
        Chassis_Stop();
        return;
    }

    Chassis_ApplyTarget(lineMps, angularRps);
}

/**
  * @brief  设置底盘目标速度（上位机控制源，带看门狗）
  * @param  lineMps 目标线速度，m/s
  * @param  angularRps 目标角速度，rad/s
  * @return 无返回值
  */
void Chassis_SetHostVelocity(float lineMps, float angularRps)
{
    s_Source     = CHASSIS_SRC_HOST;
    s_HostLastUs = Timer_GetUsTicks();

    /* 上位机可以把目标设成 0：这时 s_Active 仍为 1、速度环把车按在原地，
       但心跳继续刷新，看门狗不会误判为断线。 */
    Chassis_ApplyTarget(lineMps, angularRps);
}

/**
  * @brief  停止底盘（断输出高阻滑行）
  * @return 无返回值
  */
void Chassis_Stop(void)
{
    uint8_t  i;
    uint32_t primask;

    /* 校准中收到停车，先中止状态机，否则下一拍又被它拉起来 */
    if (s_CalState != CAL_STATE_IDLE)
    {
        Chassis_CalibAbort();
    }

    primask = __get_PRIMASK();
    __disable_irq();

    for (i = 0U; i < 2U; i++)
    {
        s_TargetWheelMps[i] = 0.0f;
        s_Integral[i]       = 0.0f;
        s_OutputPercent[i]  = 0.0f;
    }

    s_TargetLinear  = 0.0f;
    s_TargetAngular = 0.0f;
    s_Active = 0U;

    /* 停车即交出控制权。看门狗触发后如果停在 HOST，上位机恢复发帧的那一瞬间
       车会按最后一帧速度猛地冲出去 —— 比不刹车更危险。 */
    s_Source = CHASSIS_SRC_LOCAL;

    __set_PRIMASK(primask);

    Motor_Stop();
}

/**
  * @brief  参数区改动后刷新每米计数等标定值
  * @return 无返回值
  */
void Chassis_ReloadCalibration(void)
{
    Chassis_LoadCalibration();
}

/**
  * @brief  获取当前底盘状态快照（速度/里程/姿态等）
  * @return 指向状态结构体的只读指针
  */
const ChassisState_T *Chassis_GetState(void)
{
    return &s_State;
}

/**
  * @brief  获取当前目标线速度
  * @return 目标线速度，m/s
  */
float Chassis_GetTargetLinear(void)
{
    return s_TargetLinear;
}

/**
  * @brief  获取当前目标角速度
  * @return 目标角速度，rad/s
  */
float Chassis_GetTargetAngular(void)
{
    return s_TargetAngular;
}

/**
  * @brief  判断底盘是否有非零目标速度
  * @return 1=有速度指令，0=静止
  */
uint8_t Chassis_IsActive(void)
{
    return s_Active;
}

/**
  * @brief  判断每米计数是否来自参数区标定值
  * @return 1=已标定，0=默认值
  */
uint8_t Chassis_IsCalibrated(void)
{
    return s_Calibrated;
}

/**
  * @brief  获取当前每米编码计数
  * @return 每米计数
  */
float Chassis_GetCountsPerMeter(void)
{
    return s_CountsPerMeter[CHASSIS_LEFT];
}

/**
  * @brief  当前生效的通信看门狗超时
  * @param  无
  * @retval 超时阈值，单位 ms
  * @note   按"允许位移 / 速度"反算。速度取 目标 与 实测 的较大值 ——
  *         只按目标算的话，实际被拖着走（轮子打滑、下坡）时会低估真实位移。
  *         低速时 0.7/v 会趋于无穷，用 2000 ms 兜底（此时位移远小于窗口，安全）。
  */
uint32_t Chassis_GetHostGuardMs(void)
{
    float v = fabsf(s_TargetLinear);
    float measured = fabsf(s_State.linearMps);
    uint32_t ms;

    if (measured > v)
    {
        v = measured;
    }

    if (v < 0.02f)
    {
        return CHASSIS_HOST_GUARD_MAX_MS;
    }

    ms = (uint32_t)((CHASSIS_HOST_GUARD_DISTANCE_M * 1000.0f) / v);

    if (ms > CHASSIS_HOST_GUARD_MAX_MS) { ms = CHASSIS_HOST_GUARD_MAX_MS; }
    if (ms < CHASSIS_HOST_GUARD_MIN_MS) { ms = CHASSIS_HOST_GUARD_MIN_MS; }

    return ms;
}

/**
  * @brief  获取当前控制源（本地/上位机）
  * @return 当前控制源枚举
  */
ChassisSource_T Chassis_GetSource(void)
{
    return s_Source;
}

/**
  * @brief  获取上位机看门狗累计触发次数
  * @return 累计触发次数
  */
uint32_t Chassis_GetHostTimeoutCount(void)
{
    return s_HostTimeouts;
}

/**
  * @brief  获取距上一次上位机速度帧的毫秒数
  * @return 静默时长，单位 ms
  */
uint32_t Chassis_GetHostSilenceMs(void)
{
    uint64_t us;

    if (s_Source != CHASSIS_SRC_HOST)
    {
        return 0U;
    }

    us = Timer_GetDiffUs(s_HostLastUs);
    return (uint32_t)(us / 1000U);
}

/**
  * @brief  里程与航向清零
  * @return 无返回值
  */
void Chassis_ResetOdometry(void)
{
    uint32_t primask = __get_PRIMASK();

    __disable_irq();
    s_State.odomX     = 0.0f;
    s_State.odomY     = 0.0f;
    s_State.odomYaw   = 0.0f;
    s_State.distanceM = 0.0f;
    s_State.tickCount = 0U;
    __set_PRIMASK(primask);
}
