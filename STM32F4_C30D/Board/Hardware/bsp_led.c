#include "bsp_led.h"
#include "bsp_periph.h"

/**
  * @brief  初始化 LED 相关的 GPIO 引脚
  * @param  无
  * @retval 无
  * @note   LED 低电平点亮，初始化后默认熄灭。BSP_LED_USE_PE8=1 使用 PE8（新板 V1_1，
  *         注意与 PS2 手柄 CLK 冲突）；BSP_LED_USE_PE8=0 使用 PA12（旧板 V1_0）
  */
void LED_Init(void)
{
    BSP_GPIO_ClkEnable(BSP_LED_GPIO_PORT);
    BSP_GPIO_Init(BSP_LED_GPIO_PORT, BSP_LED_GPIO_PIN, OUT_PP);

    LED_OFF();
}

/**
  * @brief  点亮 LED
  * @param  无
  * @retval 无
  * @note   LED 低电平点亮，向引脚写 0
  */
void LED_ON(void)
{
    BSP_GPIO_WritePin(BSP_LED_GPIO_PORT, BSP_LED_GPIO_PIN, BSP_LED_ON_LEVEL);
}

/**
  * @brief  熄灭 LED
  * @param  无
  * @retval 无
  * @note   LED 高电平熄灭，向引脚写 1
  */
void LED_OFF(void)
{
    BSP_GPIO_WritePin(BSP_LED_GPIO_PORT, BSP_LED_GPIO_PIN, BSP_LED_OFF_LEVEL);
}

/**
  * @brief  翻转 LED 状态
  * @param  无
  * @retval 无
  * @note   通过 BSP_GPIO_TogglePin 翻转输出电平
  */
void LED_Turn(void)
{
    BSP_GPIO_TogglePin(BSP_LED_GPIO_PORT, BSP_LED_GPIO_PIN);
}
