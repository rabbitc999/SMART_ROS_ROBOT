#ifndef __CMD_USER_HEX_H
#define __CMD_USER_HEX_H

#include "cmd_hex.h"

#ifdef __cplusplus
extern "C" {
#endif

void CMD_HexProcInit(void);

/* 发送一帧板级状态数据（同时服务 0x03 查询与 0x04 周期广播） */
void CMD_HexShow(uint16_t comX, CmdHexDataPacket_T *packet);

#ifdef __cplusplus
}
#endif

#endif
