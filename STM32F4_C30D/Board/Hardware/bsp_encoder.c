#include "bsp_encoder.h"
#include "bsp_periph.h"

/* 编码器 A：TIM2，CH1=PA15 / CH2=PB3，AF1 */
#define ENCODER_A_TIM         TIM2
#define ENCODER_A_CH1_PORT    GPIOA
#define ENCODER_A_CH1_PIN     GPIO_PIN_15
#define ENCODER_A_CH2_PORT    GPIOB
#define ENCODER_A_CH2_PIN     GPIO_PIN_3
#define ENCODER_A_AF          GPIO_AF1_TIM2

/* 编码器 B：TIM3，CH1=PB4 / CH2=PB5，AF2 */
#define ENCODER_B_TIM         TIM3
#define ENCODER_B_CH1_PORT    GPIOB
#define ENCODER_B_CH1_PIN     GPIO_PIN_4
#define ENCODER_B_CH2_PORT    GPIOB
#define ENCODER_B_CH2_PIN     GPIO_PIN_5
#define ENCODER_B_AF          GPIO_AF2_TIM3

/* 编码器 C：TIM4，CH1=PB6 / CH2=PB7，AF2 */
#define ENCODER_C_TIM         TIM4
#define ENCODER_C_CH1_PORT    GPIOB
#define ENCODER_C_CH1_PIN     GPIO_PIN_6
#define ENCODER_C_CH2_PORT    GPIOB
#define ENCODER_C_CH2_PIN     GPIO_PIN_7
#define ENCODER_C_AF          GPIO_AF2_TIM4

/* 编码器 D：TIM5，CH1=PA0 / CH2=PA1，AF2 */
#define ENCODER_D_TIM         TIM5
#define ENCODER_D_CH1_PORT    GPIOA
#define ENCODER_D_CH1_PIN     GPIO_PIN_0
#define ENCODER_D_CH2_PORT    GPIOA
#define ENCODER_D_CH2_PIN     GPIO_PIN_1
#define ENCODER_D_AF          GPIO_AF2_TIM5

/* 编码器计数周期，与参考工程 ENCODER_TIM_PERIOD 一致 */
#define ENCODER_TIM_PERIOD    65535

/* 定时器句柄 */
static TIM_HandleTypeDef s_TimEncode[ENCODER_COUNT] = { 0 };

/**
  * @brief  初始化单个定时器为编码器接口模式
  * @param  handle 定时器句柄
  * @param  instance 定时器实例
  * @retval 无
  * @note   TI1&TI2 双边沿计数，计数周期 65535，输入滤波 0xF
  */
static void Encoder_InitTimer(TIM_HandleTypeDef *handle, TIM_TypeDef *instance)
{
    TIM_Encoder_InitTypeDef sConfig = { 0 };
    TIM_MasterConfigTypeDef sMasterConfig = { 0 };

    BSP_TIM_ClkEnable(instance);

    handle->Instance = instance;
    handle->Init.Prescaler = 0;
    handle->Init.CounterMode = TIM_COUNTERMODE_UP;
    handle->Init.Period = ENCODER_TIM_PERIOD;
    handle->Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
    handle->Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;

    sConfig.EncoderMode = TIM_ENCODERMODE_TI12;
    sConfig.IC1Polarity = TIM_ICPOLARITY_RISING;
    sConfig.IC1Selection = TIM_ICSELECTION_DIRECTTI;
    sConfig.IC1Prescaler = TIM_ICPSC_DIV1;
    sConfig.IC1Filter = 0xF;
    sConfig.IC2Polarity = TIM_ICPOLARITY_RISING;
    sConfig.IC2Selection = TIM_ICSELECTION_DIRECTTI;
    sConfig.IC2Prescaler = TIM_ICPSC_DIV1;
    sConfig.IC2Filter = 0xF;
    if (HAL_TIM_Encoder_Init(handle, &sConfig) != HAL_OK)
    {
        Assert_Failed(__FILE__, __LINE__);
    }

    sMasterConfig.MasterOutputTrigger = TIM_TRGO_RESET;
    sMasterConfig.MasterSlaveMode = TIM_MASTERSLAVEMODE_DISABLE;
    if (HAL_TIMEx_MasterConfigSynchronization(handle, &sMasterConfig) != HAL_OK)
    {
        Assert_Failed(__FILE__, __LINE__);
    }
}

/**
  * @brief  初始化四路编码器（TIM2/3/4/5）为编码器模式并启动计数
  * @param  无
  * @retval 无
  * @note   引脚分配来自官方参考源码，复用值使用 STM32F4 HAL 宏
  */
void Encoder_Init(void)
{
    Encoder_InitTimer(&s_TimEncode[ENCODER_A], ENCODER_A_TIM);
    Encoder_InitTimer(&s_TimEncode[ENCODER_B], ENCODER_B_TIM);
    Encoder_InitTimer(&s_TimEncode[ENCODER_C], ENCODER_C_TIM);
    Encoder_InitTimer(&s_TimEncode[ENCODER_D], ENCODER_D_TIM);

    /* ENCODER_A：TIM2 CH1=PA15 / CH2=PB3 */
    BSP_GPIO_InitEx(ENCODER_A_CH1_PORT, ENCODER_A_CH1_PIN, OUT_AF_PP, ENCODER_A_AF);
    BSP_GPIO_InitEx(ENCODER_A_CH2_PORT, ENCODER_A_CH2_PIN, OUT_AF_PP, ENCODER_A_AF);

    /* ENCODER_B：TIM3 CH1=PB4 / CH2=PB5 */
    BSP_GPIO_InitEx(ENCODER_B_CH1_PORT, ENCODER_B_CH1_PIN, OUT_AF_PP, ENCODER_B_AF);
    BSP_GPIO_InitEx(ENCODER_B_CH2_PORT, ENCODER_B_CH2_PIN, OUT_AF_PP, ENCODER_B_AF);

    /* ENCODER_C：TIM4 CH1=PB6 / CH2=PB7 */
    BSP_GPIO_InitEx(ENCODER_C_CH1_PORT, ENCODER_C_CH1_PIN, OUT_AF_PP, ENCODER_C_AF);
    BSP_GPIO_InitEx(ENCODER_C_CH2_PORT, ENCODER_C_CH2_PIN, OUT_AF_PP, ENCODER_C_AF);

    /* ENCODER_D：TIM5 CH1=PA0 / CH2=PA1 */
    BSP_GPIO_InitEx(ENCODER_D_CH1_PORT, ENCODER_D_CH1_PIN, OUT_AF_PP, ENCODER_D_AF);
    BSP_GPIO_InitEx(ENCODER_D_CH2_PORT, ENCODER_D_CH2_PIN, OUT_AF_PP, ENCODER_D_AF);

    /* 启动编码器计数 */
    HAL_TIM_Encoder_Start(&s_TimEncode[ENCODER_A], TIM_CHANNEL_ALL);
    HAL_TIM_Encoder_Start(&s_TimEncode[ENCODER_B], TIM_CHANNEL_ALL);
    HAL_TIM_Encoder_Start(&s_TimEncode[ENCODER_C], TIM_CHANNEL_ALL);
    HAL_TIM_Encoder_Start(&s_TimEncode[ENCODER_D], TIM_CHANNEL_ALL);
}

/**
  * @brief  读取指定编码器的计数值并清零
  * @param  index 编码器编号
  * @retval 编码器计数值（有符号 16 位）
  * @note   与参考工程一致，读取后立刻将 CNT 清零
  */
int16_t Encoder_GetCounter(EncoderSelect_T index)
{
    int16_t count;

    switch (index)
    {
    case ENCODER_A:
    {
        count = (int16_t)ENCODER_A_TIM->CNT;
        ENCODER_A_TIM->CNT = 0;
        return count;
    }
    case ENCODER_B:
    {
        count = (int16_t)ENCODER_B_TIM->CNT;
        ENCODER_B_TIM->CNT = 0;
        return count;
    }
    case ENCODER_C:
    {
        count = (int16_t)ENCODER_C_TIM->CNT;
        ENCODER_C_TIM->CNT = 0;
        return count;
    }
    case ENCODER_D:
    {
        count = (int16_t)ENCODER_D_TIM->CNT;
        ENCODER_D_TIM->CNT = 0;
        return count;
    }
    default:
    {
        return 0;
    }
    }
}

/**
  * @brief  清零全部编码器计数值
  * @param  无
  * @retval 无
  * @note   直接写 TIM2/3/4/5 的 CNT 寄存器
  */
void Encoder_Clear(void)
{
    TIM2->CNT = 0;
    TIM3->CNT = 0;
    TIM4->CNT = 0;
    TIM5->CNT = 0;
}
