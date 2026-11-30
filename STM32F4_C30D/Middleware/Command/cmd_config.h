#ifndef __CMD_CONFIG_H
#define __CMD_CONFIG_H

/* 错误码 */
#define CMD_NO_ERROR               0
#define CMD_ERROR_OTHER            -1
#define CMD_ERROR_TYPE             -3
#define CMD_ERROR_EXCUTE           -4
#define CMD_ERROR_COMMAND          -5
#define CMD_ERROR_PARAMENER_FORMAT -6
#define CMD_ERROR_PARAMENER_COUNT  -7
#define CMD_ERROR_BUFFER_OVERFLOW  -8

/* 串口相关：必须与 bsp_uart.h 的 COM_COUNT（COM1~COM4）保持一致 */
#define CMD_COM_COUNT              4

/* 错误码定义 */
#define CMD_HEX_ERROR_DATA_LENGTH  0x01 /* 数据长度错误 */
#define CMD_HEX_ERROR_DATA_FORMAT  0x02 /* 时间戳无效 */
#define CMD_HEX_ERROR_UNKNOWN_CMD  0x03 /* 未知命令 */
#define CMD_HEX_ERROR_SAFETY       0x04 /* 安全闸未开放（使能开关 OFF 或急停锁存） */
#define CMD_HEX_ERROR_PARAM        0x05 /* 参数非法（NaN/Inf 等） */
#define CMD_HEX_ERROR_ARM_BASE     0x10 /* 机械臂逆解失败：具体码 = 0x10 + ArmStatus_T（0x10~0x18） */

/* 内存分配大小 */
#define CMD_STR_BUFFER_SIZE        256
#define CMD_STR_MAX_REG_COUNT      40 /* 最大命令节点数 */
#define CMD_STR_MAX_VARIABLE_COUNT 5
#define CMD_STR_MAX_COMMAND_LENGTH 10

/* HEX命令模式 */
#define CMD_HEX_CALLBACK_OK        0  /* 回应成功 */
#define CMD_HEX_CALLBACK_ERROR     1  /* 回应错误 */
#define CMD_HEX_CALLBACK_DATA      2  /* 回应数据 */
#define CMD_HEX_CALLBACK_CHECK     3  /* 校验错误 */

/* 命令相关 */
#define CMD_STR_VARIABLE_PARAMS    0x7F /* 命令可变标志 */
#define CMD_HEX_HEADER_1           0x55
#define CMD_HEX_HEADER_2           0xAA
#define CMD_HEX_FOOTER_1           0xFF
#define CMD_HEX_FOOTER_2           0xFE
#define CMD_HEX_CHECK_ERROR_CMD    0xFF /* 校验失败命令回调 */

#define CMD_HEX_MAX_PAYLOAD         4084
/* 48 KB, up from 40 KB. Every Compile() needs Inst_T[FL_PROG_MAX] (~14 KB,
 * 144 B each) plus CFrame_T[FL_CFRAME_MAX] (~7 KB, ~1.2 KB each), i.e. ~21 KB.
 * A user function call compiles the body from inside CallHandler while the
 * caller's own Compile is still alive, so one nested call needs ~42 KB. The old
 * 40 KB arena ran out - Compile() returned -1 and the call failed with
 * "expression error" on the target only (the host has no arena cap). 52 KB
 * leaves headroom for one nested call plus the dictionary/string traffic the
 * script makes while it runs. */
#define CMD_RUNTIME_ARENA_SIZE      (16 * 1024)
#define CMD_RUNTIME_TIMEOUT_MS      1000

#endif
