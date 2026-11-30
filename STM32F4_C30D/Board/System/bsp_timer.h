#ifndef __BSP_TIMER_H
#define __BSP_TIMER_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void Timer_Init(void);

/* 调度节拍源：TIM6 定时器 1ms 更新中断，
   中断服务函数 TIM6_DAC_IRQHandler() 需在应用层实现 */
void Timer_TickInit(void);

uint32_t Timer_GetDiffTick(uint32_t startTick, uint32_t endTick);
uint32_t Timer_GetDiffMs(uint32_t startTick);
uint64_t Timer_GetDiffUs(uint64_t startTick);
uint64_t Timer_GetUsTicks(void);
void Timer_ClearUsTicks(void);

uint64_t Timer_GetTicks(void);
uint64_t Timer_GetTimestampMs(void);
void Timer_SetTimestampMs(uint64_t timestamp);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_TIMER_H */
