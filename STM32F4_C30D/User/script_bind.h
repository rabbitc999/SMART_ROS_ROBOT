/**
  * @file    script_bind.h
  * @brief   Felis 脚本与硬件绑定层的对外接口
  */

#ifndef __SCRIPT_BIND_H
#define __SCRIPT_BIND_H

#ifdef __cplusplus
extern "C" {
#endif

/**
  * @brief  把硬件 C 函数注册进 Felis 脚本引擎
  * @param  无
  * @retval 无
  * @note   依赖 FL_Init() 已执行；在 Board_Init() 的 CMD_Init() 之后调用。
  */
void ScriptBind_Init(void);

/**
  * @brief  按节拍刷新脚本可见的硬件变量（$sensor / $chassis / $status）
  * @param  nowMs 当前毫秒时刻（HAL_GetTick()）
  * @retval 无
  * @note   在普通任务里周期调用，内部自己分频（20 ms / 100 ms）。
  *         首次调用会自动建立 dict 并发出初值。
  */
void ScriptBind_Tick(uint32_t nowMs);

#ifdef __cplusplus
}
#endif

#endif /* __SCRIPT_BIND_H */
