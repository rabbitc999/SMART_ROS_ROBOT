/**
  * @file bsp_watchdog.c
  * @brief 独立看门狗（IWDG）实�?  *
  * 设计要点（改之前先读一遍）�?  *
  *  1. **喂狗点唯一**。挂在调度器�?IDLE 钩子上（Task_Loop 判定
  *     isRunning==0 时触发）。任一任务卡死出不来，isRunning 恒为 1�?  *     钩子不会被调用，狗必然咬。这�?每个任务里喂一�?强得�?—�?  *     后者任一个任务卡死都发现不了�?  *
  *  2. **不用定时器中断喂�?*。TIM7 中断能进只说明时钟还在跑�?  *     说明不了任何任务活着。中断喂狗等于让看门狗变成只会数数的哑巴�?  *
  *  3. **调试必须能暂�?*。不冻结 IWDG 的话，一打断点板子就复位�?  *     完全没法调试。DBGMCU->APB1FZ �?Init 里开�?  */
#include "bsp_watchdog.h"
#include "bsp_system.h"

/* IWDG 句柄：HAL_IWDG_Init 会写进去，之�?Refresh 用它 */
static IWDG_HandleTypeDef s_Handle;

/* 启动早期缓存下来的复位原因（RCC->CSR 读后清零，不能反复读�?*/
static WatchdogResetCause_T s_ResetCause = WATCHDOG_RESET_NONE;

/* 喂狗计数：诊断用，能看出 IDLE 钩子是否在工�?*/
static volatile uint32_t s_FeedCount = 0U;

/**
  * @brief �?RCC->CSR 解析并清零复位标�?  * @param �?  * @retval 复位原因
  * @note  必须尽早调用一次。标志位是读后清零（RMVF），
  *        晚读可能被别处先清掉，就再也判不�?是不是狗咬的"�?  */
static WatchdogResetCause_T WatchdogCaptureResetCause(void)
{
    uint32_t csr = RCC->CSR;
    WatchdogResetCause_T cause = WATCHDOG_RESET_NONE;

    /* 判据顺序：优先报最具体的那个。IWDG 最值得关注，所以排在最前�?*/
    if ((csr & RCC_CSR_IWDGRSTF) != 0U)
    {
        cause = WATCHDOG_RESET_IWDG;
    }
    else if ((csr & RCC_CSR_WWDGRSTF) != 0U)
    {
        cause = WATCHDOG_RESET_WWDG;
    }
    else if ((csr & RCC_CSR_SFTRSTF) != 0U)
    {
        cause = WATCHDOG_RESET_SOFT;
    }
    else if ((csr & RCC_CSR_BORRSTF) != 0U)
    {
        cause = WATCHDOG_RESET_BOR;
    }
    else if ((csr & RCC_CSR_PINRSTF) != 0U)
    {
        cause = WATCHDOG_RESET_PIN;
    }
    else if ((csr & RCC_CSR_PORRSTF) != 0U)
    {
        cause = WATCHDOG_RESET_POR;
    }

    /* 清标志，否则下次上电还报这一次的原因 */
    __HAL_RCC_CLEAR_RESET_FLAGS();
    return cause;
}

/**
  * @brief  初始化独立看门狗 IWDG（约 3 秒超时）
  * @return 无返回值
  */
void Watchdog_Init(void)
{
    /* 先抓复位原因，再启狗 —�?顺序不能反，否则抓到的可能是本次启动之后的新标志 */
    s_ResetCause = WatchdogCaptureResetCause();

    /* 调试暂停时冻�?IWDG。没有这一句，打断点观察变量时板子会自己复位，
       整个调试过程无法进行�?*/
    __HAL_DBGMCU_FREEZE_IWDG();

    /* STM32F4 �� IWDG_InitTypeDef ֻ�� Prescaler / Reload �����ֶΣ�
     * û�� F7/H7 ������ Window��F4 �Ĵ��ڹ������� WWDG �ϣ���
     * ����ֻ�賬ʱ���ޣ�������ι����Ψһ�ҺϷ�������Ҫ����Լ���� */
    s_Handle.Instance       = IWDG;
    s_Handle.Init.Prescaler = IWDG_PRESCALER_32;              /* LSI 32 kHz / 32 = 1 kHz */
    s_Handle.Init.Reload    = WATCHDOG_TIMEOUT_MS - 1U;       /* 1 kHz �?tick 1 ms */

    (void)HAL_IWDG_Init(&s_Handle);
}

/**
  * @brief  喂狗（仅调度器 IDLE 钩子调用）
  * @return 无返回值
  */
void Watchdog_Feed(void)
{
    (void)HAL_IWDG_Refresh(&s_Handle);
    s_FeedCount++;
}

/**
  * @brief  获取本次复位原因
  * @return 复位原因枚举
  */
WatchdogResetCause_T Watchdog_GetResetCause(void)
{
    return s_ResetCause;
}

/**
  * @brief  把复位原因转换为中文名称
  * @param  cause 复位原因
  * @return 原因名称字符串
  */
const char *Watchdog_ResetCauseName(WatchdogResetCause_T cause)
{
    switch (cause)
    {
    case WATCHDOG_RESET_IWDG: return "IWDG";
    case WATCHDOG_RESET_WWDG: return "WWDG";
    case WATCHDOG_RESET_SOFT: return "SOFT";
    case WATCHDOG_RESET_BOR:  return "BOR";
    case WATCHDOG_RESET_PIN:  return "PIN";
    case WATCHDOG_RESET_POR:  return "POR";
    default:                  return "NONE";
    }
}

/**
  * @brief  获取累计喂狗次数
  * @return 累计喂狗次数
  */
uint32_t Watchdog_GetFeedCount(void)
{
    return s_FeedCount;
}
