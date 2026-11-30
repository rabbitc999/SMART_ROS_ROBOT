/**
  * @file bsp_system.h
  * @brief 宿主机替代头（oled_capture 专用）
  *
  * 固件版本会一次拉进全部 BSP 模块 + STM32 HAL，宿主机上既编不过也没必要。
  * bsp_oled.h 只用它来拿标准库和基础类型，所以这里只给这两样。
  *
  * -I 顺序里本目录必须排在 Board/System 之前，才能覆盖固件头。
  */
#ifndef __BSP_SYSTEM_H
#define __BSP_SYSTEM_H

#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <ctype.h>

#include "bsp_periph.h"
#include "bsp_dwt.h"

/* gui_page.c 用 SystemCoreClock 换算时间戳（168 MHz）。
 * 宿主机上没有 CMSIS 的 SystemCoreClock，这里给个同名常量。 */
#ifndef SystemCoreClock
#define SystemCoreClock  168000000U
#endif

#endif /* __BSP_SYSTEM_H */
