#include "bsp_timer.h"

/* DWT::CYCCNT 计的是 CPU 周期，不是微秒。
   168MHz 下一个微秒有 168 个周期，直接当微秒用会差 168 倍。 */
#define TIMER_CYCLES_PER_US     (SystemCoreClock / 1000000U)
#include "bsp_dwt.h"
#include "bsp_system.h"

/* 静态全局变量定义 */
static uint64_t s_TimeBaseMs;
static uint64_t s_TimeBaseTicks;

/**
  * @brief  初始化定时器时基
  * @note   F407 使用 SysTick 作为 1ms 时基（HAL 默认实现），微秒时基由 DWT CYCCNT 提供；
  *         周期定时中断可由 BSP_TIM_Base_Init 创建，本函数仅复位时间戳状态
  */
/**
  * @brief  初始化调度节拍定时器（TIM6，1ms 更新中断）
  * @param  无
  * @retval 无
  * @note   TIM7 是基本定时器，不占引脚（TIM6 已给超声波作 1MHz 计数）。本工程 TIM1/8/9/10/11
  *         给电机与前照灯，TIM2~5 给编码器。
  *         中断里不走 HAL 回调链，直接清 UIF 并调 Task_Tick()，
  *         节拍延迟可预期。优先级给到最高：控制节拍不能被串口推迟。
  */
static TIM_HandleTypeDef s_TickTim;

/**
  * @brief  初始化 1 ms 调度节拍定时器 TIM7
  * @return 无返回值
  */
void Timer_TickInit(void)
{
    uint32_t timClock = SystemCoreClock / 2U;   /* APB1 定时器时钟，F407 上为 84MHz */
    uint32_t prescaler = timClock / 1000000U;   /* 先降到 1MHz，一个计数就是 1us */

    if (prescaler == 0U)
    {
        prescaler = 1U;
    }

    __HAL_RCC_TIM7_CLK_ENABLE();

    s_TickTim.Instance = TIM7;
    s_TickTim.Init.Prescaler = prescaler - 1U;
    s_TickTim.Init.CounterMode = TIM_COUNTERMODE_UP;
    s_TickTim.Init.Period = 1000U - 1U;         /* 1MHz 下计 1000 个数 = 1ms */
    s_TickTim.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
    s_TickTim.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
    if (HAL_TIM_Base_Init(&s_TickTim) != HAL_OK)
    {
        Assert_Failed(__FILE__, __LINE__);
    }

    BSP_NVIC_Init(TIM7_IRQn, 0U, 0U);

    /* 不用 HAL_TIM_Base_Start_IT：中断函数自己清标志，
       避免多一层 HAL 回调分发 */
    (void)HAL_TIM_Base_Start(&s_TickTim);
    __HAL_TIM_ENABLE_IT(&s_TickTim, TIM_IT_UPDATE);
}

/**
  * @brief  初始化定时器与微秒时基（CYCCNT）
  * @return 无返回值
  */
void Timer_Init(void)
{
    s_TimeBaseMs = 0U;
    s_TimeBaseTicks = 0U;
}

/**
  * @brief  计算两个时刻计数值的时间差（处理溢出）
  * @param  startTick 起始计数值（HAL_GetTick() 返回值）
  * @param  endTick 结束计数值（HAL_GetTick() 返回值）
  * @retval 时间差（单位：ms）
  */
uint32_t Timer_GetDiffTick(uint32_t startTick, uint32_t endTick)
{
    if (endTick >= startTick)
    {
        return endTick - startTick;
    }

    /* 溢出情况：diff = (0xFFFFFFFF - startTick + 1) + endTick */
// 32 位 tick 回绕：拆成“到溢出”+“溢出后”两段相加，无符号减法天然处理回绕
    return (0xFFFFFFFFU - startTick + 1U) + endTick;
}

/**
  * @brief  计算此时刻与当前时刻计数值的时间差（处理溢出）
  * @param  startTick 起始计数值（HAL_GetTick() 返回值）
  * @retval 时间差（单位：ms）
  */
uint32_t Timer_GetDiffMs(uint32_t startTick)
{
    return Timer_GetDiffTick(startTick, HAL_GetTick());
}

/**
  * @brief  计算此时刻与当前时刻的微秒时间差
  * @param  startTick 起始计数值（Timer_GetTicks() 返回值）
  * @retval 时间差（单位：us）
  */
uint64_t Timer_GetDiffUs(uint64_t startTick)
{
    /* CYCCNT 是 32 位，168MHz 下约 25.6s 回绕一次。
       先用 32 位无符号减法自然处理回绕，再换算微秒，
       比把它当 64 位计数器再截断要准。 */
    uint32_t startUs = (uint32_t)startTick;
    uint32_t endUs   = (uint32_t)Timer_GetUsTicks();

    return (uint64_t)(endUs - startUs);
}

/**
  * @brief  获取微秒计数器当前值
  * @retval 微秒计数值（基于 DWT CYCCNT）
  */
uint64_t Timer_GetUsTicks(void)
{
    return (uint64_t)(DWT_GetTick() / TIMER_CYCLES_PER_US);
}

/**
  * @brief  清空微秒计数器（重置时间戳基准）
  */
void Timer_ClearUsTicks(void)
{
    s_TimeBaseTicks = Timer_GetUsTicks();
    s_TimeBaseMs = HAL_GetTick();
}

/**
  * @brief  获取 tick 计数值（单位：us，32 位 DWT 计数）
  * @retval 当前微秒计数值
  */
uint64_t Timer_GetTicks(void)
{
    return (uint64_t)DWT_GetTick();
}

/**
  * @brief  获取系统时间戳（毫秒）
  * @retval 当前时间戳（ms）
  */
uint64_t Timer_GetTimestampMs(void)
{
    uint64_t elapsedUs = Timer_GetDiffUs(s_TimeBaseTicks);

    return s_TimeBaseMs + elapsedUs / 1000ULL;
}

/**
  * @brief  设置系统时间戳
  * @param  timestamp 时间戳（ms）
  */
void Timer_SetTimestampMs(uint64_t timestamp)
{
    s_TimeBaseTicks = Timer_GetUsTicks();
    s_TimeBaseMs = timestamp;
}
