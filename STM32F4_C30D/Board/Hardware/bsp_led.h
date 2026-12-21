#ifndef __BSP_LED_H
#define __BSP_LED_H

#include "bsp_system.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * LED 引脚编译期选择：
 *   1 - PE8，新板 V1_1（默认）。注意：PS2 手柄的 CLK 信号同样占用 PE8，
 *       若系统同时使用 PS2 手柄，必须把本宏改为 0，否则两者冲突。
 *   0 - PA12，旧板 V1_0。
 */
#ifndef BSP_LED_USE_PE8
#define BSP_LED_USE_PE8 1
#endif

#if BSP_LED_USE_PE8
#define BSP_LED_GPIO_PORT GPIOE
#define BSP_LED_GPIO_PIN  GPIO_PIN_8
#else
#define BSP_LED_GPIO_PORT GPIOA
#define BSP_LED_GPIO_PIN  GPIO_PIN_12
#endif

/* LED 低电平点亮、高电平熄灭 */
#define BSP_LED_ON_LEVEL  0
#define BSP_LED_OFF_LEVEL 1

/**
  * @brief  初始化 LED 对应的 GPIO 引脚，初始化后默认熄灭
  * @param  无
  * @return 无返回值
  */
void LED_Init(void);
/**
  * @brief  点亮 LED（低电平有效）
  * @param  无
  * @return 无返回值
  */
void LED_ON(void);
/**
  * @brief  熄灭 LED（高电平熄灭）
  * @return 无返回值
  */
void LED_OFF(void);
/**
  * @brief  翻转 LED 亮灭状态
  * @return 无返回值
  */
void LED_Turn(void);

/* H743 工程风格兼容别名：本板只有一颗 LED */
#define LED1_ON   LED_ON
#define LED1_OFF  LED_OFF
#define LED1_Turn LED_Turn

#ifdef __cplusplus
}
#endif

#endif /* __BSP_LED_H */
