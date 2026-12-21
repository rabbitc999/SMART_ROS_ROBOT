#include "bsp_motor.h"
#include "bsp_periph.h"
#include "bsp_safety.h"

/* 电机 PWM 定时器及复用值 */
#define MOTOR_TIM1              TIM1
#define MOTOR_TIM1_AF           GPIO_AF1_TIM1
#define MOTOR_TIM9              TIM9
#define MOTOR_TIM9_AF           GPIO_AF3_TIM9
#define MOTOR_TIM10             TIM10
#define MOTOR_TIM10_AF          GPIO_AF3_TIM10
#define MOTOR_TIM11             TIM11
#define MOTOR_TIM11_AF          GPIO_AF3_TIM11

/* PWM 参数：APB2 定时器时钟 168MHz，PSC=0，ARR=16799 -> 10kHz，占空比 1 步对应 1 个计数值 */
#define MOTOR_TIM_PRESCALER     0
#define MOTOR_TIM_PERIOD        16799
#define MOTOR_PWM_MAX           16799

/* 电机 A：PWMA1=PB8/TIM10_CH1（PWM），PWMA2=PB9/TIM11_CH1（方向） */
#define MOTOR_A_PWM_PORT        GPIOB
#define MOTOR_A_PWM_PIN         GPIO_PIN_8
#define MOTOR_A_DIR_PORT        GPIOB
#define MOTOR_A_DIR_PIN         GPIO_PIN_9

/* 电机 B：PWMB1=PE5/TIM9_CH1（PWM），PWMB2=PE6/TIM9_CH2（方向） */
#define MOTOR_B_PWM_PORT        GPIOE
#define MOTOR_B_PWM_PIN         GPIO_PIN_5
#define MOTOR_B_DIR_PORT        GPIOE
#define MOTOR_B_DIR_PIN         GPIO_PIN_6

/* 电机 C：PWMC2=PE9/TIM1_CH1（PWM），PWMC1=PE11/TIM1_CH2（方向） */
#define MOTOR_C_PWM_PORT        GPIOE
#define MOTOR_C_PWM_PIN         GPIO_PIN_9
#define MOTOR_C_DIR_PORT        GPIOE
#define MOTOR_C_DIR_PIN         GPIO_PIN_11

/* 电机 D：PWMD2=PE13/TIM1_CH3（PWM），PWMD1=PE14/TIM1_CH4（方向） */
#define MOTOR_D_PWM_PORT        GPIOE
#define MOTOR_D_PWM_PIN         GPIO_PIN_13
#define MOTOR_D_DIR_PORT        GPIOE
#define MOTOR_D_DIR_PIN         GPIO_PIN_14

/* 电机总使能脚：PD3，低电平有效 */
#define MOTOR_EN_PORT           GPIOD
#define MOTOR_EN_PIN            GPIO_PIN_3

/* 定时器句柄 */
static TIM_HandleTypeDef s_Tim1Handle;
static TIM_HandleTypeDef s_Tim9Handle;
static TIM_HandleTypeDef s_Tim10Handle;
static TIM_HandleTypeDef s_Tim11Handle;

/* 当前电机控制模式 */
static MotorMode_T s_MotorMode = MOTOR_MODE_DUAL_INPUT;

/*
 * 电机方向表（+1 = 与正占空比同向，-1 = 取反）
 *
 * 2026-11-28 实测（给 10% 正占空比看实物转向，逐步收敛结论）：
 *   - 第一轮判断 A 反了 → 只取反 A；
 *   - 第二轮用户复核后改为 A 正常、B 反了 → 最终 A=+1、B=-1；
 *   - C/D 尚未接轮测试，先保持 +1。
 * 结论反复的原因是没有统一的"前进"基准，后面测 C/D 时请一次只看一个轮子、只改一个元素。
 * 只影响 Motor_SetPWM() 的符号，不改 PWM 通道映射，因此正负极性在示波器/寄存器上仍然对得上。
 * 运行中可用串口命令 `mdir <A~D|all> <1|-1>` 现场翻转，不需要重新烧录。
 */
static int8_t s_MotorDirMap[MOTOR_COUNT] =
{
    (int8_t)(+1), /* MOTOR_A 正常 */
    (int8_t)(-1), /* MOTOR_B 取反 */
    (int8_t)(+1), /* MOTOR_C 待测 */
    (int8_t)(+1)  /* MOTOR_D 待测 */
};

/* 总使能标志 */
uint8_t g_MotorEnableFlag = 1;

/**
  * @brief  初始化单个通用/高级定时器的 PWM 输出
  * @param  handle 定时器句柄
  * @param  instance 定时器实例
  * @retval 无
  * @note   APB2 定时器时钟 168MHz，PSC=0、ARR=16799 时 PWM 频率为 10kHz
  */
static void Motor_InitTimer(TIM_HandleTypeDef *handle, TIM_TypeDef *instance)
{
    BSP_TIM_ClkEnable(instance);

    handle->Instance = instance;
    handle->Init.Prescaler = MOTOR_TIM_PRESCALER;
    handle->Init.Period = MOTOR_TIM_PERIOD;
    handle->Init.CounterMode = TIM_COUNTERMODE_UP;
    handle->Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
    handle->Init.RepetitionCounter = 0;
    handle->Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_ENABLE;
    if (HAL_TIM_PWM_Init(handle) != HAL_OK)
    {
        Assert_Failed(__FILE__, __LINE__);
    }
}

/**
  * @brief  初始化电机 PWM 引脚、定时器及总使能脚
  * @param  无
  * @retval 无
  * @note   引脚来自官方参考源码；总使能 PD3 是外部拨码开关输入（上拉、低有效），不可配置为输出
  */
void Motor_Init(void)
{
    TIM_OC_InitTypeDef sConfigOC = { 0 };

    /* 电机 A/B/C/D 的 PWM 与方向引脚，方向脚同样由定时器通道驱动 */
    BSP_GPIO_InitEx(MOTOR_A_PWM_PORT, MOTOR_A_PWM_PIN, OUT_AF_PP, MOTOR_TIM10_AF);
    BSP_GPIO_InitEx(MOTOR_A_DIR_PORT, MOTOR_A_DIR_PIN, OUT_AF_PP, MOTOR_TIM11_AF);
    BSP_GPIO_InitEx(MOTOR_B_PWM_PORT, MOTOR_B_PWM_PIN, OUT_AF_PP, MOTOR_TIM9_AF);
    BSP_GPIO_InitEx(MOTOR_B_DIR_PORT, MOTOR_B_DIR_PIN, OUT_AF_PP, MOTOR_TIM9_AF);
#if MOTOR_CD_ENABLE
    /* C/D 为预留通道，MOTOR_CD_ENABLE=0 时这 4 个引脚完全不配 */
    BSP_GPIO_InitEx(MOTOR_C_PWM_PORT, MOTOR_C_PWM_PIN, OUT_AF_PP, MOTOR_TIM1_AF);
    BSP_GPIO_InitEx(MOTOR_C_DIR_PORT, MOTOR_C_DIR_PIN, OUT_AF_PP, MOTOR_TIM1_AF);
    BSP_GPIO_InitEx(MOTOR_D_PWM_PORT, MOTOR_D_PWM_PIN, OUT_AF_PP, MOTOR_TIM1_AF);
    BSP_GPIO_InitEx(MOTOR_D_DIR_PORT, MOTOR_D_DIR_PIN, OUT_AF_PP, MOTOR_TIM1_AF);
#endif /* MOTOR_CD_ENABLE */

    /* 总使能脚 PD3：外部拨码开关，低电平有效，配置为上拉输入 */
    BSP_GPIO_Init(MOTOR_EN_PORT, MOTOR_EN_PIN, IN_U);
    g_MotorEnableFlag = 1;

    /* TIM10：电机 A 的 PWMA1 */
    Motor_InitTimer(&s_Tim10Handle, MOTOR_TIM10);
    sConfigOC.OCMode = TIM_OCMODE_PWM1;
    sConfigOC.Pulse = 0;
    sConfigOC.OCPolarity = TIM_OCPOLARITY_HIGH;
    sConfigOC.OCFastMode = TIM_OCFAST_DISABLE;
    if (HAL_TIM_PWM_ConfigChannel(&s_Tim10Handle, &sConfigOC, TIM_CHANNEL_1) != HAL_OK)
    {
        Assert_Failed(__FILE__, __LINE__);
    }
    if (HAL_TIM_PWM_Start(&s_Tim10Handle, TIM_CHANNEL_1) != HAL_OK)
    {
        Assert_Failed(__FILE__, __LINE__);
    }

    /* TIM11：电机 A 的 PWMA2（方向） */
    Motor_InitTimer(&s_Tim11Handle, MOTOR_TIM11);
    if (HAL_TIM_PWM_ConfigChannel(&s_Tim11Handle, &sConfigOC, TIM_CHANNEL_1) != HAL_OK)
    {
        Assert_Failed(__FILE__, __LINE__);
    }
    if (HAL_TIM_PWM_Start(&s_Tim11Handle, TIM_CHANNEL_1) != HAL_OK)
    {
        Assert_Failed(__FILE__, __LINE__);
    }

    /* TIM9：电机 B 的 PWMB1 / PWMB2 */
    Motor_InitTimer(&s_Tim9Handle, MOTOR_TIM9);
    if (HAL_TIM_PWM_ConfigChannel(&s_Tim9Handle, &sConfigOC, TIM_CHANNEL_1) != HAL_OK)
    {
        Assert_Failed(__FILE__, __LINE__);
    }
    if (HAL_TIM_PWM_ConfigChannel(&s_Tim9Handle, &sConfigOC, TIM_CHANNEL_2) != HAL_OK)
    {
        Assert_Failed(__FILE__, __LINE__);
    }
    if (HAL_TIM_PWM_Start(&s_Tim9Handle, TIM_CHANNEL_1) != HAL_OK)
    {
        Assert_Failed(__FILE__, __LINE__);
    }
    if (HAL_TIM_PWM_Start(&s_Tim9Handle, TIM_CHANNEL_2) != HAL_OK)
    {
        Assert_Failed(__FILE__, __LINE__);
    }

#if MOTOR_CD_ENABLE
    /* TIM1：电机 C/D 的 PWMC1/C2/D1/D2，高级定时器需使能主输出 */
    Motor_InitTimer(&s_Tim1Handle, MOTOR_TIM1);
    if (HAL_TIM_PWM_ConfigChannel(&s_Tim1Handle, &sConfigOC, TIM_CHANNEL_1) != HAL_OK)
    {
        Assert_Failed(__FILE__, __LINE__);
    }
    if (HAL_TIM_PWM_ConfigChannel(&s_Tim1Handle, &sConfigOC, TIM_CHANNEL_2) != HAL_OK)
    {
        Assert_Failed(__FILE__, __LINE__);
    }
    if (HAL_TIM_PWM_ConfigChannel(&s_Tim1Handle, &sConfigOC, TIM_CHANNEL_3) != HAL_OK)
    {
        Assert_Failed(__FILE__, __LINE__);
    }
    if (HAL_TIM_PWM_ConfigChannel(&s_Tim1Handle, &sConfigOC, TIM_CHANNEL_4) != HAL_OK)
    {
        Assert_Failed(__FILE__, __LINE__);
    }
    if (HAL_TIM_PWM_Start(&s_Tim1Handle, TIM_CHANNEL_1) != HAL_OK)
    {
        Assert_Failed(__FILE__, __LINE__);
    }
    if (HAL_TIM_PWM_Start(&s_Tim1Handle, TIM_CHANNEL_2) != HAL_OK)
    {
        Assert_Failed(__FILE__, __LINE__);
    }
    if (HAL_TIM_PWM_Start(&s_Tim1Handle, TIM_CHANNEL_3) != HAL_OK)
    {
        Assert_Failed(__FILE__, __LINE__);
    }
    if (HAL_TIM_PWM_Start(&s_Tim1Handle, TIM_CHANNEL_4) != HAL_OK)
    {
        Assert_Failed(__FILE__, __LINE__);
    }
    __HAL_TIM_MOE_ENABLE(&s_Tim1Handle);
#endif /* MOTOR_CD_ENABLE */

    /* 上电默认停转 */
    Motor_Stop();
}

/**
  * @brief  写入指定电机两路 PWM 通道的比较值
  * @param  index 电机编号
  * @param  forwardCcr 正转满占空通道的比较值
  * @param  reverseCcr 反转满占空通道的比较值
  * @retval 无
  * @note   正转时 PWMA1/PWMB2/PWMC1/PWMD2 为满占空，反转时另一路为满占空，
  *         与参考工程 TB6612 双输入差动驱动方式一致
  */
static void Motor_WriteChannel(MotorSelect_T index, uint16_t forwardCcr, uint16_t reverseCcr)
{
    switch (index)
    {
    case MOTOR_A:
    {
// A 电机：正转通道写满占空，反转通道写互补值（TB6612 双输入）
        TIM10->CCR1 = forwardCcr;
        TIM11->CCR1 = reverseCcr;
        break;
    }
    case MOTOR_B:
    {
        TIM9->CCR2 = forwardCcr;
        TIM9->CCR1 = reverseCcr;
        break;
    }
#if MOTOR_CD_ENABLE
    case MOTOR_C:
    {
        TIM1->CCR2 = forwardCcr;
        TIM1->CCR1 = reverseCcr;
        break;
    }
    case MOTOR_D:
    {
        TIM1->CCR3 = forwardCcr;
        TIM1->CCR4 = reverseCcr;
        break;
    }
#endif /* MOTOR_CD_ENABLE */
    default:
    {
        break;
    }
    }
}

/**
  * @brief  设置指定电机的 PWM 值与方向
  * @param  index 电机编号
  * @param  pwm PWM 值，范围 -16799 ~ 16799，正数 = 车前进（各轮极性差异由方向表消化）
  * @retval 无
  * @note   参考工程以一路满占空、一路差动占空驱动 TB6612，速度差为 |pwm|
  */
void Motor_SetPWM(MotorSelect_T index, int16_t pwm)
{
    uint16_t speed;
    uint16_t reduced;

    if (index >= MOTOR_COUNT) { return; }

#if (MOTOR_CD_ENABLE == 0)
    /* C/D 被宏屏蔽：直接返回，不碰任何 TIM1 寄存器 */
    if (index >= MOTOR_C) { return; }
#endif

    if (pwm > MOTOR_PWM_MAX) { pwm = MOTOR_PWM_MAX; }
    if (pwm < -MOTOR_PWM_MAX) { pwm = -MOTOR_PWM_MAX; }

    /* 按方向表取反：调用方永远用「正数 = 前进」的语义，实物极性在这一处兜住 */
    if (s_MotorDirMap[index] < 0)
    {
// 极性统一在这里取反：调用方永远用“正数=前进”，实物接线差异在此抹平
        pwm = (int16_t)(-pwm);
    }

    speed = (pwm >= 0) ? (uint16_t)pwm : (uint16_t)(-pwm);
    /* 输出总闸：软件使能标志、PD3 使能开关、PE0 急停，任一不满足都清零占空比。
       命令层、PS2 手柄、UI 最终都汇到本函数，因此这一处即可覆盖所有调用方。 */
    if ((g_MotorEnableFlag == 0U) || (Safety_IsMotorEnabled() == 0U))
    {
        speed = 0;
    }
// 取补值：由 ARR 减去占空，得到另一路输入通道的比较值
    reduced = MOTOR_TIM_PERIOD - speed;

    switch (s_MotorMode)
    {
    case MOTOR_MODE_BIPOLAR:
    {
        /* 双极性：将 [-MAX, MAX] 线性映射到 [0, ARR] */
        uint16_t mapped = (uint16_t)(((int32_t)pwm + MOTOR_PWM_MAX) / 2);
        Motor_WriteChannel(index, mapped, MOTOR_TIM_PERIOD - mapped);
        break;
    }
    case MOTOR_MODE_UNIPOLAR_NO_EN:
    case MOTOR_MODE_UNIPOLAR_WITH_EN:
    {
        /* 单极性：方向固定，仅由幅值调速 */
        Motor_WriteChannel(index, MOTOR_TIM_PERIOD, reduced);
        break;
    }
    default:
    {
        /* TB6612 双输入模式：正/反转由哪一路满占空决定 */
        if (pwm >= 0)
        {
            Motor_WriteChannel(index, MOTOR_TIM_PERIOD, reduced);
        }
        else
        {
            Motor_WriteChannel(index, reduced, MOTOR_TIM_PERIOD);
        }
        break;
    }
    }
}

/**
  * @brief  设置单个电机的旋转方向
  * @param  index 电机编号
  * @param  dir 方向：-1 取反，其余按 +1 处理
  * @retval 无
  * @note   运行时可直接改，用于现场标定「正占空比 = 车前进」。改完不需要重烧。
  */
void Motor_SetDirection(MotorSelect_T index, int8_t dir)
{
    if (index >= MOTOR_COUNT)
    {
        return;
    }

    s_MotorDirMap[index] = (dir < 0) ? (int8_t)(-1) : (int8_t)(+1);
}

/**
  * @brief  读取单个电机的方向系数
  * @param  index 电机编号
  * @retval +1 或 -1（索引非法时返回 +1）
  */
int8_t Motor_GetDirection(MotorSelect_T index)
{
    if (index >= MOTOR_COUNT)
    {
        return (int8_t)(+1);
    }

    return s_MotorDirMap[index];
}

/**
  * @brief  按百分比设置电机 PWM
  * @param  index 电机编号
  * @param  percent 占空比百分比，-100 ~ 100，正数正转、负数反转
  * @retval 实际写入的 PWM 绝对值（-16799 ~ 16799）
  * @note   100% 对应 MOTOR_PWM_MAX = 16799，10% = 1680。
  *         联调时按百分比下命令更直观，省得自己算 16799 的绝对量。
  *         结果做了四舍五入，避免 10% 被截断成 1679 这种不好复现的数。
  */
int16_t Motor_SetPercent(MotorSelect_T index, float percent)
{
    float pwm;

    if (index >= MOTOR_COUNT)
    {
        return 0;
    }

    if (percent > 100.0f)
    {
        percent = 100.0f;
    }
    if (percent < -100.0f)
    {
        percent = -100.0f;
    }

    pwm = percent * (float)MOTOR_PWM_MAX / 100.0f;

    if (pwm >= 0.0f)
    {
        pwm += 0.5f;
    }
    else
    {
        pwm -= 0.5f;
    }

    Motor_SetPWM(index, (int16_t)pwm);

    return (int16_t)pwm;
}

/**
  * @brief  停止全部电机
  * @param  无
  * @retval 无
  * @note   两路输入同时置 0，TB6612 输出高阻，电机惯性滑行
  */
void Motor_Stop(void)
{
    Motor_WriteChannel(MOTOR_A, 0, 0);
    Motor_WriteChannel(MOTOR_B, 0, 0);
    Motor_WriteChannel(MOTOR_C, 0, 0);
    Motor_WriteChannel(MOTOR_D, 0, 0);
}

/**
  * @brief  设置电机控制模式
  * @param  mode 电机控制模式
  * @retval 无
  * @note   本板硬件为 TB6612 双输入差动驱动，默认使用 MOTOR_MODE_DUAL_INPUT
  */
void Motor_SetMode(MotorMode_T mode)
{
    s_MotorMode = mode;
}

/**
  * @brief  通过软件标志使能电机输出
  * @param  index 电机编号（本板为全局软件使能，仅校验范围）
  * @retval 无
  * @note   硬件总使能来自 PD3 拨码开关（低有效），软件标志仅用于屏蔽输出
  */
void Motor_Enable(MotorSelect_T index)
{
    if (index >= MOTOR_COUNT) { return; }
    g_MotorEnableFlag = 1;
}

/**
  * @brief  通过软件标志失能电机输出
  * @param  index 电机编号（本板为全局软件使能，仅校验范围）
  * @retval 无
  * @note   不改变 PD3 引脚状态，仅清零软件使能标志
  */
void Motor_Disable(MotorSelect_T index)
{
    if (index >= MOTOR_COUNT) { return; }
    g_MotorEnableFlag = 0;
}
