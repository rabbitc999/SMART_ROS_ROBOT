#include "bsp_battery.h"
#include "bsp_periph.h"

/* ADC1 句柄，所有电池/传感器通道共用 */
static ADC_HandleTypeDef s_AdcHandle;

/*
 * 本工程这份 HAL 的 adc_ex 模块只有注入组与多模式接口，没有
 * HAL_ADCEx_Calibration_Start()，而 CMSIS 的 stm32f407xx.h 也没定义
 * RSTCAL/CAL 这两位，所以按 RM0090 的 ADC_CR2 定义自己补上。
 *   bit2 CAL     启动自校准，硬件完成后自清零
 *   bit3 RSTCAL  复位校准寄存器，硬件完成后自清零
 */
#define BSP_ADC_CR2_CAL      (0x1UL << 2)
#define BSP_ADC_CR2_RSTCAL   (0x1UL << 3)

/* 电压换算修正系数的运行值，由参数区下发 */
static float s_Revise = BATTERY_VOLTAGE_REVISE;

/* VREFINT 反算出来的实际 VDDA，单位 mV。默认 3300，
   Battery_Init() 里用工厂校准值刷新一次 */
static uint16_t s_VddaMv = (uint16_t)(BATTERY_ADC_VREF * 1000.0f);

/**
  * @brief  ADC 自校准
  * @param  无
  * @retval 无
  * @note   不做校准的话零漂可达几十个 LSB，经 11:1 分压折算到电池端就是几百 mV，
  *         表现是"读数稳定但整体偏高/偏低"。必须在 ADON=0 时做，因此调用点
  *         放在 HAL_ADC_Init() 之后、第一次 HAL_ADC_Start() 之前。
  *         两处等待都加了计数上限，避免 ADC 时钟没开时死等把整机挂住。
  */
static void Battery_AdcCalibrate(void)
{
    uint32_t guard;

    /* 1. 复位校准寄存器 */
// 软件看门上限：ADC 时钟未开时防止校准等待死循环挂住整机
    guard = 0x000FFFFFUL;
    ADC1->CR2 |= BSP_ADC_CR2_RSTCAL;
    while (((ADC1->CR2 & BSP_ADC_CR2_RSTCAL) != 0UL) && (guard > 0UL))
    {
        guard--;
    }

    /* 2. 启动自校准，等硬件清零 */
    guard = 0x000FFFFFUL;
    ADC1->CR2 |= BSP_ADC_CR2_CAL;
    while (((ADC1->CR2 & BSP_ADC_CR2_CAL) != 0UL) && (guard > 0UL))
    {
        guard--;
    }
}

/**
  * @brief  VREFINT 启动等待
  * @param  无
  * @retval 无
  * @note   TSVREFE 刚置位时内部基准的输出还没建立（RM0090 给 tSTART 最大 3us），
  *         紧接着转换会读到建立过程中的电平，算出来的 VDDA 一次一个值。
  *         这里用固定空转而不是 HAL_Delay：Battery_Init() 有可能在 SysTick
  *         起来之前被调用，那时 HAL_Delay 会死等 uwTick 永不返回。
  */
static void Battery_VrefintDelay(void)
{
    volatile uint32_t i;

// 空转约 0.2ms @168MHz：等 VREFINT 建立，不能用 HAL_Delay（SysTick 可能未起）
    for (i = 0U; i < 12000U; i++)
    {
        /* 空转 ~0.2ms @168MHz，远大于 3us 的建立时间 */
    }
}

/**
  * @brief  初始化电池电压检测及传感器采样所需的 ADC1
  * @param  无
  * @retval 无
  * @note   PB0(IN8) 电池、PB1(IN9) 电位器、PC4(IN14)/PA4(IN4)/PA5(IN5) 传感器
  *         统一使用 ADC1，12 位分辨率、软件触发、单次转换、480 周期采样。
  */
void Battery_Init(void)
{
    ADC_ChannelConfTypeDef sConfig = { 0 };

    /* 使能 ADC1 时钟 */
    __HAL_RCC_ADC1_CLK_ENABLE();

    /* 配置模拟输入引脚 */
    BSP_GPIO_Init(GPIOB, GPIO_PIN_1, ANALOG);
    BSP_GPIO_Init(GPIOB, GPIO_PIN_0, ANALOG);
    BSP_GPIO_Init(GPIOC, GPIO_PIN_4, ANALOG);
    BSP_GPIO_Init(GPIOA, GPIO_PIN_4 | GPIO_PIN_5, ANALOG);

    /* ADC1 基本参数：PCLK2(84MHz) / 4 = 21MHz */
    s_AdcHandle.Instance = ADC1;
    s_AdcHandle.Init.ClockPrescaler = ADC_CLOCK_SYNC_PCLK_DIV4;
    s_AdcHandle.Init.Resolution = ADC_RESOLUTION_12B;
    s_AdcHandle.Init.ScanConvMode = DISABLE;
    s_AdcHandle.Init.ContinuousConvMode = DISABLE;
    s_AdcHandle.Init.DiscontinuousConvMode = DISABLE;
    s_AdcHandle.Init.ExternalTrigConvEdge = ADC_EXTERNALTRIGCONVEDGE_NONE;
    s_AdcHandle.Init.ExternalTrigConv = ADC_SOFTWARE_START;
    s_AdcHandle.Init.DataAlign = ADC_DATAALIGN_RIGHT;
    s_AdcHandle.Init.NbrOfConversion = 1;
    s_AdcHandle.Init.EOCSelection = ADC_EOC_SINGLE_CONV;
    s_AdcHandle.Init.DMAContinuousRequests = DISABLE;
    if (HAL_ADC_Init(&s_AdcHandle) != HAL_OK)
    {
        Assert_Failed(__FILE__, __LINE__);
    }

    /* 默认配置规则组第 1 通道为电池电压通道 */
    sConfig.Channel = BATTERY_ADC_VOLTAGE_CH;
    sConfig.Rank = 1;
    sConfig.SamplingTime = ADC_SAMPLETIME_480CYCLES;
    if (HAL_ADC_ConfigChannel(&s_AdcHandle, &sConfig) != HAL_OK)
    {
        Assert_Failed(__FILE__, __LINE__);
    }

    /* 校准必须在 ADON=0 时做。本版 HAL 的 HAL_ADC_Init() 内部其实不碰
       CR2.ADON（static ADC_Init 只写 CCR/CR1/CR2 的其他位），所以"此刻 ADC 是
       关着的"靠的是复位默认值，不是 HAL 保证的。这里显式关一次，
       免得以后有人在 Battery_Init() 之前 Start 过 ADC 就把校准静默跳掉了。 */
    __HAL_ADC_DISABLE(&s_AdcHandle);
    Battery_AdcCalibrate();

    /* 校准完顺便量一次 VDDA，后面算电池电压就用这个实际值，不再假设 3.3V */
    (void)Battery_UpdateVdda();
}

/**
  * @brief  读取指定 ADC1 通道的原始采样值
  * @param  channel ADC 通道号，如 BATTERY_ADC_VOLTAGE_CH
  * @retval 12 位 ADC 原始值（0~4095），失败返回 0
  * @note   每次读取前重新配置规则通道，采用 HAL 轮询方式转换。
  */
uint16_t Battery_GetAdc(uint32_t channel)
{
    ADC_ChannelConfTypeDef sConfig = { 0 };
    uint16_t adcValue = 0;

    /* 配置规则组通道 */
    sConfig.Channel = channel;
    sConfig.Rank = 1;
    sConfig.SamplingTime = ADC_SAMPLETIME_480CYCLES;
    if (HAL_ADC_ConfigChannel(&s_AdcHandle, &sConfig) != HAL_OK)
    {
        return 0;
    }

    /* 内部基准通道要等 TSVREFE 置位后的建立时间，普通引脚不需要 */
    if ((channel == ADC_CHANNEL_VREFINT) || (channel == ADC_CHANNEL_TEMPSENSOR))
    {
        Battery_VrefintDelay();
    }

    /* 启动转换并等待完成 */
    if (HAL_ADC_Start(&s_AdcHandle) != HAL_OK)
    {
        return 0;
    }

    if (HAL_ADC_PollForConversion(&s_AdcHandle, HAL_MAX_DELAY) == HAL_OK)
    {
        adcValue = (uint16_t)HAL_ADC_GetValue(&s_AdcHandle);
    }

    /* 停止转换，便于下次切换通道 */
    HAL_ADC_Stop(&s_AdcHandle);

    return adcValue;
}

/**
  * @brief  读 VREFINT 反算实际 VDDA
  * @param  无
  * @retval 实际 VDDA，单位 mV
  * @note   用出厂校准值反算，公式与 LL 库 __LL_ADC_CALC_VREFANALOG_VOLTAGE 一致。
  *         三个兜底：raw 贴 0/满量程、校准值读坏、算出来超出 2.8~3.6V，
  *         任一命中都退回 3300mV，宁可差 1% 也不能把电压算成天文数字。
  */
uint16_t Battery_UpdateVdda(void)
{
    uint32_t sum = 0UL;
    uint8_t  i;
    uint16_t raw;
    uint32_t cal;
    uint32_t vdda;

    for (i = 0U; i < BATTERY_ADC_AVG_TIMES; i++)
    {
        sum += Battery_GetAdc(BATTERY_VREFINT_CH);
    }
    raw = (uint16_t)(sum / BATTERY_ADC_AVG_TIMES);

    /* raw 贴边说明通道没接上或 TSVREFE 没起来 */
    if ((raw < 200U) || (raw > 4000U))
    {
        s_VddaMv = (uint16_t)(BATTERY_ADC_VREF * 1000.0f);
        return s_VddaMv;
    }

// 出厂校准值只有低 12 位有效，高 4 位保留位须屏蔽
    cal = (uint32_t)(*BATTERY_VREFINT_CAL_ADDR) & 0x0FFFU;
    if ((cal < 200U) || (cal > 4000U))
    {
        /* 系统存储区读不到（读保护/地址不对）时，1.21V@3.3V 的典型值兜底 */
        cal = 1501U;
    }

    vdda = (cal * BATTERY_VREFINT_CAL_VREF) / (uint32_t)raw;
    if ((vdda < BATTERY_VDDA_MIN_MV) || (vdda > BATTERY_VDDA_MAX_MV))
    {
        vdda = (uint32_t)(BATTERY_ADC_VREF * 1000.0f);
    }

    s_VddaMv = (uint16_t)vdda;
    return s_VddaMv;
}

/**
  * @brief  获取缓存的 VDDA 电压
  * @return VDDA 电压，单位 mV
  */
uint16_t Battery_GetVddaMv(void)
{
    return s_VddaMv;
}

/**
  * @brief  获取电池电压（单位：V）
  * @param  无
  * @retval 电池实际电压值（V）
  * @note   电池经 11:1 电阻分压后接入 PB0(IN8)，按 3.3V 满量程换算。
  */
float Battery_GetVoltage(void)
{
    uint32_t sum = 0UL;
    uint8_t  i;
    float    adcAvg;

    for (i = 0U; i < BATTERY_ADC_AVG_TIMES; i++)
    {
        sum += Battery_GetAdc(BATTERY_ADC_VOLTAGE_CH);
    }
    adcAvg = (float)sum / (float)BATTERY_ADC_AVG_TIMES;

    /* 用 VREFINT 反算出的实际 VDDA，而不是写死的 3.3V */
    return adcAvg / (float)BATTERY_ADC_FULL_SCALE * ((float)s_VddaMv / 1000.0f)
           * BATTERY_VOLTAGE_RATIO * s_Revise;
}

/**
  * @brief  设置电压换算修正系数
  * @param  revise 新系数，正常在 0.8~1.2 之间
  * @retval 无
  * @note   区间外的值直接丢弃而不是夹紧：夹紧会让一次错误写入变成"看起来生效了
  *         但永远差一点"，丢弃至少保持原值、现象可复现。
  */
void Battery_SetRevise(float revise)
{
    if ((revise < BATTERY_REVISE_MIN) || (revise > BATTERY_REVISE_MAX))
    {
        return;
    }

    s_Revise = revise;
}

/**
  * @brief  获取当前电压修正系数
  * @return 当前修正系数
  */
float Battery_GetRevise(void)
{
    return s_Revise;
}

/**
  * @brief  获取车型选择电位器的 ADC 原始值（PB1 / IN9）
  * @param  无
  * @retval 12 位 ADC 原始值（0~4095）
  */
uint16_t Battery_GetPotentiometer(void)
{
    return Battery_GetAdc(BATTERY_ADC_POTENTIOMETER_CH);
}
