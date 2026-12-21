#ifndef _BSP_DWT_H
#define _BSP_DWT_H

#include "stm32f4xx_hal.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DWT_CPU_FREQ_MHZ    168U                    /* STM32F407VET6 主频：168MHz */
#define DWT_TICK_PER_US     (DWT_CPU_FREQ_MHZ)      /* 每微秒时钟周期数（168个） */
#define DWT_MAX_DELAY_US    25000000U               /* 最大微秒延时（避免溢出） */
#define DWT_MAX_DELAY_NS    0xFFFFFFFEU             /* 最大纳秒延时（避免溢出） */
#define DWT_MAX_DELAY_MS    25000U                  /* 最大毫秒延时（基于32位计数器溢出时间） */

/**
  * @brief  使能 DWT 与 CYCCNT 计数器
  * @return 0=成功，非 0=失败
  */
uint8_t DWT_Init(void);
/**
  * @brief  读取当前 CYCCNT 计数值
  * @return CYCCNT 计数
  */
uint32_t DWT_GetTick(void);
/**
  * @brief  基于 CYCCNT 的微秒级忙等延时
  * @param  us 延时微秒数
  * @return 无返回值
  */
void DWT_DelayUs(uint32_t us);
/**
  * @brief  基于 CYCCNT 的纳秒级忙等延时
  * @param  ns 延时纳秒数
  * @return 无返回值
  */
void DWT_DelayNs(uint32_t ns);
/**
  * @brief  基于 CYCCNT 的毫秒级忙等延时
  * @param  ms 延时毫秒数
  * @return 无返回值
  */
void DWT_DelayMs(uint32_t ms);
/**
  * @brief  精确延时 1 ms
  * @return 无返回值
  */
void DWT_Delay1ms(void);
/**
  * @brief  计算两个 CYCCNT 值之间的微秒差
  * @param  startTick 起始 CYCCNT
  * @param  endTick 结束 CYCCNT
  * @return 时间差，单位 us
  */
uint32_t DWT_GetTimeDiffUs(uint32_t startTick, uint32_t endTick);
/**
  * @brief  计算从 startTick 至今的微秒差
  * @param  startTick 起始 CYCCNT
  * @return 时间差，单位 us
  */
uint32_t DWT_GetDiffUs(uint32_t startTick);

#ifdef __cplusplus
}
#endif

#endif /* _BSP_DWT_H */
