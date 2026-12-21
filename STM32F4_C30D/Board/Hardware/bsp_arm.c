#include "bsp_arm.h"
#include "bsp_servo.h"

/*
 * 机械臂 x-z 逆解（二维矢状面，无偏航自由度）
 *
 * 模型与 Project/CMake/arm_kinematics.py 完全一致，那个脚本做过 FK/IK 互逆自检
 * （抽样几千组，最大闭环误差 < 1e-4 mm），改这里的公式请先回去改脚本并重跑自检。
 *
 * 关节与中间量的关系（角度全部是"逻辑角"，方向表之后才是舵机脉宽）：
 *   theta5 = s2 + 90      大臂与 +x 轴夹角，90 度 = 竖直向上 = 上电回中位
 *   theta4 = s3           肘弯折量，0 = 伸直
 *   s4                    腕补偿角，决定夹爪朝向
 *   alpha  = s4 + theta5 - theta4   夹爪（L3）与水平面的夹角
 *
 * 末端位置（正解，z 以 1 号舵机轴为原点，地面在 -L0）：
 *   x = L1 cos(th5) + L2 cos(th5-th4) + L3 cos(alpha)
 *   z =      L1 sin(th5) + L2 sin(th5-th4) + L3 sin(alpha)
 *
 * 逆解多一个自由度：给定 (x, z) 后 alpha 是自由的，所以要挑一个姿态。
 * 挑法是"优先夹爪朝下前方 45 度"，不行再逐级换角度（见 s_AlphaPrefer）。
 * 这样用户只管给坐标，不用再关心腕关节该摆多少。
 */

#define ARM_PI           3.14159265358979f

/*
 * 夹爪姿态的候选顺序（度，负数是向下俯）。
 * -45 是抓桌面物体的习惯姿态，够不到时依次往外让：
 * 先试着更向下（-60/-75/-90），再往上抬（-30/-15/0/15/30）。
 * 顺序变了可达域不会变，但同样的坐标会解出不同的姿态。
 */
static const float s_AlphaPrefer[] =
{
    -45.0f, -60.0f, -30.0f, -75.0f, -15.0f, -90.0f, 0.0f, 15.0f, 30.0f
};
#define ARM_ALPHA_COUNT  ((uint8_t)(sizeof(s_AlphaPrefer) / sizeof(s_AlphaPrefer[0])))

/*
 * 软件侧记录：只存三个关节角和爪子百分比。
 *
 * 位姿 (x, z, alpha) 不再缓存，由 Arm_GetPose() 现算。历史原因：
 * 原来的 s_X/s_Z 放在 .bss（0x20014d10/14），运行中会被清成 0 —— 同一条
 * 命令里刚算出的 -90/336，下一条命令查询就变 0，而 .data 里的 s_Alpha 正常。
 * 位姿本来就是关节角的函数，存两份迟早不一致，索性只留一份。
 */
static float   s_S2      = 0.0f;
static float   s_S3      = 0.0f;
static float   s_S4      = 0.0f;
static uint8_t s_Gripper = 50U;   /* 爪子开合百分比，上电回中给 50% */

/**
  * @brief  把余弦值夹到 [-1, 1]，避免浮点误差让 acos 返回 NaN
  * @param  v 输入值
  * @retval 夹取后的值
  */
static float Arm_ClampCos(float v)
{
    if (v < -1.0f)
    {
        return -1.0f;
    }
    if (v > 1.0f)
    {
        return 1.0f;
    }
    return v;
}

/**
  * @brief  给定夹爪姿态求逆解
  * @param  xMm 目标 x，mm
  * @param  zMm 目标 z，mm
  * @param  alphaDeg 夹爪与水平面夹角，向下为负
  * @param  s2 输出：肩关节角
  * @param  s3 输出：肘关节角
  * @param  s4 输出：腕关节角
  * @retval ARM_OK 或具体失败原因
  * @note   先剥掉末端杆 L3 落到腕点，再解标准两连杆；分支取 elbow-down，
  *         与官方 z_kinematics.c 一致，另一个分支会得到大臂朝下的姿态。
  */
static ArmStatus_T Arm_SolveIk(float xMm, float zMm, float alphaDeg,
                               float *s2, float *s3, float *s4)
{
    const float d2r = ARM_PI / 180.0f;
    float xw;
    float zw;
    float d;
    float phi;
    float gam;
    float beta;
    float th5;
    float th4;
    float th3;

    if (xMm < ARM_X_MIN_MM)
    {
        return ARM_ERR_X_MIN;
    }

    /* 1. 剥掉 L3，拿到腕点相对肩关节轴的坐标。
          zMm 本来就以肩关节轴为原点，所以这里不再减 L0；
          减去 L3 的竖直分量后 zw 就是腕点相对肩关节的竖直距离。 */
    xw = xMm - ARM_L3_MM * cosf(alphaDeg * d2r);
    zw = zMm - ARM_L3_MM * sinf(alphaDeg * d2r);

    /* 地面在 -ARM_L0_MM：腕点比地面还低就是钻地了 */
    if (zw < -ARM_L0_MM)
    {
        return ARM_ERR_Z_LOW;
    }

    /* 2. 两连杆可达性（d 恒 >= |L1-L2| > 0，后面可以直接拿 d 做除数） */
    d = sqrtf(xw * xw + zw * zw);
    if (d > (ARM_L1_MM + ARM_L2_MM))
    {
        return ARM_ERR_TOO_FAR;
    }
    if (d < fabsf(ARM_L1_MM - ARM_L2_MM))
    {
        return ARM_ERR_TOO_CLOSE;
    }

    /* 3. 肩角 = 腕点方向角 + 大臂与连线的夹角 */
    phi = atan2f(zw, xw);
    gam = acosf(Arm_ClampCos((d * d + ARM_L1_MM * ARM_L1_MM - ARM_L2_MM * ARM_L2_MM)
                             / (2.0f * ARM_L1_MM * d)));
    th5 = (phi + gam) / d2r;

    if ((th5 < ARM_TH5_MIN) || (th5 > ARM_TH5_MAX))
    {
        return ARM_ERR_SHOULDER;
    }

    /* 4. 肘弯折量：余弦定理，0 度是伸直 */
    beta = acosf(Arm_ClampCos((ARM_L1_MM * ARM_L1_MM + ARM_L2_MM * ARM_L2_MM - d * d)
                              / (2.0f * ARM_L1_MM * ARM_L2_MM)));
    th4 = 180.0f - beta / d2r;

    if ((th4 < ARM_TH4_MIN) || (th4 > ARM_TH4_MAX))
    {
        return ARM_ERR_ELBOW;
    }

    /* 5. 腕补偿：把夹爪摆到想要的绝对姿态 */
    th3 = alphaDeg - th5 + th4;
    if ((th3 < ARM_TH3_MIN) || (th3 > ARM_TH3_MAX))
    {
        return ARM_ERR_WRIST;
    }

    *s2 = th5 - 90.0f;
    *s3 = th4;
    *s4 = th3;

    return ARM_OK;
}

/**
  * @brief  按候选姿态顺序找一个可行的解
  * @param  xMm 目标 x，mm
  * @param  zMm 目标 z，mm
  * @param  alphaDeg 输出：实际采用的夹爪姿态
  * @param  s2/s3/s4 输出：三个关节角
  * @retval ARM_OK 或失败原因
  * @note   全部候选都失败时返回 ARM_ERR_UNREACHABLE；
  *         只返回单个原因会误导（同一坐标换个姿态可能就有解了）。
  */
static ArmStatus_T Arm_Plan(float xMm, float zMm, float *alphaDeg,
                            float *s2, float *s3, float *s4)
{
    uint8_t     i;
    ArmStatus_T firstErr = ARM_ERR_UNREACHABLE;

    /* x 下限跟夹爪姿态无关，先单独挡一次。不挡的话下面每一档都会在
       Arm_SolveIk 开头返回 ARM_ERR_X_MIN，最后被统一成 UNREACHABLE，
       用户看到的是「够不到」而不是「x 太小」，等于白说了原因。 */
    if (xMm < ARM_X_MIN_MM)
    {
        return ARM_ERR_X_MIN;
    }

    for (i = 0U; i < ARM_ALPHA_COUNT; i++)
    {
        ArmStatus_T st = Arm_SolveIk(xMm, zMm, s_AlphaPrefer[i], s2, s3, s4);

        if (st == ARM_OK)
        {
            *alphaDeg = s_AlphaPrefer[i];
            return ARM_OK;
        }

        /* 记下首选姿态失败的原因。后面几档是主动换姿态后的次生结果，
           拿它们的错因回话反而绕（同一坐标换个姿态可能就解出来了），
           而首选档的错因最能说明这个点到底哪里不合适。 */
        if (i == 0U)
        {
            firstErr = st;
        }
    }

    return firstErr;
}

/**
  * @brief  初始化机械臂坐标记录
  * @param  无
  * @retval 无
  * @note   不动作电机。上电回中由 ProgramTask_Init() 发广播 1500us 完成，
  *         这里只是把软件位姿对齐到"四关节全 0"对应的姿态：x=0, z=360, alpha=90。
  *         360 = L1+L2+L3（不含 L0），因为 z 以肩关节轴为原点。
  */
void Arm_Init(void)
{
    s_S2 = 0.0f;
    s_S3 = 0.0f;
    s_S4 = 0.0f;

    /* 全 0 时 th5=90, th4=0, alpha=90：整条手臂竖直朝上，
       对应的位姿由 Arm_GetPose() 现算（x=0, z=L1+L2+L3=360） */

    /* Servo_Reset() 广播 1500us，爪子对应 50% 半开 */
    s_Gripper = 50U;
}

/**
  * @brief  移动末端到指定坐标
  * @param  xMm 目标 x，mm
  * @param  zMm 目标 z，mm
  * @retval ARM_OK 或失败原因（失败时不动舵机）
  * @note   成功会依次下发肩/肘/腕三条指令，每条自带 T300ms 平滑，
  *         三条之间相隔不到 1ms，肉眼看是同时动的。
  *         底座与爪子不在此命令的管辖范围内，保持不动。
  */
ArmStatus_T Arm_MoveTo(float xMm, float zMm)
{
    float alpha = 0.0f;
    float s2 = 0.0f;
    float s3 = 0.0f;
    float s4 = 0.0f;
    ArmStatus_T status;

    status = Arm_Plan(xMm, zMm, &alpha, &s2, &s3, &s4);
    if (status != ARM_OK)
    {
        return status;
    }

    s_S2 = s2;
    s_S3 = s3;
    s_S4 = s4;

    Servo_SetAngle(SERVO_JOINT_SHOULDER, s2, ARM_MOVE_MS);
    Servo_SetAngle(SERVO_JOINT_ELBOW, s3, ARM_MOVE_MS);
    Servo_SetAngle(SERVO_JOINT_WRIST, s4, ARM_MOVE_MS);

    return ARM_OK;
}

/**
  * @brief  只算不动：查询某个坐标能不能到
  * @param  xMm 目标 x，mm
  * @param  zMm 目标 z，mm
  * @param  alphaDeg 输出：能到的话会用哪个夹爪姿态，可传 NULL
  * @retval ARM_OK 或失败原因
  */
ArmStatus_T Arm_Check(float xMm, float zMm, float *alphaDeg)
{
    float alpha = 0.0f;
    float s2 = 0.0f;
    float s3 = 0.0f;
    float s4 = 0.0f;
    ArmStatus_T status;

    status = Arm_Plan(xMm, zMm, &alpha, &s2, &s3, &s4);

    if ((status == ARM_OK) && (alphaDeg != NULL))
    {
        *alphaDeg = alpha;
    }

    return status;
}

/**
  * @brief  单独设置夹爪旋转角（腕关节 ID4）
  * @param  angleDeg 目标角度，-90~90
  * @retval ARM_OK 或 ARM_ERR_WRIST（超范围）
  * @note   不走逆解：肩肘不动，只改 s4。因此爪尖位置会变，
  *         函数内部会按正解重算 s_X/s_Z，arm 查询看到的就是真实位置。
  *         角度范围与 IK 的 TH3 限位一致，超出后 arm <x> <z> 会解不回来。
  */
ArmStatus_T Arm_SetWrist(float angleDeg)
{
    if ((angleDeg < ARM_TH3_MIN) || (angleDeg > ARM_TH3_MAX))
    {
        return ARM_ERR_WRIST;
    }

    s_S4 = angleDeg;

    Servo_SetAngle(SERVO_JOINT_WRIST, angleDeg, ARM_MOVE_MS);

    return ARM_OK;
}

/**
  * @brief  设置爪子开合
  * @param  percent 0~75 %，超过上限按上限处理
  * @retval 无
  * @note   百分比到脉宽的换算在 Servo_SetGripper() 里，这里只做记录。
  */
void Arm_SetGripper(uint8_t percent)
{
    if (percent > ARM_GRIPPER_MAX)
    {
        percent = ARM_GRIPPER_MAX;
    }

    s_Gripper = percent;
    Servo_SetGripper(percent, ARM_MOVE_MS);
}

/**
  * @brief  获取当前夹爪开合百分比
  * @return 夹爪开合百分比，0~75
  */
uint8_t Arm_GetGripper(void)
{
    return s_Gripper;
}

/**
  * @brief  全部回中（四关节广播 1500us）并复位位姿记录
  * @param  无
  * @retval 无
  */
void Arm_Home(void)
{
    Servo_Reset();
    Arm_Init();
}

/**
  * @brief  查询当前末端位姿（由关节角实时正解，不读缓存）
  * @param  xMm 输出：末端 x，mm，可传 NULL
  * @param  zMm 输出：末端 z，mm，可传 NULL
  * @param  alphaDeg 输出：夹爪与水平面夹角，度，可传 NULL
  * @retval 无
  * @note   公式与 arm_kinematics.py 的 fk() 逐项对应：
  *           th5   = s2 + 90
  *           alpha = s4 + th5 - s3
  *           x = L1 cos(th5) + L2 cos(th5-s3) + L3 cos(alpha)
  *           z = L1 sin(th5) + L2 sin(th5-s3) + L3 sin(alpha)
  *         现算而不是回读缓存，保证"报出来的位置"和"报出来的关节角"永远自洽。
  */
void Arm_GetPose(float *xMm, float *zMm, float *alphaDeg)
{
    const float d2r = ARM_PI / 180.0f;
    float th5   = s_S2 + 90.0f;
    float alpha = s_S4 + th5 - s_S3;
    float x;
    float z;

    x = ARM_L1_MM * cosf(th5 * d2r)
      + ARM_L2_MM * cosf((th5 - s_S3) * d2r)
      + ARM_L3_MM * cosf(alpha * d2r);

    z = ARM_L1_MM * sinf(th5 * d2r)
      + ARM_L2_MM * sinf((th5 - s_S3) * d2r)
      + ARM_L3_MM * sinf(alpha * d2r);

    /* 竖直时 cos(90度) 不是 0 而是 -6e-8，乘上臂长再按 %.0f 打就成了 "X=-0 mm"。
       这种负零没有物理意义，统一并到 0 */
    if (fabsf(x) < 0.05f)
    {
        x = 0.0f;
    }
    if (fabsf(z) < 0.05f)
    {
        z = 0.0f;
    }

    if (xMm != NULL)
    {
        *xMm = x;
    }

    if (zMm != NULL)
    {
        *zMm = z;
    }

    if (alphaDeg != NULL)
    {
        *alphaDeg = alpha;
    }
}

/**
  * @brief  读取当前三个关节角（肩 s2 / 肘 s3 / 腕 s4）
  * @param  s2 输出：大臂角（度）
  * @param  s3 输出：肘角（度）
  * @param  s4 输出：腕角（度）
  * @return 无返回值
  */
void Arm_GetAngles(float *s2, float *s3, float *s4)
{
    if (s2 != NULL)
    {
        *s2 = s_S2;
    }
    if (s3 != NULL)
    {
        *s3 = s_S3;
    }
    if (s4 != NULL)
    {
        *s4 = s_S4;
    }
}

/**
  * @brief  状态码转短文本
  * @param  status 状态码
  * @retval 不超过 4 个汉字的说明，给 128 像素的 OLED 用
  */
const char *Arm_StatusText(ArmStatus_T status)
{
    switch (status)
    {
        case ARM_OK:
            return "可到达";

        case ARM_ERR_X_MIN:
            return "x 太小";

        case ARM_ERR_Z_LOW:
            return "z 太低";

        case ARM_ERR_TOO_FAR:
            return "太远了";

        case ARM_ERR_TOO_CLOSE:
            return "太近了";

        case ARM_ERR_SHOULDER:
            return "大臂超限";

        case ARM_ERR_ELBOW:
            return "肘部超限";

        case ARM_ERR_WRIST:
            return "腕部超限";

        default:
            return "够不到";
    }
}
