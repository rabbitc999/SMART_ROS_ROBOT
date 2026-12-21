#ifndef __BSP_ENCODER_H
#define __BSP_ENCODER_H

#include "bsp_system.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
  * @brief  编码器选择枚举，对应 A/B/C/D 四路
  */
typedef enum __EncoderSelect_T
{
    ENCODER_A,
    ENCODER_B,
    ENCODER_C,
    ENCODER_D,
    ENCODER_COUNT
} EncoderSelect_T;

/**
  * @brief  初始化各编码器定时器（正交解码）
  * @return 无返回值
  */
void Encoder_Init(void);
/**
  * @brief  清零所有编码器计数器
  * @return 无返回值
  */
void Encoder_Clear(void);
/**
  * @brief  读取并清零指定编码器的增量计数
  * @param  index 编码器编号
  * @return 自上次读取以来的计数增量
  */
int16_t Encoder_GetCounter(EncoderSelect_T index);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_ENCODER_H */
