#ifndef __CMD_USER_STRING_H
#define __CMD_USER_STRING_H

#include "cmd_string.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief  注册用户自定义字符串命令（业务相关命令集中在此）
 * @param  无
 * @retval 无
 */
void CMD_StringProcInit(void);

#ifdef __cplusplus
}
#endif

#endif
