#ifndef __RUN_TASKS_H
#define __RUN_TASKS_H

#ifdef __cplusplus
extern "C" {
#endif

/**
  * @brief  建立任务表并完成上电动作
  * @param  无
  * @retval 无
  * @note   须在 Timer_TickInit() 之前调用：节拍还没起来时先把任务登记好，
  *         并给硬实时任务设定周期，避免第一节拍就用 0 周期连跑。
  */
void ProgramTask_Init(void);

#ifdef __cplusplus
}
#endif

#endif /* __RUN_TASKS_H */
