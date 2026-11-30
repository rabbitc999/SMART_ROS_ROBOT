#include "cmd.h"
#include "cmd_user_hex.h"
#include "bsp_system.h"

/*
 * 移植说明（2026-11-28）：
 * 原 H743 版 cmd_user_hex.c 依赖 car.h / imu.h / arm_control.h / gui_capture.h /
 * wireless_task.h，并用 72 字节打包 IMU 姿态与小车运动状态。F4 工程没有这些模块，
 * 因此按现有 BSP 重写为精简命令集，帧格式与 CRC/时间戳规则保持不变。
 *
 * 已实现命令：
 *   0x01 连通性测试      —— 无数据，回 OK
 *   0x02 设置时间戳      —— 帧头 64 位毫秒，数据为空
 *   0x03 查询板级状态    —— 回 52 字节状态帧
 *   0x04 广播状态帧      —— 回 52 字节状态帧（供 CMD_OutputData 周期发送）
 *   0x05 设置速度        —— data 8 字节：float lineMps + float angularRps
 *   0x06 查询状态帧      —— funcId=0 回与 0x04 完全相同的 52 字节
 *   0x07 机械臂移动到坐标 —— data 8 字节：float xMm + float zMm
 *   0x08 机械臂回零      —— 无数据
 *   0x09 夹爪开合        —— data 1 字节：0~75 %
 *   0x0A 夹爪旋转        —— data 4 字节：float 度（-90~90）
 *   0x0B 里程与航向清零  —— 无数据
 *   0x0C 安全与底盘诊断  —— 回 20 字节（标志位/急停/看门狗/广播）
 *   0x0D 外设控制        —— data 5 字节：dev + 3 参数 + 1 保留
 *   0x0E 设置广播周期    —— data 2 字节：uint16 间隔 ms（0 = 关闭）
 *
 * 错误码约定：长度或 funcId 不对回 0x01；数值非法（NaN/越界）回 0x05；
 * 机械臂逆解失败回 0x10 + ArmStatus_T（0x10~0x18），据此上位机能区分
 * 「太远」「太低」「大臂超限」，不必去翻字符串日志。
 *
 * 状态帧布局（大端/网络字节序，整数与浮点都由 CMD_HexWriteXxx 按
 * CMD_IsBigEndian 判定写入；浮点是 IEEE754 单精度，ROS 侧 struct.unpack('>f')）：
 *
 *   偏移  字段                类型      单位
 *   0..1   前超声波距离        uint16    0.1cm，0 表示无回波
 *   2..3   后超声波距离        uint16    0.1cm
 *   4..5   电池电压            uint16    mV
 *   6..9   系统时钟            uint32    kHz
 *   10..11 系统运行时间        uint16    ms（低 16 位）
 *   ---- 以上 12 字节与旧固件完全一致，旧解析代码不受影响 ----
 *   12..15 odomX               float     m
 *   16..19 odomY               float     m
 *   20..23 odomYaw             float     rad，逆时针为正，已归一到 (-pi, pi]
 *   24..27 linearMps 实测      float     m/s
 *   28..31 angularRps 实测     float     rad/s
 *   32..35 左轮速              float     m/s
 *   36..39 右轮速              float     m/s
 *   40..43 IMU yaw             float     度
 *   44..47 IMU roll            float     度
 *   48..51 IMU pitch           float     度
 *
 * 带宽账：52 字节数据成帧约 66 字节 ≈ 5.7 ms @115200。20 Hz（50 ms）占 11%，
 * 50 Hz 会到 29%，不宜上报过密。
 */

/* HEX 命令表，由 CMD_HexProcInit() 挂到运行时 */
CmdHexTable_T g_CMDHexTable = { 0 };

/* 状态帧发送缓冲，长度与 stateLength 一致。
   12 -> 52 时这里必须一起扩，否则 CMD_HexWriteFloat 会静默丢弃越界写
   （它内部有 dataLength 保护），现象是 odom 全 0 但不报错。 */
static uint8_t s_HexSendArray[64] = { 0 };

/* 状态帧数据长度（字节）：12 原有 + 40 odom/姿态 */
#define CMD_HEX_STATE_LENGTH 52U

/**
 * @brief 连通性测试命令（0x01）
 * @param comX 串口号
 * @param packet HEX 数据包
 * @retval 无
 */
static void CMD_HexTest(uint16_t comX, CmdHexDataPacket_T *packet)
{
    CMD_HexTransmitOk(comX, packet->commandId);
}

/**
 * @brief 设置时间基准命令（0x02）
 * @param comX 串口号
 * @param packet HEX 数据包，时间戳取自帧头
 * @retval 无
 * @note   F4 工程没有 RTC 外设，这里只更新 Timer 的时间戳基准，便于上位机对时
 */
static void CMD_HexRtc(uint16_t comX, CmdHexDataPacket_T *packet)
{
    if ((packet->funcId != 0U) || (packet->dataLength != 0U))
    {
        CMD_HexTransmitError(comX, packet->commandId, CMD_HEX_ERROR_DATA_LENGTH);
        return;
    }

    Timer_SetTimestampMs(packet->timestampMs);
    CMD_HexTransmitOk(comX, packet->commandId);
}

/**
 * @brief 上位机设置底盘速度（0x05）
 * @param comX 串口号
 * @param packet HEX 数据包，data 8 字节
 * @retval 无
 * @note   offset 0..3 = float lineMps，4..7 = float angularRps，均大端。
 *         顺序按 AGENTS §7.3：先验长度/参数 → 再查安全闸 → 最后才下发。
 *         安全闸没开就回错误码，不要静默忽略：上位机看不见拒绝，
 *         会以为小车发生故障，而实际只是使能开关在 OFF。
 */
static void CMD_HexSetVelocity(uint16_t comX, CmdHexDataPacket_T *packet)
{
    float lineMps;
    float angularRps;

    if ((packet->funcId != 0U) || (packet->dataLength != 8U))
    {
        CMD_HexTransmitError(comX, packet->commandId, CMD_HEX_ERROR_DATA_LENGTH);
        return;
    }

    lineMps    = CMD_HexReadFloat(packet, 0U);
    angularRps = CMD_HexReadFloat(packet, 4U);

    /* NaN 与超大值先拦掉。NaN 会顺着速度环一路传染，输出全变 NaN，
       电机最终拿到什么样的占空比完全不可预测。注意 NaN 的所有比较都返回 false，
       所以必须用 x != x 单独判。 */
    if ((lineMps != lineMps) || (angularRps != angularRps) ||
        (lineMps > 1.0e6f) || (lineMps < -1.0e6f) ||
        (angularRps > 1.0e6f) || (angularRps < -1.0e6f))
    {
        CMD_HexTransmitError(comX, packet->commandId, CMD_HEX_ERROR_PARAM);
        return;
    }

    if ((g_MotorEnableFlag == 0U) || (Safety_IsMotorEnabled() == 0U))
    {
        CMD_HexTransmitError(comX, packet->commandId, CMD_HEX_ERROR_SAFETY);
        return;
    }

    /* 限幅在 Chassis_ApplyTarget 里做，这里不重复一遍，免得两处上限不一致 */
    Chassis_SetHostVelocity(lineMps, angularRps);
    CMD_HexTransmitOk(comX, packet->commandId);
}

/**
* @brief 紧急停车（0x0F）：立即把底盘速度归零
* @param comX 串口号
* @param packet HEX 数据包（payload 必须为空）
* @retval 无
* @note  与 0x05 发 (0,0) 的区别：
*        1) **不进 HOST 控制源**。这是"停车"不是"设速度"，
*           停了之后 LOCAL 的 motor 命令仍然有效，不会被看门狗接管逻辑干扰；
*        2) **不吃安全闸**。停车在任何情况下都该允许 —— 电机已经因为
*           使能关闭而停了，再回一个 SAFETY 错误反而误导上位机；
*        3) payload 为空，8 字节都省了，链路出错时也更容易重发。
*
*        走 HEX 通道而不是字符串命令，是因为 HEX 完全不经过命令队列
*        （CMD_RuntimeHexPacket 直接调 CMD_HexProcess），
*        脚本卡死时这条照样能被处理 —— 这正是紧急停车需要的特性。
*/
static void CMD_HexStop(uint16_t comX, CmdHexDataPacket_T *packet)
{
    if ((packet->funcId != 0U) || (packet->dataLength != 0U))
    {
        CMD_HexTransmitError(comX, packet->commandId, CMD_HEX_ERROR_DATA_LENGTH);
        return;
    }

    /* 不检查安全闸、不检查 g_MotorEnableFlag：
       停车永远允许，而且要停得掉。 */
    Chassis_Stop();
    CMD_HexTransmitOk(comX, packet->commandId);
}

/**
 * @brief 发送一帧板级状态数据
 * @param comX 串口号
 * @param packet 请求包，仅使用 commandId / funcId 作为回包标识
 * @retval 无
 * @note   同时服务于 0x03 查询和 0x04 周期广播，布局见文件头说明
 */
void CMD_HexShow(uint16_t comX, CmdHexDataPacket_T *packet)
{
    CmdHexDataPacket_T transmitPacket = {
        .commandId = packet->commandId,
        .funcId = packet->funcId,
        .data = s_HexSendArray,
        .dataLength = CMD_HEX_STATE_LENGTH
    };
    uint16_t frontDistance;
    uint16_t backDistance;
    float voltage;
    const ChassisState_T    *st;
    const AttitudeAngle_T   *att;

    /* 超声波距离换算成 0.1cm 定点；无回波时保持 0 */
    frontDistance = (uint16_t)(Ultrasonic_GetDistanceCm(ULTRASONIC_FRONT) * 10.0f);
    backDistance = (uint16_t)(Ultrasonic_GetDistanceCm(ULTRASONIC_BACK) * 10.0f);

    /* 电池电压换算成 mV */
    voltage = Battery_GetVoltage();
    if (voltage < 0.0f)
    {
        voltage = 0.0f;
    }

    CMD_HexWriteUint16(&transmitPacket, 0U, frontDistance);
    CMD_HexWriteUint16(&transmitPacket, 2U, backDistance);
    CMD_HexWriteUint16(&transmitPacket, 4U, (uint16_t)(voltage * 1000.0f));
    CMD_HexWriteUint32(&transmitPacket, 6U, (uint32_t)(SystemCoreClock / 1000U));
    CMD_HexWriteUint16(&transmitPacket, 10U, (uint16_t)(HAL_GetTick() & 0xFFFFU));

    /* ---- 以下 40 字节是 2026-11-29 追加的 odom + 姿态 ---- */
    st  = Chassis_GetState();
    att = Attitude_GetAngle();

    CMD_HexWriteFloat(&transmitPacket, 12U, st->odomX);
    CMD_HexWriteFloat(&transmitPacket, 16U, st->odomY);
    CMD_HexWriteFloat(&transmitPacket, 20U, st->odomYaw);
    CMD_HexWriteFloat(&transmitPacket, 24U, st->linearMps);
    CMD_HexWriteFloat(&transmitPacket, 28U, st->angularRps);
    CMD_HexWriteFloat(&transmitPacket, 32U, st->wheelMps[CHASSIS_LEFT]);
    CMD_HexWriteFloat(&transmitPacket, 36U, st->wheelMps[CHASSIS_RIGHT]);
    CMD_HexWriteFloat(&transmitPacket, 40U, att->yaw);
    CMD_HexWriteFloat(&transmitPacket, 44U, att->roll);
    CMD_HexWriteFloat(&transmitPacket, 48U, att->pitch);

    CMD_SendHexData(comX, &transmitPacket);
}

/**
 * @brief 未知命令回调
 * @param comX 串口号
 * @param packet HEX 数据包
 * @retval 无
 */
static void CMD_HexNotFound(uint16_t comX, CmdHexDataPacket_T *packet)
{
    CMD_HexTransmitError(comX, packet->commandId, CMD_HEX_ERROR_UNKNOWN_CMD);
}

/* ==========================================================================
 * 0x07 ~ 0x0E：机构动作、外设与诊断
 *
 * 这一组的约定是统一的：先验长度与 funcId，再验数值，最后才动作。
 * 任何一步不过都直接回错误码，绝不"尽力执行" —— 机械臂收到 NaN
 * 去跑逆解，`(uint16_t)NaN` 是未定义行为，舵机会跑到任意位置。
 *
 * 机械臂这四条不受电机安全闸约束，与字符串命令 `arm` 保持一致：
 * 急停的设计是只锁底盘电机、不断舵机（断了力机械臂会自由下落，更危险）。
 * 需要让机械臂也停，用 0x08 回零或直接断电。
 * ========================================================================== */

/* 0x0C 诊断帧缓冲。与周期广播的 s_HexSendArray 分开：同一个串口上
   广播和查询可能交替发生，共用一个缓冲会互相覆盖出乱帧。 */
static uint8_t s_HexExtraArray[24] = { 0 };

#define CMD_HEX_SAFETY_LENGTH   20U
#define CMD_HEX_BCAST_MIN_MS    10U   /* 52 字节成帧约 5.7ms，再密就堵死发送 FIFO */

/**
 * @brief 机械臂移动到指定坐标（0x07）
 * @param comX 串口号
 * @param packet HEX 数据包，data 8 字节
 * @retval 无
 * @note   offset 0..3 = float xMm（底座轴线向前），4..7 = float zMm
 *         （以 1 号舵机轴为 0，地面在 -220）。软限位由 Arm_MoveTo 判，
 *         这里不重复一遍，免得两处范围不一致。
 */
static void CMD_HexArmMove(uint16_t comX, CmdHexDataPacket_T *packet)
{
    float xMm;
    float zMm;
    ArmStatus_T status;

    if ((packet->funcId != 0U) || (packet->dataLength != 8U))
    {
        CMD_HexTransmitError(comX, packet->commandId, CMD_HEX_ERROR_DATA_LENGTH);
        return;
    }

    xMm = CMD_HexReadFloat(packet, 0U);
    zMm = CMD_HexReadFloat(packet, 4U);

    /* NaN 与任何数比较都为假，`x < MIN` 这类判断拦不住它，只能单独判 x != x。 */
    if ((xMm != xMm) || (zMm != zMm))
    {
        CMD_HexTransmitError(comX, packet->commandId, CMD_HEX_ERROR_PARAM);
        return;
    }

    status = Arm_MoveTo(xMm, zMm);
    if (status != ARM_OK)
    {
        CMD_HexTransmitError(comX, packet->commandId,
                             (uint8_t)(CMD_HEX_ERROR_ARM_BASE + (uint8_t)status));
        return;
    }

    CMD_HexTransmitOk(comX, packet->commandId);
}

/**
 * @brief 机械臂回零（0x08）
 * @param comX 串口号
 * @param packet HEX 数据包，data 必须为空
 * @retval 无
 * @note  回零是一次大幅度动作，调用前确认臂的运动范围内没有人或物。
 */
static void CMD_HexArmHome(uint16_t comX, CmdHexDataPacket_T *packet)
{
    if ((packet->funcId != 0U) || (packet->dataLength != 0U))
    {
        CMD_HexTransmitError(comX, packet->commandId, CMD_HEX_ERROR_DATA_LENGTH);
        return;
    }

    Arm_Home();
    CMD_HexTransmitOk(comX, packet->commandId);
}

/**
 * @brief 夹爪开合（0x09）
 * @param comX 串口号
 * @param packet HEX 数据包，data 1 字节
 * @retval 无
 * @note  0 = 闭合，75 = 全开。超过 75 会顶到机械限位，所以直接拒绝而不是夹到 75。
 */
static void CMD_HexArmGripper(uint16_t comX, CmdHexDataPacket_T *packet)
{
    uint8_t percent;

    if ((packet->funcId != 0U) || (packet->dataLength != 1U))
    {
        CMD_HexTransmitError(comX, packet->commandId, CMD_HEX_ERROR_DATA_LENGTH);
        return;
    }

    percent = CMD_HexReadUint8(packet, 0U);
    if (percent > ARM_GRIPPER_MAX)
    {
        CMD_HexTransmitError(comX, packet->commandId, CMD_HEX_ERROR_PARAM);
        return;
    }

    Arm_SetGripper(percent);
    CMD_HexTransmitOk(comX, packet->commandId);
}

/**
 * @brief 夹爪旋转（0x0A）
 * @param comX 串口号
 * @param packet HEX 数据包，data 4 字节（float 度）
 * @retval 无
 * @note  等价于字符串命令 `arm spin`。旋转会让爪尖沿弧线移动，
 *        因为爪尖挂在 L3 末端；肩肘不动。
 */
static void CMD_HexArmWrist(uint16_t comX, CmdHexDataPacket_T *packet)
{
    float deg;
    ArmStatus_T status;

    if ((packet->funcId != 0U) || (packet->dataLength != 4U))
    {
        CMD_HexTransmitError(comX, packet->commandId, CMD_HEX_ERROR_DATA_LENGTH);
        return;
    }

    deg = CMD_HexReadFloat(packet, 0U);
    if (deg != deg)
    {
        CMD_HexTransmitError(comX, packet->commandId, CMD_HEX_ERROR_PARAM);
        return;
    }

    status = Arm_SetWrist(deg);
    if (status != ARM_OK)
    {
        CMD_HexTransmitError(comX, packet->commandId,
                             (uint8_t)(CMD_HEX_ERROR_ARM_BASE + (uint8_t)status));
        return;
    }

    CMD_HexTransmitOk(comX, packet->commandId);
}

/**
 * @brief 里程与航向清零（0x0B）
 * @param comX 串口号
 * @param packet HEX 数据包，data 必须为空
 * @retval 无
 * @note  等价于字符串命令 `motor clear`。只清 odom，不动控制源，也不停车 ——
 *        上位机可以在行驶途中重新设定原点。
 */
static void CMD_HexOdomReset(uint16_t comX, CmdHexDataPacket_T *packet)
{
    if ((packet->funcId != 0U) || (packet->dataLength != 0U))
    {
        CMD_HexTransmitError(comX, packet->commandId, CMD_HEX_ERROR_DATA_LENGTH);
        return;
    }

    Chassis_ResetOdometry();
    CMD_HexTransmitOk(comX, packet->commandId);
}

/**
 * @brief 安全与底盘诊断帧（0x0C）
 * @param comX 串口号
 * @param packet HEX 数据包，data 必须为空
 * @retval 无
 * @note   20 字节，大端：
 *           0..3   uint32 标志位 bit0 硬件使能 / bit1 急停锁存 / bit2 软件使能
 *                              / bit3 控制源为 HOST / bit4 参数区有效
 *           4..7   uint32 急停累计触发次数
 *           8..11  uint32 看门狗累计触发次数
 *           12..13 uint16 当前看门狗阈值 ms
 *           14..15 uint16 距上一帧 HOST 指令的静默时间 ms（非 HOST 时恒 0）
 *           16..17 uint16 本串口当前广播间隔 ms（0 = 未开启）
 *           18..19 uint16 急停按住时长 ms（用于长按解除的进度）
 *         这一帧是"车为什么不动"的现场判据：使能、急停、控制源三个都在这里。
 */
static void CMD_HexSafetyStatus(uint16_t comX, CmdHexDataPacket_T *packet)
{
    CmdHexDataPacket_T transmitPacket = {
        .commandId  = packet->commandId,
        .funcId     = CMD_HEX_CALLBACK_DATA,
        .data       = s_HexExtraArray,
        .dataLength = CMD_HEX_SAFETY_LENGTH
    };
    uint32_t flags = 0U;
    uint16_t bcastMs = 0U;

    if ((packet->funcId != 0U) || (packet->dataLength != 0U))
    {
        CMD_HexTransmitError(comX, packet->commandId, CMD_HEX_ERROR_DATA_LENGTH);
        return;
    }

    if (Safety_IsMotorEnabled() != 0U)           { flags |= 0x01U; }
    if (Safety_IsEstopped() != 0U)               { flags |= 0x02U; }
    if (g_MotorEnableFlag != 0U)                 { flags |= 0x04U; }
    if (Chassis_GetSource() == CHASSIS_SRC_HOST) { flags |= 0x08U; }
    if (Param_IsStored() != 0U)                  { flags |= 0x10U; }

    if ((comX < (uint16_t)COM_COUNT) &&
        ((g_CMD.comBoardCast & (uint8_t)(0x01U << comX)) != 0U))
    {
        bcastMs = g_CMD.comBoardCastDeltaTime[comX];
    }

    /* 顺序不能反：CMD_HexWriteXxx 按 dataLength 做越界保护，
       而 dataLength 在初始化列表里已经设好，所以这里直接写是安全的。
       反过来「先写后设长度」会被静默丢弃，回帧全 0 还不报错。 */
    CMD_HexWriteUint32(&transmitPacket, 0U,  flags);
    CMD_HexWriteUint32(&transmitPacket, 4U,  Safety_GetEstopTripCount());
    CMD_HexWriteUint32(&transmitPacket, 8U,  Chassis_GetHostTimeoutCount());
    CMD_HexWriteUint16(&transmitPacket, 12U, (uint16_t)Chassis_GetHostGuardMs());
    CMD_HexWriteUint16(&transmitPacket, 14U, (uint16_t)Chassis_GetHostSilenceMs());
    CMD_HexWriteUint16(&transmitPacket, 16U, bcastMs);
    /* 这里报「长按门限」而不是「当前按住进度」：进度只有 0 和 1500 两个值，
       松手就归零，对现场排查没什么用；上位机真正需要知道的是要按多久才解除。 */
    CMD_HexWriteUint16(&transmitPacket, 18U, Safety_GetEstopHoldTargetMs());

    CMD_SendHexData(comX, &transmitPacket);
}

/**
 * @brief 外设控制（0x0D）
 * @param comX 串口号
 * @param packet HEX 数据包，data 5 字节
 * @retval 无
 * @note   data = [dev][p1][p2][p3][p4]，p4 保留（以后加参数不用改长度）
 *           dev=0 蜂鸣器   p1: 0 停 / 1 常响 / 2 三声短鸣
 *           dev=1 前照灯   p1: 索引（0xFF = 全部） p2: 亮度 0~100  p3: 0 关 / 1 开
 *           dev=2 尾灯颜色 p1/p2/p3 = R/G/B，会切到 CUSTOM 常亮
 *           dev=3 尾灯模式 p1: 0 灭 / 1 自动 / 2 自定义
 *         尾灯走 RearLight_* 而不是直接写 WS2812：后者会被 20ms 的自动模式
 *         任务立刻覆盖掉，表现为"设了颜色一秒就没了"。
 */
static void CMD_HexPeripheral(uint16_t comX, CmdHexDataPacket_T *packet)
{
    uint8_t dev;
    uint8_t p1;
    uint8_t p2;
    uint8_t p3;

    if ((packet->funcId != 0U) || (packet->dataLength != 5U))
    {
        CMD_HexTransmitError(comX, packet->commandId, CMD_HEX_ERROR_DATA_LENGTH);
        return;
    }

    dev = CMD_HexReadUint8(packet, 0U);
    p1  = CMD_HexReadUint8(packet, 1U);
    p2  = CMD_HexReadUint8(packet, 2U);
    p3  = CMD_HexReadUint8(packet, 3U);

    switch (dev)
    {
    case 0U: /* 蜂鸣器 */
        if (p1 == 0U)
        {
            Beep_Stop();
        }
        else if (p1 == 1U)
        {
            Beep_On();
        }
        else if (p1 == 2U)
        {
            Beep_Play(80U, 80U, 3U);
        }
        else
        {
            CMD_HexTransmitError(comX, packet->commandId, CMD_HEX_ERROR_PARAM);
            return;
        }
        break;

    case 1U: /* 前照灯 */
        if (p2 > 100U)
        {
            CMD_HexTransmitError(comX, packet->commandId, CMD_HEX_ERROR_PARAM);
            return;
        }
        if (p1 == 0xFFU)
        {
            Headlight_AllSetBrightness(p2);
            if (p3 != 0U) { Headlight_AllOn(); } else { Headlight_AllOff(); }
        }
        else if (p1 <= 1U)
        {
            Headlight_SetBrightness(p1, p2);
            Headlight_Set(p1, (p3 != 0U) ? 1U : 0U);
        }
        else
        {
            CMD_HexTransmitError(comX, packet->commandId, CMD_HEX_ERROR_PARAM);
            return;
        }
        break;

    case 2U: /* 尾灯自定义颜色 */
        RearLight_SetMode(REAR_LIGHT_MODE_CUSTOM);
        RearLight_SetColor(p1, p2, p3);
        break;

    case 3U: /* 尾灯模式 */
        if (p1 > (uint8_t)REAR_LIGHT_MODE_CUSTOM)
        {
            CMD_HexTransmitError(comX, packet->commandId, CMD_HEX_ERROR_PARAM);
            return;
        }
        RearLight_SetMode((RearLightMode_T)p1);
        break;

    default:
        CMD_HexTransmitError(comX, packet->commandId, CMD_HEX_ERROR_PARAM);
        return;
    }

    CMD_HexTransmitOk(comX, packet->commandId);
}

/**
 * @brief 设置状态帧广播周期（0x0E）
 * @param comX 串口号
 * @param packet HEX 数据包，data 2 字节（uint16 间隔 ms）
 * @retval 无
 * @note   0 = 关闭；非 0 会被夹到 >= CMD_HEX_BCAST_MIN_MS（10ms）。
 *         与字符串命令 `bcast` 共用 g_CMD 里的同一份状态，两者可混用。
 *         20 Hz 用 50，带宽占 11%；不要低于 10ms，否则发送 FIFO 会积压。
 */
static void CMD_HexSetBroadcast(uint16_t comX, CmdHexDataPacket_T *packet)
{
    uint16_t intervalMs;

    if ((packet->funcId != 0U) || (packet->dataLength != 2U))
    {
        CMD_HexTransmitError(comX, packet->commandId, CMD_HEX_ERROR_DATA_LENGTH);
        return;
    }

    if (comX >= (uint16_t)COM_COUNT)
    {
        return;   /* 串口号非法，连回错误帧的通道都没有 */
    }

    intervalMs = CMD_HexReadUint16(packet, 0U);

    if (intervalMs == 0U)
    {
        g_CMD.comBoardCast &= (uint8_t)~(0x01U << comX);
    }
    else
    {
        if (intervalMs < CMD_HEX_BCAST_MIN_MS)
        {
            intervalMs = CMD_HEX_BCAST_MIN_MS;
        }
        g_CMD.comBoardCastDeltaTime[comX] = intervalMs;
        g_CMD.comBoardCast |= (uint8_t)(0x01U << comX);
    }

    CMD_HexTransmitOk(comX, packet->commandId);
}

/* HEX 命令表：commandId -> 处理函数 */
static const CmdHexNode_T s_HexTable[] = {
    { 0x01U, CMD_HexTest },   /* 连通性测试 */
    { 0x02U, CMD_HexRtc },    /* 设置时间基准 */
    { 0x03U, CMD_HexShow },   /* 查询板级状态 */
    { 0x04U, CMD_HexShow },   /* 广播板级状态 */
    { 0x05U, CMD_HexSetVelocity }, /* 上位机设置速度（进入 HOST 控制源） */
    { 0x06U, CMD_HexShow },   /* 查询状态帧，与 0x04 同一份布局 */
    { 0x07U, CMD_HexArmMove },      /* 机械臂移动到 (x, z) mm */
    { 0x08U, CMD_HexArmHome },      /* 机械臂回零 */
    { 0x09U, CMD_HexArmGripper },   /* 夹爪开合 0~75 % */
    { 0x0AU, CMD_HexArmWrist },     /* 夹爪旋转 -90~90 度 */
    { 0x0BU, CMD_HexOdomReset },    /* 里程与航向清零 */
    { 0x0CU, CMD_HexSafetyStatus }, /* 安全与底盘诊断（20 字节） */
    { 0x0DU, CMD_HexPeripheral },   /* 蜂鸣器 / 前照灯 / 尾灯 */
    { 0x0EU, CMD_HexSetBroadcast }, /* 0x04 状态帧广播周期 */
    { 0x0FU, CMD_HexStop },        /* 紧急停车：底盘速度归零，不进 HOST 源、不吃安全闸 */
};

/**
 * @brief 注册 HEX 业务命令
 * @param 无
 * @retval 无
 * @note   由 CMD_Init() 调用，必须在命令运行时初始化之后执行
 */
void CMD_HexProcInit(void)
{
    g_CMDHexTable.table = s_HexTable;
    g_CMDHexTable.count = (uint16_t)(sizeof(s_HexTable) / sizeof(s_HexTable[0]));
    g_CMDHexTable.notFoundCallback = CMD_HexNotFound;
}
