#ifndef __BSP_PERIPH_H
#define __BSP_PERIPH_H

#include "stm32f4xx_hal.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
  * @brief  GPIO 工作模式枚举（输入/输出/复用/中断等）
  */
typedef enum __GPIO_MODE_T
{
    IN_U = 0,         /* 上拉输入 */
    IN_D = 1,         /* 下拉输入 */
    IN_F = 2,         /* 浮空输入 */
    OUT_PP = 3,       /* 推挽输出 */
    OUT_OD_U = 4,     /* 开漏输出，上拉 */
    OUT_OD_D = 5,     /* 开漏输出，下拉 */
    OUT_OD_F = 6,     /* 开漏输出，浮空 */
    OUT_AF_PP = 7,    /* 复用推挽输出 */
    OUT_AF_OD_U = 8,  /* 复用开漏输出，上拉 */
    OUT_AF_OD_D = 9,  /* 复用开漏输出，下拉 */
    OUT_AF_OD_F = 10, /* 复用开漏输出，浮空 */
    ANALOG = 11,      /* 模拟输入 */
    IT_F = 12,        /* 下降沿中断 */
    IT_R = 13,        /* 上升沿中断 */
    IT_F_R = 14,      /* 下降沿/上升沿中断 */
} GPIO_MODE_T;

/**
  * @brief  使能指定 GPIO 端口时钟
  * @param  port GPIO 端口
  * @return 无返回值
  */
void BSP_GPIO_ClkEnable(GPIO_TypeDef *port);
/**
  * @brief  使能指定定时器时钟
  * @param  timInstance 定时器
  * @return 无返回值
  */
void BSP_TIM_ClkEnable(TIM_TypeDef *timInstance);
/**
  * @brief  使能指定 I2C 时钟
  * @param  i2cInstance I2C 外设
  * @return 无返回值
  */
void BSP_I2C_ClkEnable(I2C_TypeDef *i2cInstance);
/**
  * @brief  使能指定 SPI 时钟
  * @param  spiInstance SPI 外设
  * @return 无返回值
  */
void BSP_SPI_ClkEnable(SPI_TypeDef *spiInstance);
/**
  * @brief  使能指定 USART 时钟
  * @param  usartInstance USART 外设
  * @return 无返回值
  */
void BSP_USART_ClkEnable(USART_TypeDef *usartInstance);
/**
  * @brief  使能指定 DMA 控制器时钟
  * @param  dmaInstance DMA 控制器
  * @return 无返回值
  */
void BSP_DMA_ClkEnable(DMA_TypeDef *dmaInstance);

/**
  * @brief  按模式初始化一个 GPIO 引脚
  * @param  port GPIO 端口
  * @param  pin 引脚号
  * @param  mode GPIO 模式
  * @return 无返回值
  */
void BSP_GPIO_Init(GPIO_TypeDef *port, uint16_t pin, GPIO_MODE_T mode);
/**
  * @brief  高速模式初始化 GPIO（用于 WS2812 等高频翻转）
  * @param  port GPIO 端口
  * @param  pin 引脚号
  * @param  mode GPIO 模式
  * @return 无返回值
  */
void BSP_GPIO_FastModeInit(GPIO_TypeDef *port, uint16_t pin, GPIO_MODE_T mode);
/**
  * @brief  带复用功能号的 GPIO 初始化
  * @param  port GPIO 端口
  * @param  pin 引脚号
  * @param  mode GPIO 模式
  * @param  alternate 复用功能号
  * @return 无返回值
  */
void BSP_GPIO_InitEx(GPIO_TypeDef *port, uint16_t pin, GPIO_MODE_T mode, uint32_t alternate);
/**
  * @brief  初始化定时器时基并配置中断优先级
  * @param  timInstance 定时器
  * @param  timeUs 定时周期（us）
  * @param  preemption 抢占优先级
  * @param  sub 子优先级
  * @return 无返回值
  */
void BSP_TIM_Base_Init(TIM_TypeDef *timInstance, uint32_t timeUs, uint8_t preemption, uint8_t sub);

/**
  * @brief  配置并使能一个中断向量
  * @param  irq 中断号
  * @param  preemption 抢占优先级
  * @param  sub 子优先级
  * @return 无返回值
  */
void BSP_NVIC_Init(IRQn_Type irq, uint8_t preemption, uint8_t sub);

/**
 * @brief  GPIO引脚写入函数
 * @param  PORT GPIO端口（如GPIOA）
 * @param  PIN  GPIO引脚（如GPIO_PIN_0）
 * @param  STATE GPIO引脚状态（1-高电平，0-低电平）
 * @note   不检测参数有效性，调用前请确保参数正确
 */
#define BSP_GPIO_WritePin(PORT, PIN, STATE) (PORT->BSRR = ((STATE) ? (PIN) : ((PIN) << 16)))

/**
 * @brief  GPIO引脚读取函数
 * @param  PORT GPIO端口（如GPIOA）
 * @param  PIN  GPIO引脚（如GPIO_PIN_0）
 * @retval GPIO引脚状态（1-高电平，0-低电平）
 */
#define BSP_GPIO_ReadPin(PORT, PIN) ((PORT->IDR & (PIN)) ? 1 : 0)

/**
 * @brief  GPIO引脚读取函数（多位掩码）
 * @param  PORT GPIO端口（如GPIOA）
 * @param  MASK GPIO引脚掩码（如GPIO_PIN_0 | GPIO_PIN_1）
 * @retval GPIO引脚16位状态
 */
#define BSP_GPIO_ReadPinEx(PORT, MASK) (PORT->IDR & (MASK))

/**
 * @brief  GPIO引脚翻转函数
 * @param  PORT GPIO端口（如GPIOA）
 * @param  PIN  GPIO引脚（如GPIO_PIN_0）
 */
#define BSP_GPIO_TogglePin(PORT, PIN)   \
    do { \
        __set_PRIMASK(1); \
        uint16_t odr = PORT->ODR; \
        PORT->BSRR = ((odr & (PIN)) << 16) | (~odr & (PIN)); \
        __set_PRIMASK(0); \
    } while (0)

/**
 * @brief  GPIO引脚批量写入函数
 * @param  PORT GPIO端口（如GPIOA）
 * @param  MASK GPIO引脚掩码
 * @param  STATE GPIO 16位引脚状态
 */
#define BSP_GPIO_WritePinEx(PORT, MASK, STATE)   \
    do { \
        __set_PRIMASK(1); \
        uint16_t odr = PORT->ODR; \
        PORT->BSRR = (((~odr & (MASK)) & (STATE)) << 16) | (((odr & (MASK)) & ~(STATE))); \
        __set_PRIMASK(0); \
    } while (0)

/**
 * @brief  设置已初始化PWM通道的占空比（直接操作寄存器）
 * @param  TIMx TIM1 - TIM14
 * @param  CHANNEL 定时器通道，范围 1 - 4
 * @param  DUTY 占空比，单位万分之一，如 5000 表示 50.00%
 */
#define BSP_TIM_PWM_SetDutyCycle(TIMx, CHANNEL, DUTY) \
    do { \
        uint32_t dutyValue = (DUTY) > 10000 ? 10000 : (DUTY); \
        TIMx->CCR##CHANNEL = (dutyValue * TIMx->ARR) / 10000; \
        TIMx->EGR = TIM_EGR_UG; \
    } while (0)

#ifdef __cplusplus
}
#endif

#endif /* __BSP_PERIPH_H */
