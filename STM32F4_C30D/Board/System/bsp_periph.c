#include "bsp_periph.h"

void Assert_Failed(char *file, uint32_t line);

/**
  * @brief  使能指定 GPIO 端口的时钟
  * @param  port GPIO 端口（如 GPIOA）
  * @note   自动匹配端口对应的时钟使能函数，重复调用无副作用
  */
void BSP_GPIO_ClkEnable(GPIO_TypeDef *port)
{
    if (port == NULL)
    {
        return;
    }

    if (port == GPIOA)
    {
        __HAL_RCC_GPIOA_CLK_ENABLE();
    }
    else if (port == GPIOB)
    {
        __HAL_RCC_GPIOB_CLK_ENABLE();
    }
    else if (port == GPIOC)
    {
        __HAL_RCC_GPIOC_CLK_ENABLE();
    }
    else if (port == GPIOD)
    {
        __HAL_RCC_GPIOD_CLK_ENABLE();
    }
    else if (port == GPIOE)
    {
        __HAL_RCC_GPIOE_CLK_ENABLE();
    }
    else if (port == GPIOF)
    {
        __HAL_RCC_GPIOF_CLK_ENABLE();
    }
    else if (port == GPIOG)
    {
        __HAL_RCC_GPIOG_CLK_ENABLE();
    }
    else if (port == GPIOH)
    {
        __HAL_RCC_GPIOH_CLK_ENABLE();
    }
    else if (port == GPIOI)
    {
        __HAL_RCC_GPIOI_CLK_ENABLE();
    }
}

/**
  * @brief  使能指定定时器的外设时钟
  * @param  timInstance 定时器实例指针（如 TIM1、TIM9 等）
  * @note   STM32F407 支持 TIM1~TIM14，无 TIM15~TIM17
  */
void BSP_TIM_ClkEnable(TIM_TypeDef *timInstance)
{
    if (timInstance == NULL)
    {
        return;
    }

    if (timInstance == TIM1)
    {
        __HAL_RCC_TIM1_CLK_ENABLE();
    }
    else if (timInstance == TIM2)
    {
        __HAL_RCC_TIM2_CLK_ENABLE();
    }
    else if (timInstance == TIM3)
    {
        __HAL_RCC_TIM3_CLK_ENABLE();
    }
    else if (timInstance == TIM4)
    {
        __HAL_RCC_TIM4_CLK_ENABLE();
    }
    else if (timInstance == TIM5)
    {
        __HAL_RCC_TIM5_CLK_ENABLE();
    }
    else if (timInstance == TIM6)
    {
        __HAL_RCC_TIM6_CLK_ENABLE();
    }
    else if (timInstance == TIM7)
    {
        __HAL_RCC_TIM7_CLK_ENABLE();
    }
    else if (timInstance == TIM8)
    {
        __HAL_RCC_TIM8_CLK_ENABLE();
    }
    else if (timInstance == TIM9)
    {
        __HAL_RCC_TIM9_CLK_ENABLE();
    }
    else if (timInstance == TIM10)
    {
        __HAL_RCC_TIM10_CLK_ENABLE();
    }
    else if (timInstance == TIM11)
    {
        __HAL_RCC_TIM11_CLK_ENABLE();
    }
    else if (timInstance == TIM12)
    {
        __HAL_RCC_TIM12_CLK_ENABLE();
    }
    else if (timInstance == TIM13)
    {
        __HAL_RCC_TIM13_CLK_ENABLE();
    }
    else if (timInstance == TIM14)
    {
        __HAL_RCC_TIM14_CLK_ENABLE();
    }
}

/**
  * @brief  使能指定 I2C 外设的时钟
  * @param  i2cInstance I2C 实例指针（如 I2C1）
  */
void BSP_I2C_ClkEnable(I2C_TypeDef *i2cInstance)
{
    if (i2cInstance == NULL)
    {
        return;
    }

    if (i2cInstance == I2C1)
    {
        __HAL_RCC_I2C1_CLK_ENABLE();
    }
    else if (i2cInstance == I2C2)
    {
        __HAL_RCC_I2C2_CLK_ENABLE();
    }
    else if (i2cInstance == I2C3)
    {
        __HAL_RCC_I2C3_CLK_ENABLE();
    }
}

/**
  * @brief  使能指定 SPI 外设的时钟
  * @param  spiInstance SPI 实例指针（如 SPI1）
  */
void BSP_SPI_ClkEnable(SPI_TypeDef *spiInstance)
{
    if (spiInstance == NULL)
    {
        return;
    }

    if (spiInstance == SPI1)
    {
        __HAL_RCC_SPI1_CLK_ENABLE();
    }
    else if (spiInstance == SPI2)
    {
        __HAL_RCC_SPI2_CLK_ENABLE();
    }
    else if (spiInstance == SPI3)
    {
        __HAL_RCC_SPI3_CLK_ENABLE();
    }
}

/**
  * @brief  使能指定串口外设的时钟
  * @param  usartInstance 串口实例指针（如 USART1、UART5）
  * @note   兼容 USART/UART 前缀实例，重复调用无副作用
  */
void BSP_USART_ClkEnable(USART_TypeDef *usartInstance)
{
    if (usartInstance == NULL)
    {
        return;
    }

    if (usartInstance == USART1)
    {
        __HAL_RCC_USART1_CLK_ENABLE();
    }
    else if (usartInstance == USART2)
    {
        __HAL_RCC_USART2_CLK_ENABLE();
    }
    else if (usartInstance == USART3)
    {
        __HAL_RCC_USART3_CLK_ENABLE();
    }
    else if (usartInstance == UART4)
    {
        __HAL_RCC_UART4_CLK_ENABLE();
    }
    else if (usartInstance == UART5)
    {
        __HAL_RCC_UART5_CLK_ENABLE();
    }
    else if (usartInstance == USART6)
    {
        __HAL_RCC_USART6_CLK_ENABLE();
    }
}

/**
  * @brief  使能指定 DMA 控制器的时钟
  * @param  dmaInstance DMA 实例指针（DMA1、DMA2）
  */
void BSP_DMA_ClkEnable(DMA_TypeDef *dmaInstance)
{
    if (dmaInstance == NULL)
    {
        return;
    }

    if (dmaInstance == DMA1)
    {
        __HAL_RCC_DMA1_CLK_ENABLE();
    }
    else if (dmaInstance == DMA2)
    {
        __HAL_RCC_DMA2_CLK_ENABLE();
    }
}

/**
  * @brief  根据模式枚举填充 GPIO 初始化结构体
  * @param  gpioInit GPIO 初始化结构体指针
  * @param  mode GPIO 模式枚举
  * @param  speed GPIO 速度
  * @note   内部辅助函数，不对外暴露
  */
static void BSP_GPIO_FillInit(GPIO_InitTypeDef *gpioInit, GPIO_MODE_T mode, uint32_t speed)
{
    if (gpioInit != NULL)
    {
        gpioInit->Speed = speed;
    }
    else
    {
        return;
    }

    switch (mode)
    {
    case IN_U:
        gpioInit->Mode = GPIO_MODE_INPUT;
        gpioInit->Pull = GPIO_PULLUP;
        break;
    case IN_D:
        gpioInit->Mode = GPIO_MODE_INPUT;
        gpioInit->Pull = GPIO_PULLDOWN;
        break;
    case IN_F:
        gpioInit->Mode = GPIO_MODE_INPUT;
        gpioInit->Pull = GPIO_NOPULL;
        break;
    case OUT_PP:
        gpioInit->Mode = GPIO_MODE_OUTPUT_PP;
        gpioInit->Pull = GPIO_NOPULL;
        break;
    case OUT_OD_U:
        gpioInit->Mode = GPIO_MODE_OUTPUT_OD;
        gpioInit->Pull = GPIO_PULLUP;
        break;
    case OUT_OD_D:
        gpioInit->Mode = GPIO_MODE_OUTPUT_OD;
        gpioInit->Pull = GPIO_PULLDOWN;
        break;
    case OUT_OD_F:
        gpioInit->Mode = GPIO_MODE_OUTPUT_OD;
        gpioInit->Pull = GPIO_NOPULL;
        break;
    case OUT_AF_PP:
        gpioInit->Mode = GPIO_MODE_AF_PP;
        gpioInit->Pull = GPIO_NOPULL;
        break;
    case OUT_AF_OD_U:
        gpioInit->Mode = GPIO_MODE_AF_OD;
        gpioInit->Pull = GPIO_PULLUP;
        break;
    case OUT_AF_OD_D:
        gpioInit->Mode = GPIO_MODE_AF_OD;
        gpioInit->Pull = GPIO_PULLDOWN;
        break;
    case OUT_AF_OD_F:
        gpioInit->Mode = GPIO_MODE_AF_OD;
        gpioInit->Pull = GPIO_NOPULL;
        break;
    case ANALOG:
        gpioInit->Mode = GPIO_MODE_ANALOG;
        gpioInit->Pull = GPIO_NOPULL;
        break;
    case IT_F:
        gpioInit->Mode = GPIO_MODE_IT_FALLING;
        gpioInit->Pull = GPIO_NOPULL;
        break;
    case IT_R:
        gpioInit->Mode = GPIO_MODE_IT_RISING;
        gpioInit->Pull = GPIO_NOPULL;
        break;
    case IT_F_R:
        gpioInit->Mode = GPIO_MODE_IT_RISING_FALLING;
        gpioInit->Pull = GPIO_NOPULL;
        break;
    default:
        gpioInit->Mode = GPIO_MODE_OUTPUT_PP;
        gpioInit->Pull = GPIO_NOPULL;
        break;
    }
}

/**
  * @brief  GPIO 引脚初始化函数
  * @param  port GPIO 端口（如 GPIOA）
  * @param  pin GPIO 引脚（如 GPIO_PIN_0）
  * @param  mode GPIO 模式枚举
  */
void BSP_GPIO_Init(GPIO_TypeDef *port, uint16_t pin, GPIO_MODE_T mode)
{
    GPIO_InitTypeDef gpioInit = { 0 };

    if (port == NULL)
    {
        return;
    }

    BSP_GPIO_ClkEnable(port);

    gpioInit.Pin = pin;
    BSP_GPIO_FillInit(&gpioInit, mode, GPIO_SPEED_FREQ_LOW);
    HAL_GPIO_Init(port, &gpioInit);
}

/**
  * @brief  GPIO 引脚初始化函数（高速模式）
  * @param  port GPIO 端口（如 GPIOA）
  * @param  pin GPIO 引脚（如 GPIO_PIN_0）
  * @param  mode GPIO 模式枚举
  */
void BSP_GPIO_FastModeInit(GPIO_TypeDef *port, uint16_t pin, GPIO_MODE_T mode)
{
    GPIO_InitTypeDef gpioInit = { 0 };

    if (port == NULL)
    {
        return;
    }

    BSP_GPIO_ClkEnable(port);

    gpioInit.Pin = pin;
    BSP_GPIO_FillInit(&gpioInit, mode, GPIO_SPEED_FREQ_HIGH);
    HAL_GPIO_Init(port, &gpioInit);
}

/**
  * @brief  GPIO 引脚初始化函数（带复用功能）
  * @param  port GPIO 端口（如 GPIOA）
  * @param  pin GPIO 引脚（如 GPIO_PIN_0）
  * @param  mode GPIO 模式枚举
  * @param  alternate GPIO 复用功能（如 GPIO_AF7_USART1）
  */
void BSP_GPIO_InitEx(GPIO_TypeDef *port, uint16_t pin, GPIO_MODE_T mode, uint32_t alternate)
{
    GPIO_InitTypeDef gpioInit = { 0 };

    if (port == NULL)
    {
        return;
    }

    BSP_GPIO_ClkEnable(port);

    gpioInit.Pin = pin;
    gpioInit.Alternate = alternate;
    BSP_GPIO_FillInit(&gpioInit, mode, GPIO_SPEED_FREQ_HIGH);
    HAL_GPIO_Init(port, &gpioInit);
}

/**
  * @brief  NVIC 中断初始化，并开启中断
  * @param  irq 中断号
  * @param  preemption 抢占优先级
  * @param  sub 子优先级
  */
void BSP_NVIC_Init(IRQn_Type irq, uint8_t preemption, uint8_t sub)
{
    HAL_NVIC_SetPriority(irq, preemption, sub);
    HAL_NVIC_EnableIRQ(irq);
}

/**
  * @brief  配置 TIM 基础定时中断并使能
  * @param  timInstance 定时器（TIM1~TIM14）
  * @param  timeUs 定时周期（us），0 表示关闭
  * @param  preemption 抢占优先级
  * @param  sub 子优先级
  * @note   中断服务程序需由应用实现，并在其中清除更新标志
  */
void BSP_TIM_Base_Init(TIM_TypeDef *timInstance, uint32_t timeUs, uint8_t preemption, uint8_t sub)
{
    TIM_HandleTypeDef timHandle = { 0 };
    uint32_t timClock;
    IRQn_Type irq;

    if (timInstance == NULL)
    {
        return;
    }

    BSP_TIM_ClkEnable(timInstance);

    /* APB1 定时器时钟 = SystemCoreClock / 2（84MHz），APB2 定时器时钟 = SystemCoreClock（168MHz） */
    if ((timInstance == TIM1) || (timInstance == TIM8) || (timInstance == TIM9)
        || (timInstance == TIM10) || (timInstance == TIM11))
    {
        timClock = SystemCoreClock / 1000000UL;
    }
    else
    {
        timClock = SystemCoreClock / 2 / 1000000UL;
    }

    timHandle.Instance = timInstance;
    timHandle.Init.Prescaler = timClock - 1;
    timHandle.Init.Period = timeUs - 1;
    timHandle.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
    timHandle.Init.CounterMode = TIM_COUNTERMODE_UP;
    timHandle.Init.RepetitionCounter = 0;
    timHandle.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_ENABLE;
    if (HAL_TIM_Base_Init(&timHandle) != HAL_OK)
    {
        Assert_Failed(__FILE__, __LINE__);
    }

    /* F407 定时器更新中断号映射（部分定时器与 TIM1/TIM8 共用中断向量） */
    if (timInstance == TIM1) irq = TIM1_UP_TIM10_IRQn;
    else if (timInstance == TIM2) irq = TIM2_IRQn;
    else if (timInstance == TIM3) irq = TIM3_IRQn;
    else if (timInstance == TIM4) irq = TIM4_IRQn;
    else if (timInstance == TIM5) irq = TIM5_IRQn;
    else if (timInstance == TIM6) irq = TIM6_DAC_IRQn;
    else if (timInstance == TIM7) irq = TIM7_IRQn;
    else if (timInstance == TIM8) irq = TIM8_UP_TIM13_IRQn;
    else if (timInstance == TIM9) irq = TIM1_BRK_TIM9_IRQn;
    else if (timInstance == TIM10) irq = TIM1_UP_TIM10_IRQn;
    else if (timInstance == TIM11) irq = TIM1_TRG_COM_TIM11_IRQn;
    else if (timInstance == TIM12) irq = TIM8_BRK_TIM12_IRQn;
    else if (timInstance == TIM13) irq = TIM8_UP_TIM13_IRQn;
    else if (timInstance == TIM14) irq = TIM8_TRG_COM_TIM14_IRQn;
    else
    {
        Assert_Failed(__FILE__, __LINE__);
        return;
    }

    __HAL_TIM_ENABLE_IT(&timHandle, TIM_IT_UPDATE);
    BSP_NVIC_Init(irq, preemption, sub);
    HAL_TIM_Base_Start(&timHandle);
}
