#ifndef __BSP_HEADLIGHT_H
#define __BSP_HEADLIGHT_H

#include "bsp_system.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 前照灯编号：LEFT 对应 PC8，RIGHT 对应 PC9 */
typedef enum __HeadlightId_T
{
    HEADLIGHT_LEFT = 0,
    HEADLIGHT_RIGHT = 1
} HeadlightId_T;

/* 前照灯路数 */
#define HEADLIGHT_NUM 2U

/* 亮度百分比上限 */
#define HEADLIGHT_BRIGHTNESS_MAX 100U

void Headlight_Init(void);
void Headlight_On(uint8_t index);
void Headlight_Off(uint8_t index);
void Headlight_Toggle(uint8_t index);
void Headlight_Set(uint8_t index, uint8_t state);
void Headlight_AllOn(void);
void Headlight_AllOff(void);

/* PWM 调光接口（PC8=TIM8_CH3，PC9=TIM8_CH4，1kHz） */
void Headlight_SetBrightness(uint8_t index, uint8_t percent);
void Headlight_AllSetBrightness(uint8_t percent);
uint8_t Headlight_GetBrightness(uint8_t index);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_HEADLIGHT_H */
