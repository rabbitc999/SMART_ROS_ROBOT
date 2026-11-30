#ifndef __BSP_BEEP_H
#define __BSP_BEEP_H

#include "bsp_system.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 蜂鸣器引脚：PA8，高电平响、低电平不响 */
#define BEEP_GPIO_PORT GPIOA
#define BEEP_GPIO_PIN  GPIO_PIN_8

/* Beep_Tick 的调用周期(ms)，由定时器周期性驱动 */
#ifndef BEEP_TIMER_CALLBACK
#define BEEP_TIMER_CALLBACK 20
#endif

/* 蜂鸣器命令结构 */
typedef struct __Beep_T
{
    uint32_t timer;   /* 蜂鸣时间 */
    uint32_t onTime;  /* 蜂鸣持续时间(ms) */
    uint32_t offTime; /* 静音持续时间(ms) */
    uint32_t cycles;  /* 重复次数 */
    uint8_t state;    /* 蜂鸣状态：0-静音，1-蜂鸣 */
    uint8_t enable;   /* 蜂鸣使能：0-禁止，1-允许 */
} Beep_T;

void Beep_Init(void);
void Beep_On(void);
void Beep_Off(void);
void Beep_Play(uint32_t onMs, uint32_t offMs, uint32_t cycles);
void Beep_Stop(void);
void Beep_Enable(void);
void Beep_Disable(void);
void Beep_Tick(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_BEEP_H */
