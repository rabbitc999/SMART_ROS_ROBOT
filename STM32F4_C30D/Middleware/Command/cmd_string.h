#ifndef __CMD_STRING_H
#define __CMD_STRING_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdint.h>
#include <math.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 字符串命令变量类型：数值或字符串
 */
/**
 * @brief 字符串命令变量类型：数值或字符串
 */
/* 变量类型 */
typedef enum __CmdStringVarType_T
{
    CMD_STR_VAR_NUMBER,
    CMD_STR_VAR_STRING
} CmdStringVarType_T;

/**
 * @brief 字符串命令变量：数值与字符串的联合表示
 */
/**
 * @brief 字符串命令变量：数值与字符串的联合表示
 */
/* 变量结构 */
typedef struct __CmdStringVar_T
{
    char *string;
    volatile float floatNumber;
    volatile int32_t intNumber;
    volatile uint32_t unsignedNumber;
    CmdStringVarType_T type;
} CmdStringVar_T;

/**
 * @brief 解析后的参数列表：变量数组 + 个数
 */
/**
 * @brief 解析后的参数列表：变量数组 + 个数
 */
/* 变量数据包 */
typedef struct __CmdStringDataPacket_T
{
    CmdStringVar_T *varList;
    uint16_t count;
} CmdStringDataPacket_T;

/**
 * @brief 字符串命令处理函数类型：接收参数包，返回处理码
 */
/**
 * @brief 字符串命令处理函数类型：接收参数包，返回处理码
 */
/* 命令函数类型 */
typedef uint16_t (*CmdStringFunc_T)(uint8_t comX, CmdStringDataPacket_T *packet);

/**
 * @brief 未找到命令时的回调类型：拿到命令名与参数包
 */
/**
 * @brief 未找到命令时的回调类型：拿到命令名与参数包
 */
/* 命令未找到回调函数指针类型 */
typedef uint16_t (*CmdStringNotFoundCallback_T)(uint8_t comX, const char *commandName, CmdStringDataPacket_T *packet);

/**
 * @brief 命令注册表操作：注册/清空/执行/设置未找到回调
 */
/**
 * @brief 命令注册表操作：注册/清空/执行/设置未找到回调
 */
/* 命令注册函数 */
/**
 * @brief  注册一条字符串命令
 * @param  command: 命令名
 * @param  func: 处理函数
 * @param  parameterCount: 期望参数个数
 * @param  helpString: 帮助文本
 * @retval 0 成功；负数见错误码
 */
/**
 * @brief  注册一条字符串命令
 * @param  command: 命令名
 * @param  func: 处理函数
 * @param  parameterCount: 期望参数个数
 * @param  helpString: 帮助文本
 * @retval 0 成功；负数见错误码
 */
int8_t CMD_StrAdd(const char *command, CmdStringFunc_T func, uint8_t parameterCount, const char *helpString);
/**
 * @brief  清空命令注册表
 * @param  无
 * @retval 无
 */
/**
 * @brief  清空命令注册表
 * @param  无
 * @retval 无
 */
void CMD_StrClearUp(void);
/**
 * @brief  解析并执行一行字符串命令
 * @param  comX: 串口号
 * @param  str: 命令行文本
 * @param  len: 字节数
 * @retval 无
 */
/**
 * @brief  解析并执行一行字符串命令
 * @param  comX: 串口号
 * @param  str: 命令行文本
 * @param  len: 字节数
 * @retval 无
 */
void CMD_StrProcess(uint8_t comX, char *str, uint16_t len);
/**
 * @brief  设置命令未找到时的回调
 * @param  callback: 回调函数
 * @retval 无
 */
/**
 * @brief  设置命令未找到时的回调
 * @param  callback: 回调函数
 * @retval 无
 */
void CMD_StrSetNotFoundCallback(CmdStringNotFoundCallback_T callback);

/**
 * @brief 字符串命令子系统初始化入口
 */
/**
 * @brief 字符串命令子系统初始化入口
 */
/* 初始化函数 */
/**
 * @brief  初始化字符串命令子系统（含基础命令与用户命令）
 * @param  无
 * @retval 无
 */
/**
 * @brief  初始化字符串命令子系统（含基础命令与用户命令）
 * @param  无
 * @retval 无
 */
void CMD_StrInit(void);
/**
 * @brief  注册内置基础字符串命令
 * @param  无
 * @retval 无
 */
/**
 * @brief  注册内置基础字符串命令
 * @param  无
 * @retval 无
 */
void CMD_StrBaseInit(void);

/**
 * @brief DFA 兼容工具函数
 */
/**
 * @brief DFA 兼容工具函数
 */
/* 工具函数 */
/**
 * @brief  DFA 兼容入口：把接收缓冲当作字符串命令解析
 * @param  comX: 串口号
 * @param  rxData: 接收数据首地址
 * @param  rxDataLength: 字节数
 * @retval 无
 */
/**
 * @brief  DFA 兼容入口：把接收缓冲当作字符串命令解析
 * @param  comX: 串口号
 * @param  rxData: 接收数据首地址
 * @param  rxDataLength: 字节数
 * @retval 无
 */
void CMD_StrReadDfa(uint8_t comX, uint8_t *rxData, uint16_t rxDataLength);

#ifdef __cplusplus
}
#endif

#endif
