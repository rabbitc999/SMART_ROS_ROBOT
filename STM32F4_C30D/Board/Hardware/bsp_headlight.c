#include "bsp_headlight.h"
#include "bsp_periph.h"

/*
 * 双路 LED 驱动：5V -> LED -> 470Ω -> AO3400A NMOS -> GND，栅极经 100kΩ 由 MCU 驱动
 *
 * 调光方案（2026-11-28 改造）：
 *   原来直接用 GPIO 推挽输出，只能全亮/全灭。现在改为 TIM8 的 PWM 通道驱动栅极：
 *     PC8 = TIM8_CH3（左灯）、PC9 = TIM8_CH4（右灯），GPIO_AF3_TIM8
 *   TIM8 在 APB2 上（168MHz 定时器时钟），PSC 分频到 1MHz、ARR=999 -> PWM 频率 1kHz，
 *   一个 PWM 周期正好 1000 个计数，因此 CCR = percent * 10 就是精确的百分比占空比。
 *   1kHz 远高于人眼闪烁感知，NMOS 开关损耗也可忽略。
 */

/* 引脚与定时器映射 */
#define HEADLIGHT_GPIO_PORT  GPIOC
#define HEADLIGHT_LEFT_PIN   GPIO_PIN_8
#define HEADLIGHT_RIGHT_PIN  GPIO_PIN_9
#define HEADLIGHT_GPIO_AF    GPIO_AF3_TIM8
#define HEADLIGHT_TIM        TIM8
#define HEADLIGHT_LEFT_CH    TIM_CHANNEL_3 /* PC8 -> TIM8_CH3 */
#define HEADLIGHT_RIGHT_CH   TIM_CHANNEL_4 /* PC9 -> TIM8_CH4 */

/* PWM 时基：1MHz 计数、1000 计数一个周期 => 1kHz，占空比分辨率 0.1% */
#define HEADLIGHT_PWM_TICK_HZ 1000000U
#define HEADLIGHT_PWM_PERIOD  999U

/* 定时器句柄 */
static TIM_HandleTypeDef s_HeadlightTimHandle;

/* 各路当前亮度（0~100），用于翻转时恢复与状态查询 */
static uint8_t s_HeadlightBrightness[HEADLIGHT_NUM] = { 0U, 0U };

/**
  * @brief  初始化前照灯 PWM 输出（TIM8_CH3/CH4）
  * @param  无
  * @retval 无
  * @note   PC8、PC9 复用为 TIM8 通道，初始化后两路亮度均为 0（熄灭）。
  *         定时器时钟按 APB2 分频情况计算：APB2 预分频不为 1 时定时器时钟是 PCLK2 的 2 倍。
  */
void Headlight_Init(void)
{
    TIM_OC_InitTypeDef sConfigOC = { 0 };
    uint32_t pclk2;
    uint32_t timClock;
    uint32_t prescaler;

    /* 1. 引脚复用：PC8/PC9 -> AF3(TIM8) 复用推挽 */
    BSP_GPIO_ClkEnable(HEADLIGHT_GPIO_PORT);
    BSP_GPIO_InitEx(HEADLIGHT_GPIO_PORT, HEADLIGHT_LEFT_PIN, OUT_AF_PP, HEADLIGHT_GPIO_AF);
    BSP_GPIO_InitEx(HEADLIGHT_GPIO_PORT, HEADLIGHT_RIGHT_PIN, OUT_AF_PP, HEADLIGHT_GPIO_AF);

    /* 2. 定时器时基：1MHz 计数、ARR=999 -> 1kHz PWM */
    BSP_TIM_ClkEnable(HEADLIGHT_TIM);
    pclk2 = HAL_RCC_GetPCLK2Freq();
    if ((RCC->CFGR & RCC_CFGR_PPRE2) != RCC_CFGR_PPRE2_DIV1)
    {
        timClock = pclk2 * 2U;
    }
    else
    {
        timClock = pclk2;
    }
    prescaler = timClock / HEADLIGHT_PWM_TICK_HZ;
    if (prescaler == 0U)
    {
        prescaler = 1U;
    }

    s_HeadlightTimHandle.Instance = HEADLIGHT_TIM;
    s_HeadlightTimHandle.Init.Prescaler = prescaler - 1U;
    s_HeadlightTimHandle.Init.Period = HEADLIGHT_PWM_PERIOD;
    s_HeadlightTimHandle.Init.CounterMode = TIM_COUNTERMODE_UP;
    s_HeadlightTimHandle.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
    s_HeadlightTimHandle.Init.RepetitionCounter = 0U; /* 高级定时器必须显式清零 */
    s_HeadlightTimHandle.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_ENABLE;
    if (HAL_TIM_PWM_Init(&s_HeadlightTimHandle) != HAL_OK)
    {
        Assert_Failed(__FILE__, __LINE__);
    }

    /* 3. 两路 PWM 通道：初始占空比 0，高电平有效（NMOS 低边驱动，高电平点亮） */
    sConfigOC.OCMode = TIM_OCMODE_PWM1;
    sConfigOC.Pulse = 0U;
    sConfigOC.OCPolarity = TIM_OCPOLARITY_HIGH;
    sConfigOC.OCFastMode = TIM_OCFAST_DISABLE;
    sConfigOC.OCIdleState = TIM_OCIDLESTATE_RESET;
    sConfigOC.OCNIdleState = TIM_OCNIDLESTATE_RESET;

    if (HAL_TIM_PWM_ConfigChannel(&s_HeadlightTimHandle, &sConfigOC, HEADLIGHT_LEFT_CH) != HAL_OK)
    {
        Assert_Failed(__FILE__, __LINE__);
    }
    if (HAL_TIM_PWM_ConfigChannel(&s_HeadlightTimHandle, &sConfigOC, HEADLIGHT_RIGHT_CH) != HAL_OK)
    {
        Assert_Failed(__FILE__, __LINE__);
    }

    if (HAL_TIM_PWM_Start(&s_HeadlightTimHandle, HEADLIGHT_LEFT_CH) != HAL_OK)
    {
        Assert_Failed(__FILE__, __LINE__);
    }
    if (HAL_TIM_PWM_Start(&s_HeadlightTimHandle, HEADLIGHT_RIGHT_CH) != HAL_OK)
    {
        Assert_Failed(__FILE__, __LINE__);
    }

    /* 4. 初始熄灭 */
    Headlight_AllOff();
}

/**
  * @brief  写单路 PWM 占空比（内部函数）
  * @param  index 灯编号，0=左(PC8)，1=右(PC9)
  * @param  percent 亮度百分比 0~100
  * @retval 无
  * @note   1kHz 时基下 ARR+1=1000，所以 CCR = 1000*percent/100 = percent*10，
  *         百分之十就是精确的 10.0% 占空比
  */
static void Headlight_Apply(uint8_t index, uint8_t percent)
{
    uint32_t ccr;

    if (index >= HEADLIGHT_NUM)
    {
        return;
    }

    if (percent > 100U)
    {
        percent = 100U;
    }

    ccr = ((uint32_t)(HEADLIGHT_TIM->ARR + 1U) * (uint32_t)percent) / 100U;

    if (index == 0U)
    {
        HEADLIGHT_TIM->CCR3 = ccr;
    }
    else
    {
        HEADLIGHT_TIM->CCR4 = ccr;
    }

    s_HeadlightBrightness[index] = percent;
}

/**
  * @brief  设置指定前照灯亮度
  * @param  index 灯编号，0=左(PC8)，1=右(PC9)
  * @param  percent 亮度百分比 0~100，大于 100 按 100 处理
  * @retval 无
  * @note   0 = 熄灭，100 = 全亮；越界编号忽略
  */
void Headlight_SetBrightness(uint8_t index, uint8_t percent)
{
    Headlight_Apply(index, percent);
}

/**
  * @brief  设置全部前照灯亮度
  * @param  percent 亮度百分比 0~100
  * @retval 无
  */
void Headlight_AllSetBrightness(uint8_t percent)
{
    uint8_t index;

    for (index = 0U; index < HEADLIGHT_NUM; index++)
    {
        Headlight_Apply(index, percent);
    }
}

/**
  * @brief  读取指定前照灯的当前亮度
  * @param  index 灯编号，0=左(PC8)，1=右(PC9)
  * @retval 亮度百分比 0~100，越界返回 0
  */
uint8_t Headlight_GetBrightness(uint8_t index)
{
    if (index >= HEADLIGHT_NUM)
    {
        return 0U;
    }

    return s_HeadlightBrightness[index];
}

/**
  * @brief  点亮指定前照灯（全亮 100%）
  * @param  index 灯编号，0=左(PC8)，1=右(PC9)
  * @retval 无
  */
void Headlight_On(uint8_t index)
{
    Headlight_Apply(index, 100U);
}

/**
  * @brief  熄灭指定前照灯（占空比 0）
  * @param  index 灯编号，0=左(PC8)，1=右(PC9)
  * @retval 无
  */
void Headlight_Off(uint8_t index)
{
    Headlight_Apply(index, 0U);
}

/**
  * @brief  翻转指定前照灯状态
  * @param  index 灯编号，0=左(PC8)，1=右(PC9)
  * @retval 无
  * @note   当前亮度为 0 时切到全亮，否则切到熄灭；越界编号忽略
  */
void Headlight_Toggle(uint8_t index)
{
    if (index >= HEADLIGHT_NUM)
    {
        return;
    }

    if (s_HeadlightBrightness[index] == 0U)
    {
        Headlight_Apply(index, 100U);
    }
    else
    {
        Headlight_Apply(index, 0U);
    }
}

/**
  * @brief  设置指定前照灯状态
  * @param  index 灯编号，0=左(PC8)，1=右(PC9)
  * @param  state 0-熄灭，非0-全亮
  * @retval 无
  */
void Headlight_Set(uint8_t index, uint8_t state)
{
    Headlight_Apply(index, (state != 0U) ? 100U : 0U);
}

/**
  * @brief  点亮全部前照灯（全亮）
  * @param  无
  * @retval 无
  */
void Headlight_AllOn(void)
{
    Headlight_AllSetBrightness(100U);
}

/**
  * @brief  熄灭全部前照灯
  * @param  无
  * @retval 无
  * @note   Headlight_Init 会调用本函数，保证上电默认全灭
  */
void Headlight_AllOff(void)
{
    Headlight_AllSetBrightness(0U);
}
