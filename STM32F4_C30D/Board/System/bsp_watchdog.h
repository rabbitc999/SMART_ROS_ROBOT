/**
  * @file bsp_watchdog.h
  * @brief 独立看门狗（IWDG）封装
  *
  * 喂狗点只有一个：注册给调度器的 IDLE 钩子。
  * 见 simple_task.h 的 Task_SetIdleCallback()。
  */
#ifndef __BSP_WATCHDOG_H
#define __BSP_WATCHDOG_H

#include <stdint.h>

/* 超时窗口 3 秒。
 *
 * 为什么是 3 秒而不是更短：
 *   - Param_Save() 擦 Sector 7 期间 CPU 取指挂起约 1 秒，
 *     2 秒窗口只剩 2 倍余量；
 *   - LSI 精度只有 ±40%（RM0090：17~47 kHz）。配 3 秒时，
 *     LSI 偏到 47 kHz 实际是 2.04 秒，仍能容纳一次 Param_Save()；
 *     若配 2 秒，最坏只剩 1.36 秒，擦一次 Flash 就可能复位。
 *
 * 想收紧到 1 秒必须先改 Param_Save()：在擦除前后各喂一次，
 * 否则每次保存参数都会把板子重启。
 */
#define WATCHDOG_TIMEOUT_MS   3000U

/* 复位原因位（与 RCC->CSR 对应，读后已清零） */
/**
  * @brief  看门狗复位原因枚举
  */
typedef enum __WatchdogResetCause_T
{
    WATCHDOG_RESET_NONE = 0,   /* 读不到历史，通常是上电首次 */
    WATCHDOG_RESET_POR,        /* 上电/掉电复位 */
    WATCHDOG_RESET_PIN,        /* 外部 NRST 引脚 */
    WATCHDOG_RESET_IWDG,       /* 独立看门狗 —— 喂狗超时 */
    WATCHDOG_RESET_WWDG,       /* 窗口看门狗 */
    WATCHDOG_RESET_SOFT,       /* 软件复位 */
    WATCHDOG_RESET_BOR         /* 欠压复位 */
} WatchdogResetCause_T;

/**
 * @brief  初始化并启动 IWDG
 * @param  无
 * @retval 无
 * @note   必须在 Board_Init() 末尾、所有外设初始化完成之后调用。
 *         IWDG 一旦启动**无法用软件关闭**，只能靠复位 —— 所以不要
 *         做"只初始化不启动"的开关，那只会制造"以为有保护其实没有"。
 *         内部会开启调试冻结（DBGMCU），否则打断点就复位。
 */
void Watchdog_Init(void);

/**
 * @brief  喂狗
 * @param  无
 * @retval 无
 * @note   只应由注册到 Task_SetIdleCallback() 的那个回调调用，
 *         不要散落在各个任务里 —— 那样任一任务卡死都不会复位。
 *         唯一的合法例外是 Param_Save() 擦除前后各一次。
 */
void Watchdog_Feed(void);

/**
 * @brief  读取本次复位的原因
 * @param  无
 * @retval WatchdogResetCause_T
 * @note   必须在启动早期调用一次并缓存结果：RCC->CSR 的标志是
 *         读后清零（RMVF），晚调用可能被别处先清掉。
 */
WatchdogResetCause_T Watchdog_GetResetCause(void);

/**
 * @brief  复位原因的英文短名
 * @param  cause 原因
 * @retval 静态字符串，如 "IWDG"
 */
const char *Watchdog_ResetCauseName(WatchdogResetCause_T cause);

/**
 * @brief  读取自启动以来的喂狗次数（诊断用）
 * @param  无
 * @retval 次数
 * @note   数值持续增长说明 IDLE 钩子在正常工作。
 */
uint32_t Watchdog_GetFeedCount(void);

#endif /* __BSP_WATCHDOG_H */
