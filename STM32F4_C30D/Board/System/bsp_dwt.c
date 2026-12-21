#include "bsp_dwt.h"
#include "bsp_timer.h"

/* 静态全局变量 */
static uint8_t s_DWT_InitFlag = 0U;  /* DWT 初始化完成标志 */

/**
  * @brief  确保 DWT CYCCNT 计数器处于运行状态
  * @note   调试探针断开可能清除 TRCENA，每次读取前重新使能
  */
static void DWT_EnsureRunning(void)
{
// 先使能 DWT 跟踪模块，否则写 CYCCNT 无效（必须置 TRCENA）
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    __DSB();
    __ISB();
}

/**
  * @brief  初始化 DWT 定时器（使能 CYCCNT 计数器）
  * @retval 0-初始化成功，1-初始化失败（DWT 未使能）
  */
uint8_t DWT_Init(void)
{
    if (s_DWT_InitFlag == 1U)
    {
        return 0U;
    }

    /* 1. 使能 DWT 外设（DEMCR 寄存器 TRCENA 位） */
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;

    /* 2. 清零 CYCCNT 计数器 */
    DWT->CYCCNT = 0U;

    /* 3. 使能 CYCCNT 计数器（DWT_CTRL 寄存器 CYCCNTENA 位） */
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

    /* 4. 验证初始化结果 */
    if ((DWT->CTRL & DWT_CTRL_CYCCNTENA_Msk) != 0U)
    {
        s_DWT_InitFlag = 1U;
        return 0U;
    }

    return 1U;
}

/**
  * @brief  获取 DWT 当前计数值（32 位无符号数）
  * @retval 当前 CYCCNT 寄存器值（单位：时钟周期）
  * @note   计数器溢出后自动归零，溢出周期约 25.6 秒（168MHz 主频）
  */
uint32_t DWT_GetTick(void)
{
    if (s_DWT_InitFlag == 0U)
    {
        return 0U;
    }

    DWT_EnsureRunning();
    return DWT->CYCCNT;
}

/**
  * @brief  微秒级精准延时
  * @param  us 延时时长（单位：us），范围：1~DWT_MAX_DELAY_US
  */
void DWT_DelayUs(uint32_t us)
{
    uint32_t startTick, targetTick, startHalTick, deltaHalTick;

    if ((s_DWT_InitFlag == 0U) || (us == 0U) || (us > DWT_MAX_DELAY_US))
    {
        return;
    }

    DWT_EnsureRunning();
    startTick = DWT->CYCCNT;
    targetTick = us * DWT_TICK_PER_US;
    startHalTick = HAL_GetTick();
    deltaHalTick = us / 1000U + 1U;

    /* 无符号差值天然处理 CYCCNT 回绕 */
    while ((uint32_t)(DWT->CYCCNT - startTick) < targetTick)
    {
        if ((CoreDebug->DEMCR & CoreDebug_DEMCR_TRCENA_Msk) == 0U ||
            (DWT->CTRL & DWT_CTRL_CYCCNTENA_Msk) == 0U)
        {
            DWT_EnsureRunning();
        }
        if (Timer_GetDiffMs(startHalTick) > deltaHalTick)
        {
            break;
        }
    }
}

/**
  * @brief  纳秒级精准延时
  * @param  ns 延时时长（单位：ns）
  */
void DWT_DelayNs(uint32_t ns)
{
    uint32_t startTick, targetTick;

    if ((s_DWT_InitFlag == 0U) || (ns == 0U) || (ns > DWT_MAX_DELAY_NS))
    {
        return;
    }

    DWT_EnsureRunning();
    startTick = DWT->CYCCNT;
    targetTick = (uint32_t)(((uint64_t)ns * DWT_CPU_FREQ_MHZ + 999U) / 1000U);
    while ((uint32_t)(DWT->CYCCNT - startTick) < targetTick)
    {
        if ((CoreDebug->DEMCR & CoreDebug_DEMCR_TRCENA_Msk) == 0U ||
            (DWT->CTRL & DWT_CTRL_CYCCNTENA_Msk) == 0U)
        {
            DWT_EnsureRunning();
        }
    }
}

/**
  * @brief  毫秒级精准延时
  * @param  ms 延时时长（单位：ms），范围：1~DWT_MAX_DELAY_MS
  */
void DWT_DelayMs(uint32_t ms)
{
    if ((ms == 0U) || (ms > DWT_MAX_DELAY_MS))
    {
        return;
    }

    while (ms--)
    {
        DWT_DelayUs(1000U);
    }
}

/**
  * @brief  1ms 精准延时（软件 I2C/OLED 等时序常用）
  */
void DWT_Delay1ms(void)
{
    DWT_DelayUs(1000U);
}

/**
  * @brief  计算两个 DWT 计数值的时间差（处理溢出）
  * @param  startTick 起始计数值（DWT_GetTick() 返回值）
  * @param  endTick 结束计数值（DWT_GetTick() 返回值）
  * @retval 时间差（单位：us）
  */
uint32_t DWT_GetTimeDiffUs(uint32_t startTick, uint32_t endTick)
{
    uint32_t diffTicks;

    if (s_DWT_InitFlag == 0U)
    {
        return 0U;
    }

    if (endTick >= startTick)
    {
        diffTicks = endTick - startTick;
    }
    else
    {
        diffTicks = (0xFFFFFFFFU - startTick + 1U) + endTick;
    }

    return diffTicks / DWT_TICK_PER_US;
}

/**
  * @brief  计算此时刻与当前时刻的 DWT 时间差（处理溢出）
  * @param  startTick 起始计数值（DWT_GetTick() 返回值）
  * @retval 时间差（单位：us）
  */
uint32_t DWT_GetDiffUs(uint32_t startTick)
{
    return DWT_GetTimeDiffUs(startTick, DWT_GetTick());
}
