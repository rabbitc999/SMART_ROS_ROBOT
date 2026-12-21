/**
  * @file bsp_periph.h
  * @brief 宿主机替代头（oled_capture 专用）
  *
  * 固件里的同名头会拉进整套 STM32 HAL，而 bsp_oled.c 只用到
  * BSP_GPIO_Init / BSP_GPIO_WritePin 和几个端口、引脚宏。
  * 在 -I 顺序里让本目录排在 Board/System 之前，就能用这份最小实现
  * 覆盖掉固件头，宿主机不必链接 HAL。
  */
#ifndef __BSP_PERIPH_H
#define __BSP_PERIPH_H

#include <stdint.h>

/* 端口指针：给非空地址即可，GPIO 桩不解引用 */
extern uint8_t g_HostFakeGpioPort[16];
#define GPIOA ((void *)&g_HostFakeGpioPort[0])
#define GPIOB ((void *)&g_HostFakeGpioPort[1])
#define GPIOC ((void *)&g_HostFakeGpioPort[2])
#define GPIOD ((void *)&g_HostFakeGpioPort[3])
#define GPIOE ((void *)&g_HostFakeGpioPort[4])

/* 引脚号：与 HAL 取值一致 */
#define GPIO_PIN_0   ((uint16_t)0x0001)
#define GPIO_PIN_1   ((uint16_t)0x0002)
#define GPIO_PIN_2   ((uint16_t)0x0004)
#define GPIO_PIN_3   ((uint16_t)0x0008)
#define GPIO_PIN_4   ((uint16_t)0x0010)
#define GPIO_PIN_5   ((uint16_t)0x0020)
#define GPIO_PIN_6   ((uint16_t)0x0040)
#define GPIO_PIN_7   ((uint16_t)0x0080)
#define GPIO_PIN_8   ((uint16_t)0x0100)
#define GPIO_PIN_9   ((uint16_t)0x0200)
#define GPIO_PIN_10  ((uint16_t)0x0400)
#define GPIO_PIN_11  ((uint16_t)0x0800)
#define GPIO_PIN_12  ((uint16_t)0x1000)
#define GPIO_PIN_13  ((uint16_t)0x2000)
#define GPIO_PIN_14  ((uint16_t)0x4000)
#define GPIO_PIN_15  ((uint16_t)0x8000)

/**
 * @brief GPIO 模式枚举（宿主机桩，与 HAL 取值一致）
 */
/* GPIO 模式：bsp_oled.c 只用到 OUT_PP */
typedef enum
{
    IN_U = 0, IN_D, IN_F, OUT_PP, OUT_OD, OUT_AF_PP, OUT_AF_OD, ANALOG
} GPIO_MODE_T;

/**
 * @brief  GPIO 初始化桩
 * @param  port: 端口指针
 * @param  pin: 引脚号
 * @param  mode: 模式
 * @retval 无
 */
void BSP_GPIO_Init(void *port, uint16_t pin, GPIO_MODE_T mode);
/**
 * @brief  GPIO 复用初始化桩
 * @param  port: 端口指针
 * @param  pin: 引脚号
 * @param  mode: 模式
 * @param  af: 复用功能号
 * @retval 无
 */
void BSP_GPIO_InitEx(void *port, uint16_t pin, GPIO_MODE_T mode, uint8_t af);
/**
 * @brief  GPIO 写桩
 * @param  port: 端口指针
 * @param  pin: 引脚号
 * @param  level: 电平
 * @retval 无
 */
void BSP_GPIO_WritePin(void *port, uint16_t pin, uint8_t level);
/**
 * @brief  GPIO 读桩
 * @param  port: 端口指针
 * @param  pin: 引脚号
 * @retval 恒 1
 */
uint8_t BSP_GPIO_ReadPin(void *port, uint16_t pin);
/**
 * @brief  GPIO 翻转桩
 * @param  port: 端口指针
 * @param  pin: 引脚号
 * @retval 无
 */
void BSP_GPIO_TogglePin(void *port, uint16_t pin);
/**
 * @brief  GPIO 时钟使能桩
 * @param  port: 端口指针
 * @retval 无
 */
void BSP_GPIO_ClkEnable(void *port);
/**
 * @brief  定时器时钟使能桩
 * @param  tim: 定时器指针
 * @retval 无
 */
void BSP_TIM_ClkEnable(void *tim);

/* bsp_oled.c 用到的内存工具 */
/**
 * @brief  内存填充桩
 * @param  dst: 目标地址
 * @param  value: 填充字节值
 * @param  len: 字节数
 * @retval dst 指针
 */
void *Memory_Set(void *dst, int value, uint32_t len);

/* 断言：宿主机上直接 trap */
/**
 * @brief  断言失败处理：打印位置并触发陷阱
 * @param  file: 源文件名
 * @param  line: 行号
 * @retval 无
 */
void Assert_Failed(const char *file, uint32_t line);
#define ASSERT_PARAM(cond) do { if (!(cond)) Assert_Failed(__FILE__, __LINE__); } while (0)

#endif /* __BSP_PERIPH_H */
