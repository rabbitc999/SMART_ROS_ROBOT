#ifndef __BSP_ULTRASONIC_H
#define __BSP_ULTRASONIC_H

#include "bsp_system.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================ 引脚定义 ============================
 * 2026-11-28 按实物确认：最初给出的描述是「PC10/PD15 为后、PC11/PA7 为前」，
 * 实测车头是 PC10/PD15、车尾是 PC11/PA7，两者相反。
 * 此处已在 BSP 层直接对调，上层按 FRONT = 车头、BACK = 车尾 使用即可，
 * 不再需要任何显示层换算。
 * ================================================================ */

/* 前超声波（车头）：TRIG=PC10（推挽输出），ECHO=PD15（EXTI15，双边沿中断） */
#define ULTRASONIC_FRONT_TRIG_GPIO_PORT GPIOC
#define ULTRASONIC_FRONT_TRIG_GPIO_PIN  GPIO_PIN_10
#define ULTRASONIC_FRONT_ECHO_GPIO_PORT GPIOD
#define ULTRASONIC_FRONT_ECHO_GPIO_PIN  GPIO_PIN_15

/* 后超声波（车尾）：TRIG=PC11（推挽输出），ECHO=PA7（EXTI7，双边沿中断） */
#define ULTRASONIC_BACK_TRIG_GPIO_PORT  GPIOC
#define ULTRASONIC_BACK_TRIG_GPIO_PIN   GPIO_PIN_11
#define ULTRASONIC_BACK_ECHO_GPIO_PORT  GPIOA
#define ULTRASONIC_BACK_ECHO_GPIO_PIN   GPIO_PIN_7

/* 计时定时器：TIM6 自由运行 @1MHz（1 tick = 1us），仅作时基，不使能更新中断。
   TIM2/3/4/5 已被四路编码器占用、TIM9/10/11 已被电机 PWM 占用，故选用 TIM6。 */
#define ULTRASONIC_TIM                  TIM6

/* TRIG 触发脉冲宽度（us） */
#define ULTRASONIC_TRIG_PULSE_US        10U
/* 单次测量等待回波的超时时间（ms），30ms 约对应 5m 量程，超过则判为无回波 */
#define ULTRASONIC_ECHO_TIMEOUT_MS      30U
/* 自动轮询间隔（ms）：两路交替触发，同一时刻只测一路，避免两路声波互相串扰 */
#define ULTRASONIC_POLL_PERIOD_MS       20U
/* 声速换算系数：距离(cm) = 回波高电平宽度(us) / 58 */
#define ULTRASONIC_US_PER_CM            58.0f
/* 中值滤波窗口长度：对每路最近 3 次有效回波宽度取中位数，抑制单次毛刺与偶发跳变 */
#define ULTRASONIC_MEDIAN_WINDOW        3U

/**
  * @brief  超声波模块编号
  * @note   ULTRASONIC_COUNT 仅用于数组边界与合法性判断，不可作为有效编号传入接口
  */
typedef enum __UltrasonicId_T
{
    ULTRASONIC_FRONT = 0, /* 前超声波（车头）：TRIG=PC10，ECHO=PD15 */
    ULTRASONIC_BACK,      /* 后超声波（车尾）：TRIG=PC11，ECHO=PA7 */
    ULTRASONIC_COUNT      /* 超声波模块总数 */
} UltrasonicId_T;

/**
  * @brief  初始化超声波：TIM6 时基 + TRIG 输出 + ECHO 双边沿中断
  * @note   TIM6 以 1MHz 自由运行，ECHO 引脚配置为上升/下降沿 EXTI；
  *         初始化完成后自动轮询默认开启，主循环调用 Ultrasonic_Process() 即可
  */
void Ultrasonic_Init(void);

/**
  * @brief  超声波后台任务，需在主循环中高频调用（建议每圈都调用）
  * @note   负责两件事：① 检查测量超时并作废；② 按 ULTRASONIC_POLL_PERIOD_MS
  *         间隔交替触发前后两路。函数本身不阻塞，单次执行时间为微秒级
  */
void Ultrasonic_Process(void);

/**
  * @brief  手动触发指定模块的一次非阻塞测量
  * @param  id 超声波模块编号，取值范围 UltrasonicId_T
  * @note   仅发出 10us TRIG 脉冲并把该路状态置为「等待回波」，
  *         结果由 EXTI 中断写入缓存，需稍后通过 Ultrasonic_GetDistanceCm() 读取
  */
void Ultrasonic_Trigger(UltrasonicId_T id);

/**
  * @brief  使能或关闭自动轮询
  * @param  enable 1-开启（默认），0-关闭，仅做手动测量
  */
void Ultrasonic_SetAutoPoll(uint8_t enable);

/**
  * @brief  查询指定模块是否正在等待回波
  * @param  id 超声波模块编号
  * @retval 1-测量进行中；0-空闲、已完成或编号非法
  */
uint8_t Ultrasonic_IsMeasuring(UltrasonicId_T id);

/**
  * @brief  读取中值滤波后的回波高电平宽度
  * @param  id 超声波模块编号
  * @retval 最近 3 次有效测量的中位数，单位 us；超时、无样本或编号非法返回 0
  * @note   非阻塞接口，读取的是中断缓存值，不会发起新的测量；
  *         窗口为 ULTRASONIC_MEDIAN_WINDOW(3)，样本不足 3 个时返回最新一次有效值；
  *         测量进行中（WAIT_ECHO）返回窗口内的历史滤波值，避免显示闪 "--"
  */
uint32_t Ultrasonic_GetEchoUs(UltrasonicId_T id);

/**
  * @brief  读取中值滤波后的距离
  * @param  id 超声波模块编号
  * @retval 距离值，单位 cm；超时、未测量或编号非法返回 0.0f
  * @note   非阻塞接口，数据由 Ultrasonic_Process() 在后台刷新，
  *         取值为最近 3 次有效测量的中位数换算结果；
  *         换算关系为 距离 = 回波宽度(us) / 58
  */
float Ultrasonic_GetDistanceCm(UltrasonicId_T id);

/**
  * @brief  ECHO 双边沿中断统一入口
  * @note   由 stm32f4xx_it.c 的 EXTI9_5_IRQHandler / EXTI15_10_IRQHandler 调用，
  *         应用层不要直接调用
  */
void Ultrasonic_EXTI_IRQHandler(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_ULTRASONIC_H */
