#ifndef __CMD_H
#define __CMD_H

#include "cmd_port.h"
#include "cmd_hex.h"
#include "cmd_string.h"
#include "cmd_user_hex.h"
#include "cmd_user_string.h"

#include "cmd_config.h"
#include "cmd_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 一条待执行的命令行（深拷贝，不持有调用者的缓冲）
 * @note  line 按 CMD_STR_BUFFER_SIZE 分配，由 CMD_LineQueuePush() 拷贝进来。
 */
typedef struct __CmdLineItem_T
{
    char     line[CMD_STR_BUFFER_SIZE];
    uint16_t length;
    uint8_t  port;
} CmdLineItem_T;

/**
 * @brief  命令模块初始化：装配运行时回调并初始化 io/HEX/字符串子系统
 * @param  无
 * @retval 无
 */
void CMD_Init(void);
/**
 * @brief  命令前台任务：收包解析、周期广播、超时清理与统计刷新
 * @param  无
 * @retval 无
 * @note   必须在主循环周期调用，不得在中断或接收回调内调用。
 */
void CMD_Task(void);
/**
 * @brief  兼容入口：把接收缓冲喂给命令运行时解析
 * @param  comX: 串口号
 * @param  rxData: 接收数据首地址
 * @param  rxDataLength: 字节数
 * @param  strictMode: 严格模式标志
 * @retval 运行时处理结果
 */
uint8_t CMD_ProcessDFA(uint8_t comX, uint8_t *rxData, uint16_t rxDataLength, uint8_t strictMode);

/* ---- 命令行队列（CMD_Task 收包 -> Felis_Task 执行，二者解耦） ---- */

/**
 * @brief  投递一条命令行到待执行队列
 * @param  port 来源串口
 * @param  line 命令行文本（会被拷贝）
 * @param  length 长度（不含结尾 NUL）
 * @retval 0 成功；1 队列满
 * @note   队列满时调用方应回 "busy"，丢一条命令远好过让整机卡死。
 */
uint8_t CMD_LineQueuePush(uint8_t port, const char *line, uint16_t length);

/**
 * @brief  是否有待执行的命令行
 * @retval 1 有；0 无
 */
uint8_t CMD_LinePending(void);

/**
 * @brief  取出一条命令行（出队）
 * @param  out 输出缓冲，非 NULL
 * @retval 1 取到；0 队列空
 * @note   取出后由 Felis_Task 负责调用 CMD_StrProcess() 执行。
 */
uint8_t CMD_LinePop(CmdLineItem_T *out);

extern CmdRuntimeStats_T g_CMD_RuntimeStats;

#ifdef __cplusplus
}
#endif

#endif
