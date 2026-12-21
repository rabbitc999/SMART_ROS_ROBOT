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
/**
  * @brief  蜂鸣器播放序列参数结构
  */
typedef struct __Beep_T
{
    uint32_t timer;   /* 蜂鸣时间 */
    uint32_t onTime;  /* 蜂鸣持续时间(ms) */
    uint32_t offTime; /* 静音持续时间(ms) */
    uint32_t cycles;  /* 重复次数 */
    uint8_t state;    /* 蜂鸣状态：0-静音，1-蜂鸣 */
    uint8_t enable;   /* 蜂鸣使能：0-禁止，1-允许 */
} Beep_T;

/**
  * @brief  初始化蜂鸣器 PWM 引脚
  * @return 无返回值
  */
void Beep_Init(void);
/**
  * @brief  打开蜂鸣器
  * @return 无返回值
  */
void Beep_On(void);
/**
  * @brief  关闭蜂鸣器
  * @return 无返回值
  */
void Beep_Off(void);
/**
  * @brief  按“响 onMs / 停 offMs”循环播放蜂鸣
  * @param  onMs 每次响的时长（ms）
  * @param  offMs 每次停的时长（ms）
  * @param  cycles 循环次数
  * @return 无返回值
  */
void Beep_Play(uint32_t onMs, uint32_t offMs, uint32_t cycles);
/**
  * @brief  停止当前蜂鸣序列并关闭输出
  * @return 无返回值
  */
void Beep_Stop(void);
/**
  * @brief  使能蜂鸣器
  * @return 无返回值
  */
void Beep_Enable(void);
/**
  * @brief  禁止蜂鸣器
  * @return 无返回值
  */
void Beep_Disable(void);
/**
  * @brief  蜂鸣器节拍驱动，由定时器周期调用以推进播放序列
  * @return 无返回值
  */
void Beep_Tick(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_BEEP_H */
