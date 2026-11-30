#include "bsp_beep.h"
#include "bsp_periph.h"

/* 使用静态变量存储蜂鸣器命令 */
static volatile Beep_T s_Beep = { 0 };

/**
  * @brief  初始化蜂鸣器相关的 GPIO 引脚
  * @param  无
  * @retval 无
  * @note   PA8 推挽输出，高电平响、低电平不响；初始化后默认不响且禁止蜂鸣
  */
void Beep_Init(void)
{
    /* 配置 GPIO 引脚 */
    BSP_GPIO_ClkEnable(BEEP_GPIO_PORT);
    BSP_GPIO_Init(BEEP_GPIO_PORT, BEEP_GPIO_PIN, OUT_PP);

    /* 设置默认电平 */
    BSP_GPIO_WritePin(BEEP_GPIO_PORT, BEEP_GPIO_PIN, 0);
}

/**
  * @brief  蜂鸣器开启（受使能开关 s_Beep.enable 控制）
  * @param  无
  * @retval 无
  * @note   enable 为 1 时向 PA8 写高电平，蜂鸣器响
  */
void Beep_On(void)
{
    BSP_GPIO_WritePin(BEEP_GPIO_PORT, BEEP_GPIO_PIN, s_Beep.enable);
}

/**
  * @brief  蜂鸣器关闭
  * @param  无
  * @retval 无
  * @note   向 PA8 写低电平，蜂鸣器不响
  */
void Beep_Off(void)
{
    BSP_GPIO_WritePin(BEEP_GPIO_PORT, BEEP_GPIO_PIN, 0);
}

/**
  * @brief  蜂鸣器定时器回调函数（按开/关时间交替控制蜂鸣）
  * @param  无
  * @retval 无
  * @note   应由定时器周期性调用，调用间隔为 BEEP_TIMER_CALLBACK(ms)
  */
void Beep_Tick(void)
{
    /* 蜂鸣器未激活时关闭蜂鸣器并直接返回 */
    if (s_Beep.cycles > 0)
    {
        s_Beep.timer += BEEP_TIMER_CALLBACK;

        if (s_Beep.state == 0 && s_Beep.timer > s_Beep.offTime) /* 未开启 */
        {
            s_Beep.timer = 0;
            s_Beep.state = 1;
            Beep_On();
            return;
        }
        if (s_Beep.state == 1 && s_Beep.timer > s_Beep.onTime)
        {
            s_Beep.cycles--;
            s_Beep.timer = 0;
            s_Beep.state = 0;
            Beep_Off();
            return;
        }
    }
    else
    {
        s_Beep.state = 0;
        s_Beep.timer = 0;
        s_Beep.cycles = 0;
        Beep_Off();
        return;
    }
}

/**
  * @brief  发送蜂鸣控制命令
  * @param  onMs   蜂鸣持续时间(ms)
  * @param  offMs  两次蜂鸣之间的间隔时间(ms)
  * @param  cycles 蜂鸣重复次数
  * @retval 无
  * @note   上一次蜂鸣尚未结束时忽略新命令；需先调用 Beep_Enable 才发声
  */
void Beep_Play(uint32_t onMs, uint32_t offMs, uint32_t cycles)
{
    if (s_Beep.cycles > 0) { return; }

    /* 设置新命令参数 */
    s_Beep.onTime = onMs;
    s_Beep.offTime = offMs;
    s_Beep.cycles = cycles;
    s_Beep.timer = onMs;
    s_Beep.state = 0;
}

/**
  * @brief  立即停止蜂鸣
  * @param  无
  * @retval 无
  * @note   清零重复次数并关闭蜂鸣器输出
  */
void Beep_Stop(void)
{
    /* 停止蜂鸣器 */
    s_Beep.cycles = 0;
    Beep_Off();
}

/**
  * @brief  禁止蜂鸣（蜂鸣器输出恒为低电平）
  * @param  无
  * @retval 无
  * @note   同时停止当前蜂鸣，Beep_Play 不再产生声音
  */
void Beep_Disable(void)
{
    /* 禁止蜂鸣并停止输出 */
    s_Beep.enable = 0;
    Beep_Stop();
}

/**
  * @brief  允许蜂鸣（恢复蜂鸣器输出）
  * @param  无
  * @retval 无
  * @note   仅置位使能标志，不主动发声；需配合 Beep_Play 使用
  */
void Beep_Enable(void)
{
    /* 允许蜂鸣器输出 */
    s_Beep.enable = 1;
}
