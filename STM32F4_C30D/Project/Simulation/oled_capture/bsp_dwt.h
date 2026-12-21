/**
  * @file bsp_dwt.h
  * @brief 宿主机替代头（oled_capture 专用）：DWT 延时桩
  *
  * 固件版本会要求 DWT->CYCCNT，宿主机上没有这个寄存器。
  * bsp_oled.c 只在初始化时序里用 DWT_DelayUs / DWT_DelayMs，
  * 渲染显存时完全不依赖真实延时，所以这里给空实现。
  */
#ifndef __BSP_DWT_H
#define __BSP_DWT_H

#include <stdint.h>

/**
 * @brief  DWT 初始化桩（宿主机空操作）
 * @param  无
 * @retval 无
 */
void DWT_Init(void);
/**
 * @brief  微秒延时桩（宿主机空操作）
 * @param  us: 微秒数
 * @retval 无
 */
void DWT_DelayUs(uint32_t us);
/**
 * @brief  毫秒延时桩（宿主机空操作）
 * @param  ms: 毫秒数
 * @retval 无
 */
void DWT_DelayMs(uint32_t ms);

#endif /* __BSP_DWT_H */
