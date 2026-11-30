#ifndef __BSP_SYSTEM_H
#define __BSP_SYSTEM_H

#include "stm32f4xx_hal.h"

#include <math.h>
#include <string.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdarg.h>

#define SYSTEM_CLOCK_MHZ  168 /* 系统时钟频率(MHz)，HSE 8MHz -> PLL 168MHz */
#define SYSTEM_DEBUG_MODE 0   /* 系统调试标志 */
#define STSTEM_USE_RTOS   0   /* 是否使用RTOS（沿用 H743 工程命名） */

#ifndef __STATIC_INLINE
#define __STATIC_INLINE static inline
#endif

/* 角度弧度转换 */
#ifndef M_PI
#define M_PI       3.14159265358979323846f
#endif
#define DEG2RAD(x) ((x) * M_PI / 180.0f)
#define RAD2DEG(x) ((x) * 180.0f / M_PI)

/* 调试错误宏 */
#ifdef assert
#undef assert
#endif
#define assert(x)                                                                                    \
    do                                                                                               \
    {                                                                                                \
        uint32_t code = (x);                                                                         \
        if (code == 0) { DEBUG_PRINTF("断言错误 " __FILE__ "(%d), 错误码=%d\r\n", __LINE__, code); } \
    } while (0)

/* 开关全局中断的宏 */
#define BSP_ENABLE_INT()  __set_PRIMASK(0) /* 使能全局中断 */
#define BSP_DISABLE_INT() __set_PRIMASK(1) /* 禁止全局中断 */

#ifdef __cplusplus
extern "C" {
#endif

typedef enum tagBoolean_T
{
    TRUE = 1,
    FALSE = 0
} Boolean_T;

/* 函数定义 */
void System_ClockConfig(void);
void Board_Init(void);
void Assert_Failed(char *file, uint32_t line);

void Memory_Copy(void *dst, const void *src, size_t size);
void Memory_Set(void *dst, uint8_t value, size_t size);
int32_t String_CompareWithoutCase(const char *str1, const char *str2, uint32_t maxLen);

#ifdef __cplusplus
}
#endif

/* 板级 BSP 头文件统一汇总，应用层只需包含 bsp_system.h */
#include "bsp_periph.h"
#include "bsp_timer.h"
#include "bsp_dwt.h"
#include "bsp_fifo.h"
#include "bsp_uart.h"
#include "bsp_can.h"
#include "bsp_led.h"
#include "bsp_beep.h"
#include "bsp_key.h"
#include "bsp_battery.h"
#include "bsp_encoder.h"
#include "bsp_motor.h"
#include "bsp_safety.h"
#include "bsp_param.h"
#include "bsp_chassis.h"
#include "bsp_servo.h"
#include "bsp_arm.h"
#include "bsp_ws2812.h"
#include "bsp_headlight.h"
#include "bsp_rearlight.h"
#include "bsp_ultrasonic.h"
#include "bsp_soft_i2c.h"
#include "bsp_imu.h"
#include "bsp_oled.h"
#include "bsp_watchdog.h"
#include "bsp_pstwo.h"
#include "bsp_gamepad.h"
#include "bsp_attitude.h"

#endif /* __BSP_SYSTEM_H */
