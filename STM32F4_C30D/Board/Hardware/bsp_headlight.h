#ifndef __BSP_HEADLIGHT_H
#define __BSP_HEADLIGHT_H

#include "bsp_system.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 前照灯编号：LEFT 对应 PC8，RIGHT 对应 PC9 */
/**
  * @brief  前照灯编号枚举
  */
typedef enum __HeadlightId_T
{
    HEADLIGHT_LEFT = 0,
    HEADLIGHT_RIGHT = 1
} HeadlightId_T;

/* 前照灯路数 */
#define HEADLIGHT_NUM 2U

/* 亮度百分比上限 */
#define HEADLIGHT_BRIGHTNESS_MAX 100U

/**
  * @brief  初始化前照灯 PWM 与默认亮度
  * @return 无返回值
  */
void Headlight_Init(void);
/**
  * @brief  点亮指定前照灯
  * @param  index 前照灯编号
  * @return 无返回值
  */
void Headlight_On(uint8_t index);
/**
  * @brief  熄灭指定前照灯
  * @param  index 前照灯编号
  * @return 无返回值
  */
void Headlight_Off(uint8_t index);
/**
  * @brief  翻转指定前照灯开关状态
  * @param  index 前照灯编号
  * @return 无返回值
  */
void Headlight_Toggle(uint8_t index);
/**
  * @brief  设置指定前照灯的开关状态
  * @param  index 前照灯编号
  * @param  state 1=亮，0=灭
  * @return 无返回值
  */
void Headlight_Set(uint8_t index, uint8_t state);
/**
  * @brief  点亮全部前照灯
  * @return 无返回值
  */
void Headlight_AllOn(void);
/**
  * @brief  熄灭全部前照灯
  * @return 无返回值
  */
void Headlight_AllOff(void);

/* PWM 调光接口（PC8=TIM8_CH3，PC9=TIM8_CH4，1kHz） */
/**
  * @brief  设置指定前照灯亮度百分比
  * @param  index 前照灯编号
  * @param  percent 亮度百分比，0~100
  * @return 无返回值
  */
void Headlight_SetBrightness(uint8_t index, uint8_t percent);
/**
  * @brief  统一设置全部前照灯亮度百分比
  * @param  percent 亮度百分比，0~100
  * @return 无返回值
  */
void Headlight_AllSetBrightness(uint8_t percent);
/**
  * @brief  获取指定前照灯亮度百分比
  * @param  index 前照灯编号
  * @return 亮度百分比，0~100
  */
uint8_t Headlight_GetBrightness(uint8_t index);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_HEADLIGHT_H */
