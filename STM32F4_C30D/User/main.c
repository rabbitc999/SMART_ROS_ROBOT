/**
  * @file    main.c
  * @brief   L150Pro_C30D STM32F407VET6 入口：simple_task 调度 + TIM7 硬实时节拍
  * @note    代码组织参考 H743 工程：
  *
  *          Board_Init()         外设与参数初始化（顺序见 bsp_system.c）
  *          ProgramTask_Init()   建立任务表、上电姿态、开机打印
  *          Timer_TickInit()     启动 TIM7 的 1ms 更新中断，节拍开始
  *          while(1) Task_Loop() 主循环只跑普通任务
  *
  *          节拍中断里做两件事：推进普通任务的计时，直接执行硬实时任务
  *          （安全输入 5ms、差速底盘 20ms）。控制类逻辑放在中断里，
  *          串口打印与 OLED 刷新放在普通任务里，两者互不干扰。
  *
  *          超声波仍是「TIM6 自由运行计数 + ECHO 外部中断」的非阻塞实现：
  *          TIM6 与调度节拍用的 TIM7 是两个定时器，互不影响。
  */

#include "bsp_system.h"
#include "simple_task.h"
#include "run_tasks.h"

/**
  * @brief  调度节拍中断：TIM7 更新事件，周期 1ms
  * @param  无
  * @retval 无
  * @note   UIF 是 rc_w0 位，写 0 清除，所以往 SR 写 ~UIF。
  *         这里不走 HAL 的回调分发，避免多一层间接调用带来的抖动。
  */
void TIM7_IRQHandler(void)
{
    if ((TIM7->SR & TIM_SR_UIF) != 0U)
    {
        TIM7->SR = (uint32_t)(~TIM_SR_UIF);

        /* 普通任务计时推进 + 硬实时任务就地执行 */
        Task_Tick();
    }
}

/**
  * @brief  程序入口
  * @param  无
  * @retval 无
  * @note   全部业务都在任务里，主循环只负责调度，不放任何具体逻辑。
  */
int main(void)
{
    /* 板级初始化：时钟、时基、参数区、串口、按键、编码器、底盘、电机、安全输入 */
    Board_Init();

    /* 建立任务表并完成上电动作，此时节拍还没起来 */
    ProgramTask_Init();

    /* 启动 1ms 节拍，硬实时任务从这一刻开始按周期运行 */
    Timer_TickInit();

    /* 看门狗最后启动：IWDG 一旦开就无法用软件关闭，只能靠复位。
       放在这里保证两件事都已完成：
         1) ProgramTask_Init() 里已把 Watchdog_Feed 注册成 IDLE 钩子，
            否则刚启狗就会因为没人喂而复位；
         2) 所有外设初始化完毕，不会初始化到一半就超时。
       不能放 Board_Init()：那时还没有任务表，钩子无从注册。 */
    Watchdog_Init();

    while (1)
    {
        (void)Task_Loop();
    }
}
