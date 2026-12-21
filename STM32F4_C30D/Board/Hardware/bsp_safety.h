#ifndef __BSP_SAFETY_H
#define __BSP_SAFETY_H

#include "bsp_system.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * 安全输入：使能开关（PD3）与急停按钮（PE0）
 *
 * 一、使能开关 SW3（扩展模块 BSI-10 拨动开关）
 *     1 脚（动触点）= PD3（串 R35 100R）
 *     2 脚          = 3V3
 *     3 脚          = GND
 *   拨到 GND 一侧读 0，拨到 3V3 一侧读 1。现场实测确认本工程为「读 1 = 使能」，
 *   即拨杆停在 3V3 一侧（写着 ON）才是使能。
 *   配 IN_D（内部下拉）后，换挡途中两个触点都断开的瞬间被拉到 0，
 *   即「失能」；杜邦线松脉时同样读 0，故障落在安全侧。
 *
 *   PD3 只做输入。若配成推挽输出，开关打到 3V3 一侧时会被 100R 反灌，
 *   虽有限流不至于损坏，但没有意义。
 *
 * 二、急停按钮 SW1（扩展模块 TS 轻触开关）
 *     1 脚（与 2 脚内部短接）= PE0，外部 R8 10K 上拉到 3V3
 *     3 脚（与 4 脚内部短接）= GND
 *     按下读 0。配 IN_U 与外部上拉并联，作为冗余，R8 掉了也能读高。
 *
 *   触发：按下即触发，不做「长按才停」的要求，去抖 2 次（约 10ms）。
 *   锁存：触发后进入等待松手态，松手后锁存。
 *   恢复：锁存态下连续按住 SAFETY_ESTOP_HOLD_MS 才解除。
 *         必须先松手再重新按住，否则触发的那一次按压会连带解锁。
 *
 *   急停只停电机，不调用 Servo_StopAll()——后者发 #255PDST! 会让舵机断电掉力，
 *   机械臂会砸下来，比不停更危险。
 */

#define SAFETY_EN_PORT              GPIOD
#define SAFETY_EN_PIN               GPIO_PIN_3
#define SAFETY_EN_ACTIVE_LOW        0   /* 0：读 1 = 使能（拨到 3V3 侧）；1：读 0 = 使能 */

#define SAFETY_ESTOP_PORT           GPIOE
#define SAFETY_ESTOP_PIN            GPIO_PIN_0
#define SAFETY_ESTOP_ACTIVE_LOW     1   /* 1：读 0 = 按下；0：读 1 = 按下 */

/*
 * 两路输入性质不同，采样节奏分开：
 *   急停是轻触键，按下要立刻停，节拍 5ms，去抖 2 次约 10ms；
 *   使能是 BSI-10 拨动开关，保持型、不会自抖，每 100ms 采一次就切换。
 *
 * 使能这一路的去抖是非对称的，两个方向要求不同：
 *   拨到 OFF（失能、危险方向）—— 采到就切，不等第二次确认。
 *       多等一拍就是车多跑 100ms，这个方向宁可误判。
 *   拨到 ON（使能、放开方向）—— 要连续 2 次（约 200ms）都是使能才生效。
 *       拨动开关换挡瞬间两个触点同时断开，会被下拉读成 0；
 *       不做确认的话「拨 ON」可能被误判成一次 0 -> 1 的重新授权。
 *
 * 100ms 由 5ms 节拍分频得到（SAFETY_EN_DIVIDER），不用 HAL_GetTick()：
 * 擦写 Flash 期间 CPU 取指挂起、tick 几乎不前进（约束 16），
 * 用 tick 判周期会让使能检测跟着一起卡住。
 */
#define SAFETY_TICK_MS              5U      /* 硬实时安全节拍 */
#define SAFETY_ESTOP_DEBOUNCE_N     2U
#define SAFETY_EN_PERIOD_MS         100U    /* 使能开关采样周期 */
#define SAFETY_EN_DEBOUNCE_N        2U      /* 只用于「使能」方向的确认 */
#define SAFETY_EN_DIVIDER           (SAFETY_EN_PERIOD_MS / SAFETY_TICK_MS)

#if (SAFETY_EN_PERIOD_MS % SAFETY_TICK_MS) != 0
#error "SAFETY_EN_PERIOD_MS 必须是 SAFETY_TICK_MS 的整数倍，否则分频出来的周期不准"
#endif

/* 急停锁存后需连续按住的时长 */
#define SAFETY_ESTOP_HOLD_MS        1500U

/*
 * 长按恢复后是否自动恢复软件使能标志（g_MotorEnableFlag）
 * 1：恢复后电机可直接受控，人已通过长按表达「继续」意图；
 * 0：恢复后仍需显式 Motor_Enable() 或发命令，适合联调阶段。
 */
#ifndef SAFETY_ESTOP_RESTORE_ENABLE
#define SAFETY_ESTOP_RESTORE_ENABLE 1
#endif

/* 急停状态 */
/**
  * @brief  急停状态机状态枚举
  */
typedef enum __SafetyEstopState_T
{
    SAFETY_ESTOP_ARMED = 0,      /* 正常，等待触发 */
    SAFETY_ESTOP_WAIT_RELEASE,   /* 已触发，等待松手 */
    SAFETY_ESTOP_LATCHED         /* 已锁存，等待长按恢复 */
} SafetyEstopState_T;

/**
  * @brief  初始化安全输入：使能开关（PD3）与急停（PE0）
  * @return 无返回值
  */
void Safety_Init(void);
/**
  * @brief  安全采样与状态机节拍，由 5 ms 硬实时任务调用
  * @return 无返回值
  */
void Safety_Step(void);   /* 硬实时任务调用：每 5ms 一次 */

/**
  * @brief  判断电机是否被允许输出（使能使能且未急停）
  * @return 1=允许，0=禁止
  */
uint8_t Safety_IsMotorEnabled(void);              /* 1：使能开关在 ON 且未急停 */
/**
  * @brief  判断当前是否处于急停锁存或等待松手状态
  * @return 1=急停中，0=正常
  */
uint8_t Safety_IsEstopped(void);                  /* 1：急停锁存或等待松手中 */
/**
  * @brief  获取急停状态机的当前状态
  * @return 急停状态枚举
  */
SafetyEstopState_T Safety_GetEstopState(void);
/**
  * @brief  获取急停累计触发次数
  * @return 累计触发次数
  */
uint32_t Safety_GetEstopTripCount(void);          /* 累计触发次数 */
/**
  * @brief  获取使能开关累计切换次数（诊断用）
  * @return 累计切换次数
  */
uint32_t Safety_GetEnableSwitchCount(void);       /* 使能开关累计切换次数（诊断用） */
/**
  * @brief  获取使能开关去抖后的电平（1=使能）
  * @return 使能电平：1=使能，0=失能
  */
uint8_t  Safety_GetEnableLevel(void);            /* 使能开关去抖后的电平，1=使能；不含急停判断 */
/**
  * @brief  获取急停当前已按住时长
  * @return 已按住时长，单位 ms
  */
uint16_t Safety_GetEstopHoldMs(void);             /* 当前已按住时长，可用于进度显示 */
/**
  * @brief  获取解除急停所需的长按时长
  * @return 目标时长，单位 ms
  */
uint16_t Safety_GetEstopHoldTargetMs(void);       /* 恢复所需时长，同上 */
/**
  * @brief  命令层强制解除急停（等价长按满时长）
  * @return 无返回值
  */
void Safety_ClearEstop(void);                     /* 命令层强制解锁，等价长按满时长 */

#ifdef __cplusplus
}
#endif

#endif /* __BSP_SAFETY_H */
