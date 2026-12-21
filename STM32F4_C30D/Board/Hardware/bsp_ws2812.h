#ifndef __BSP_WS2812_H
#define __BSP_WS2812_H

#include "bsp_system.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * 数据线：PB14（TIM12_CH1，AF9），硬件 PWM 产生 800kHz 位时序。
 * 早期版本走 PC7 + 软件延时，实测位周期偏到 2.8~3.2us（应 1.25us），已换掉。
 * 若硬件还没改线，把 bsp_ws2812.c 里的 WS2812_USE_TIM12 置 0 可回退到 PC7。
 */
#define WS2812_PIXEL_NUM 2U

/**
  * @brief  初始化 WS2812 数据引脚
  * @return 无返回值
  */
void WS2812_Init(void);
/**
  * @brief  设置单个 LED 的颜色（缓存到显存）
  * @param  index LED 序号
  * @param  r 红色分量
  * @param  g 绿色分量
  * @param  b 蓝色分量
  * @return 无返回值
  */
void WS2812_SetPixel(uint8_t index, uint8_t r, uint8_t g, uint8_t b);
/**
  * @brief  用 DWT 忙等把所有 LED 颜色发送出去（关中断）
  * @return 无返回值
  */
void WS2812_WriteAll(void);
/**
  * @brief  清空 LED 显存（全部熄灭）
  * @return 无返回值
  */
void WS2812_Clear(void);
/**
  * @brief  把所有 LED 设为同一颜色
  * @param  r 红色分量
  * @param  g 绿色分量
  * @param  b 蓝色分量
  * @return 无返回值
  */
void WS2812_SetAll(uint8_t r, uint8_t g, uint8_t b);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_WS2812_H */
