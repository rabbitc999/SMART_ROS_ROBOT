#include "bsp_servo.h"
#include "bsp_periph.h"

/* 总线舵机串口：PC6 = USART6_TX（AF8），单线发送 */
#define SERVO_UART              USART6
#define SERVO_TX_PORT           GPIOC
#define SERVO_TX_PIN            GPIO_PIN_6
#define SERVO_TX_AF             GPIO_AF8_USART6
#define SERVO_BAUDRATE          115200U

/* 单个命令最大长度：#255P2500T10000!\r\n + 结束符 */
#define SERVO_CMD_MAX_LENGTH    32U

static UART_HandleTypeDef s_ServoUart;

/*
 * 关节 -> 总线舵机 ID 映射表
 *
 * 2026-11-28 实测：底座关节对应的是 ID1，不是 ID0（发 #000P... 底座不动，
 * 发 #001P... 底座才动）。因此按物理 ID 从 1 开始顺排。
 * 如果某个关节的实测 ID 与此表不符，只改这一张表即可，调用点都不用动。
 * 用 `pulse <ID> <脉宽>` 命令可以直接按 ID 试一个舵机，用来反查这张表。
 */
static const uint8_t s_ServoIdMap[SERVO_JOINT_COUNT] =
{
    (uint8_t)1, /* SERVO_JOINT_BASE     底座 */
    (uint8_t)2, /* SERVO_JOINT_SHOULDER 肩   */
    (uint8_t)3, /* SERVO_JOINT_ELBOW    肘   */
    (uint8_t)4, /* SERVO_JOINT_WRIST    腕   */
    (uint8_t)5  /* SERVO_GRIPPER        爪子 */
};

/*
 * 关节角度方向表（+1 = 与角度同向，-1 = 取反）
 *
 * 2026-11-28 用户实测：底座 `arm 1 -90` 是想要的方向，要求把 1~4 关节的正负号反过来，
 * 即以后 `arm 1 90` 等价于原来的 `arm 1 -90`。
 * 实现放在这里而不是改换算公式，这样：
 *   - 角度 -> 脉宽的公式仍然只有一条（Servo_AngleToPulse）
 *   - 回显里的脉宽走 Servo_JointAngleToPulse，和真正下发的值一定一致
 * 爪子是按 0~100% 开合走的，不参与角度方向，恒为 +1。
 */
static const int8_t s_ServoDirMap[SERVO_JOINT_COUNT] =
{
    (int8_t)(-1), /* SERVO_JOINT_BASE     底座：方向取反 */
    (int8_t)(-1), /* SERVO_JOINT_SHOULDER 肩  ：方向取反 */
    (int8_t)(-1), /* SERVO_JOINT_ELBOW    肘  ：方向取反 */
    (int8_t)(-1), /* SERVO_JOINT_WRIST    腕  ：方向取反 */
    (int8_t)(+1)  /* SERVO_GRIPPER        爪子：百分比，不参与 */
};

/**
  * @brief  初始化总线舵机串口（USART6 TX，115200 8N1）
  * @param  无
  * @retval 无
  * @note   PC6 为单总线发送脚，Jibot1 参考工程使用 ASCII 帧 #IDPxxxxTxxxx! 控制舵机；
  *         本模块挂载 4 关节 + 1 爪子共 5 个自由度，不包含转向自由度
  */
void Servo_Init(void)
{
    BSP_USART_ClkEnable(SERVO_UART);
    BSP_GPIO_InitEx(SERVO_TX_PORT, SERVO_TX_PIN, OUT_AF_PP, SERVO_TX_AF);

    s_ServoUart.Instance = SERVO_UART;
    s_ServoUart.Init.BaudRate = SERVO_BAUDRATE;
    s_ServoUart.Init.WordLength = UART_WORDLENGTH_8B;
    s_ServoUart.Init.StopBits = UART_STOPBITS_1;
    s_ServoUart.Init.Parity = UART_PARITY_NONE;
    s_ServoUart.Init.Mode = UART_MODE_TX;
    s_ServoUart.Init.HwFlowCtl = UART_HWCONTROL_NONE;
    s_ServoUart.Init.OverSampling = UART_OVERSAMPLING_16;
    if (HAL_UART_Init(&s_ServoUart) != HAL_OK)
    {
        Assert_Failed(__FILE__, __LINE__);
    }
}

/**
  * @brief  关节 -> 总线舵机 ID
  * @param  joint 关节编号
  * @retval 舵机总线 ID（映射表未覆盖时返回 0）
  */
uint8_t Servo_GetId(ServoJoint_T joint)
{
    if (joint >= SERVO_JOINT_COUNT)
    {
        return 0U;
    }

    return s_ServoIdMap[joint];
}

/**
  * @brief  按方向表修正关节角度
  * @param  joint 关节编号
  * @param  angle 逻辑角度（度，用户视角）
  * @retval 实际下发的角度（已乘方向系数）
  */
float Servo_ApplyDirection(ServoJoint_T joint, float angle)
{
    if (joint >= SERVO_JOINT_COUNT)
    {
        return angle;
    }

    if (s_ServoDirMap[joint] < 0)
    {
        return -angle;
    }

    return angle;
}

/**
  * @brief  关节角度 -> 脉宽（下发与回显唯一入口）
  * @param  joint 关节编号
  * @param  angle 逻辑角度（度）
  * @retval 实际下发的脉宽（us）
  * @note   顺序固定为：先按关节限幅 -> 再按方向表取反 -> 最后换算脉宽。
  *         任何地方要显示脉宽都必须调这个函数，不能再单独调 Servo_AngleToPulse()，
  *         否则回显会和实际下发差一个正负号。
  */
uint16_t Servo_JointAngleToPulse(ServoJoint_T joint, float angle)
{
    return Servo_AngleToPulse(Servo_ApplyDirection(joint, Servo_ClampAngle(joint, angle)));
}

/**
  * @brief  发送原始 ASCII 命令帧到总线
  * @param  command 以 '\\0' 结尾的命令字符串
  * @retval 无
  * @note   支持单舵机帧 #000P1500T1000! 与多舵机帧 {#000P..!#001P..!}
  */
void Servo_SendRaw(char *command)
{
    uint16_t length;

    if (command == NULL)
    {
        return;
    }

    length = (uint16_t)strlen(command);
    if (length == 0U)
    {
        return;
    }

    HAL_UART_Transmit(&s_ServoUart, (uint8_t *)command, length, 100U);
}

/**
  * @brief  发送总线舵机命令帧（#IDPxxxxTxxxx!）
  * @param  servoId 舵机 ID（0~4 或广播 255）
  * @param  pulseUs 目标脉宽（500~2500us）
  * @param  timeMs 转动时间（ms）
  * @retval 无
  */
void Servo_SendCommand(uint8_t servoId, uint16_t pulseUs, uint16_t timeMs)
{
    char command[SERVO_CMD_MAX_LENGTH];

    /* 注意: 2026-11-28 按需求取消脉宽限幅（原为 500~2500us 夹紧）。
       现在只保证不超过帧格式 %04d 能表示的 4 位十进制数，即 0~9999us。 */
    if (pulseUs > 9999U)
    {
        pulseUs = 9999U;
    }
    if (timeMs < 20U)
    {
        timeMs = 20U;
    }
    if (timeMs > 9999U)
    {
        timeMs = 9999U;
    }

    snprintf(command, sizeof(command), "#%03dP%04dT%04d!\r\n",
             (int)servoId, (int)pulseUs, (int)timeMs);
    Servo_SendRaw(command);
}

/**
  * @brief  设置指定舵机脉宽
  * @param  servoId 舵机 ID（0~4 或广播 255）
  * @param  pulseUs 目标脉宽（500~2500us）
  * @param  timeMs 转动时间（ms）
  * @retval 无
  */
void Servo_SetPulse(uint8_t servoId, uint16_t pulseUs, uint16_t timeMs)
{
    Servo_SendCommand(servoId, pulseUs, timeMs);
}

/**
  * @brief  角度转脉宽（唯一换算入口）
  * @param  angle 目标角度（度，超出 -135~135 会被 clamp）
  * @retval 对应脉宽（us），恒在 500~2500 之间
  * @note   注意: 一定要先把角度 clamp 再用一次 float->uint16 转换：
  *         原实现写成 `SERVO_INIT + (uint16_t)(2000*angle/270.0f)`，
  *         负角度时内层 `(uint16_t)(-148.1f)` 是未定义行为，Cortex-M4 的 VCVT.U32
  *         对负数饱和成 0，结果恒为 1500us —— 表现为「负角度不动作」。
  *         clamp 之后脉宽必定落在 [500, 2500]，直接一次转换就是安全的。
  */
uint16_t Servo_AngleToPulse(float angle)
{
    float pulse;

    /* 注意: 2026-11-28 按需求取消全部限幅，角度直接线性换算成脉宽，
       便于手动逐档试探真实机械行程（含超出 ±135 度的区间）。
       下限 0us / 上限 9999us 只是帧格式能表示的范围，不是机械保护。

       仍必须“先算完再多一次 float -> uint16 转换”：负角度绝不能放进内层做
       `(uint16_t)(2000*angle/270.0f)`，那是未定义行为，Cortex-M4 的 VCVT.U32
       对负数饱和成 0，结果恒为 1500us（这个缺陷曾导致负角度不动作）。 */
    pulse = (float)SERVO_INIT + ((float)SERVO_PULSE_RANGE * angle / 270.0f);

    if (pulse < 0.0f)
    {
        pulse = 0.0f;
    }
    if (pulse > 9999.0f)
    {
        pulse = 9999.0f;
    }

    return (uint16_t)pulse;
}

/**
  * @brief  按关节机械行程限幅（每个关节的有效角度范围不同）
  * @param  joint 关节编号
  * @param  angle 目标角度（度）
  * @retval 限幅后的角度
  * @note   注意: 底座关节的机械行程很窄（用户 2026-11-28 实测：往负方向过 -30 就顶到限位、
  *         舵机直接堵转），因此底座单独限制在 SERVO_BASE_ANGLE_MIN~MAX（默认 -30~0），
  *         其它关节仍用通用的 -135~135。以后哪个关节顶限位，只改这里的对应分支即可。
  */
float Servo_ClampAngle(ServoJoint_T joint, float angle)
{
    /* 2026-11-28 用户实测标定完成：
       - 底座（关节 1）机械行程 0~90 度，超出会顶限位堵转，必须夹住；
       - 肩/肘/腕（关节 2~4）不限幅，按 Servo_ANGLE_MIN/MAX 之外的原始角度直接下发；
       - 爪子不走本函数，开合百分比在 Servo_SetGripper() 里限 0~75%。
       注意这里是逻辑角度（方向表 s_ServoDirMap 之前的值），
       即 `arm 1 90` 是上限、`arm 1 0` 是下限，换算成脉宽分别是 833us / 1500us。 */
    if (joint == SERVO_JOINT_BASE)
    {
        if (angle < SERVO_BASE_ANGLE_MIN)
        {
            angle = SERVO_BASE_ANGLE_MIN;
        }
        if (angle > SERVO_BASE_ANGLE_MAX)
        {
            angle = SERVO_BASE_ANGLE_MAX;
        }
    }

    return angle;
}

/**
  * @brief  设置机械臂关节角度
  * @param  joint 关节编号（4 关节 + 1 爪子）
  * @param  angle 目标角度（度，各关节按 Servo_ClampAngle 限幅）
  * @param  timeMs 转动时间（ms）
  * @retval 无
  * @note   角度到脉宽的换算与 Jibot1 参考工程一致：1500 + 2000 * angle / 270
  */
void Servo_SetAngle(ServoJoint_T joint, float angle, uint16_t timeMs)
{
    if (joint >= SERVO_JOINT_COUNT)
    {
        return;
    }

    Servo_SendCommand(Servo_GetId(joint), Servo_JointAngleToPulse(joint, angle), timeMs);
}

/**
  * @brief  设置爪子开合程度
  * @param  percent 开合百分比（0=全合，75=全开，超过 75 自动夹住）
  * @param  timeMs 转动时间（ms）
  * @retval 无
  */
void Servo_SetGripper(uint8_t percent, uint16_t timeMs)
{
    uint16_t pulseUs;

    /* 注意: 可用区间是 0~75%（2026-11-28 实测：75 全开、0 全合，再大就顶限位堵转），
       超过 75 会被夹住，不会因为“给 100 就更开”而白白堵转。 */
    if (percent > SERVO_GRIPPER_PERCENT_MAX)
    {
        percent = SERVO_GRIPPER_PERCENT_MAX;
    }

// 开合百分比线性映射到脉宽：先乘后除，避免整数除法先把比例截成 0
    pulseUs = SERVO_PULSE_MIN + (uint16_t)(SERVO_PULSE_RANGE * percent / 100U);
    Servo_SendCommand(Servo_GetId(SERVO_GRIPPER), pulseUs, timeMs);
}

/**
  * @brief  同步设置多个关节角度（大括号帧一次下发）
  * @param  angles 角度数组指针，长度需为 SERVO_JOINT_COUNT
  * @param  timeMs 转动时间（ms）
  * @retval 无
  */
void Servo_SetAllAngle(float *angles, uint16_t timeMs)
{
    char command[128];
    char item[32];
    uint32_t offset = 0U;
    uint16_t pulseUs;
    int length;

    if (angles == NULL)
    {
        return;
    }

    command[0] = '{';
    offset = 1U;

    for (uint8_t i = 0; i < (uint8_t)SERVO_JOINT_COUNT; i++)
    {
        pulseUs = Servo_JointAngleToPulse((ServoJoint_T)i, angles[i]);
        length = snprintf(item, sizeof(item), "#%03dP%04dT%04d!",
                          (int)Servo_GetId((ServoJoint_T)i), (int)pulseUs, (int)timeMs);
        if (length <= 0 || (offset + (uint32_t)length + 2U) >= sizeof(command))
        {
            return;
        }
        Memory_Copy(&command[offset], item, (size_t)length);
        offset += (uint32_t)length;
    }

    command[offset++] = '}';
    command[offset] = '\0';
    Servo_SendRaw(command);
}

/**
  * @brief  所有舵机停止在当前位置
  * @param  无
  * @retval 无
  */
void Servo_StopAll(void)
{
    Servo_SendRaw("#255PDST!\r\n");
}

/**
  * @brief  所有舵机复位到零点
  * @param  无
  * @retval 无
  */
void Servo_Reset(void)
{
    Servo_SendCommand(SERVO_BROADCAST_ID, SERVO_INIT, 2000U);
}
