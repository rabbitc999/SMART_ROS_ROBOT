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

void DWT_Init(void);
void DWT_DelayUs(uint32_t us);
void DWT_DelayMs(uint32_t ms);

#endif /* __BSP_DWT_H */
