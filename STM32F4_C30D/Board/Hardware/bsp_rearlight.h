#ifndef __BSP_REARLIGHT_H
#define __BSP_REARLIGHT_H

#include "bsp_system.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * 尾灯：PC7 上两颗级联 WS2812，左边是第一颗、右边是第二颗（编号与 H743 版一致）。
 *
 * 自动模式的判定门限、闪灯节奏、配色全部照搬 H743 工程 car.c 里的
 * Car_LightStateMachine()：20ms 一拍，20 拍（400ms）翻一次，
 * 转向侧黄灯、倒车两灯红、两者同时出现时转向侧黄另一侧红。
 * 额外加一条：急停锁存时两颗常红不闪，兼作危险警示灯。
 */

/* 灯位编号：级联链顺序 */
#define REAR_LIGHT_LEFT_ID      0U
#define REAR_LIGHT_RIGHT_ID     1U

/* 亮度上限（百分比） */
#define REAR_LIGHT_BRIGHT_MAX   100U

/* 自动模式门限：|w| > 0.45 rad/s（约 25 度/秒）算转向；v <= -0.09 m/s 算倒车 */
#define REAR_LIGHT_TURN_RPS     0.45f
#define REAR_LIGHT_BACK_MPS     (-0.09f)

/* 闪灯节奏：20ms 一拍，20 拍 = 400ms，与 H743 版 updateTime 一致 */
#define REAR_LIGHT_BLINK_TICKS  20U

typedef enum __RearLightMode_T
{
    REAR_LIGHT_MODE_OFF = 0,   /* 常灭 */
    REAR_LIGHT_MODE_AUTO,      /* 自动：转向闪烁 + 倒车刹车灯 */
    REAR_LIGHT_MODE_CUSTOM     /* 自定义：串口指定颜色常亮 */
} RearLightMode_T;

void            RearLight_Init(void);
void            RearLight_Tick(void);              /* 20ms 任务调用 */
void            RearLight_SetMode(RearLightMode_T mode);
RearLightMode_T RearLight_GetMode(void);
void            RearLight_SetBrightness(uint8_t percent);
uint8_t         RearLight_GetBrightness(void);
void            RearLight_SetColor(uint8_t r, uint8_t g, uint8_t b);
void            RearLight_GetColor(uint8_t *r, uint8_t *g, uint8_t *b);
const char     *RearLight_ModeName(RearLightMode_T mode);
uint8_t         RearLight_ParseMode(const char *text, RearLightMode_T *mode);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_REARLIGHT_H */
