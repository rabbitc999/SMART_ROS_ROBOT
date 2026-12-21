#ifndef __CMD_HEX_H
#define __CMD_HEX_H

#include "cmd_config.h"
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief HEX 数据包：命令号 + funcId + 数据区 + 64 位时间戳
 */
/* HEX数据包声明 */
typedef struct __CmdHexDataPacket_T
{
    uint8_t commandId;
    uint8_t funcId;
    uint8_t *data;
    uint16_t dataLength;
    uint64_t timestampMs;
} CmdHexDataPacket_T;

/**
 * @brief HEX 命令处理回调类型：收到一帧完整 HEX 包后调用
 */
/* HEX回调函数声明 */
typedef void (*CmdHexCallback_T)(uint16_t comX, CmdHexDataPacket_T *packet);

/**
 * @brief HEX 命令表节点：命令号到处理回调的映射项
 */
typedef struct __CmdHexNode_T
{
    uint8_t commandId;
    CmdHexCallback_T callback;
} CmdHexNode_T;

/**
 * @brief HEX 命令分发表：命令节点数组 + 未找到回调
 */
typedef struct __CmdHexTable_T
{
    const CmdHexNode_T *table;
    CmdHexCallback_T notFoundCallback;
    uint16_t count;
} CmdHexTable_T;

extern CmdHexTable_T g_CMDHexTable;

/**
 * @brief  按 HEX 协议组帧并发送一个数据包
 * @param  comX: 串口号
 * @param  packet: 待发送数据包
 * @retval 无
 */
void CMD_SendHexData(uint16_t comX, CmdHexDataPacket_T *packet);
/**
 * @brief  在命令分发表中查找并执行数据包对应的处理函数
 * @param  comX: 串口号
 * @param  packet: 已解析数据包
 * @retval 无
 */
void CMD_HexProcess(uint16_t comX, CmdHexDataPacket_T *packet);
/**
 * @brief  回一帧成功应答（funcId = OK）
 * @param  comX: 串口号
 * @param  commandId: 被应答的命令号
 * @retval 无
 */
void CMD_HexTransmitOk(uint16_t comX, uint8_t commandId);
/**
 * @brief  回一帧错误应答（funcId = ERROR，携带错误码）
 * @param  comX: 串口号
 * @param  commandId: 被应答的命令号
 * @param  errorCode: 错误码
 * @retval 无
 */
void CMD_HexTransmitError(uint16_t comX, uint8_t commandId, uint8_t errorCode);
/**
 * @brief  回一帧带数据区的数据应答（funcId = DATA）
 * @param  comX: 串口号
 * @param  packet: 含数据区的应答包
 * @retval 无
 */
void CMD_HexTransmitData(uint16_t comX, CmdHexDataPacket_T *packet);
/**
 * @brief  计算数据区的 CRC32 校验值
 * @param  data: 数据首地址
 * @param  len: 字节数
 * @retval CRC32 校验值
 */
uint32_t CMD_CalcCRC32(const uint8_t *data, size_t len);

/**
 * @brief  设置命令号未命中分发表时的回调
 * @param  callback: 回调函数
 * @retval 无
 */
void CMD_HexSetNotFoundCallback(CmdHexCallback_T callback);

/**
 * @brief 按字节偏移从数据包数据区解析数值（按小端序）
 */
/* 从数据包中读取特定偏移的数据 */
/**
 * @brief  从数据区偏移处读取 double
 * @param  packet: 数据包
 * @param  offset: 字节偏移
 * @retval 解析出的数值；越界返回 0
 */
double CMD_HexReadDouble(const CmdHexDataPacket_T *packet, uint16_t offset);
/**
 * @brief  从数据区偏移处读取 float
 * @param  packet: 数据包
 * @param  offset: 字节偏移
 * @retval 解析出的数值；越界返回 0
 */
float CMD_HexReadFloat(const CmdHexDataPacket_T *packet, uint16_t offset);
/**
 * @brief  从数据区偏移处读取 int32
 * @param  packet: 数据包
 * @param  offset: 字节偏移
 * @retval 解析出的数值；越界返回 0
 */
int32_t CMD_HexReadInt32(const CmdHexDataPacket_T *packet, uint16_t offset);
/**
 * @brief  从数据区偏移处读取 uint32
 * @param  packet: 数据包
 * @param  offset: 字节偏移
 * @retval 解析出的数值；越界返回 0
 */
uint32_t CMD_HexReadUint32(const CmdHexDataPacket_T *packet, uint16_t offset);
/**
 * @brief  从数据区偏移处读取 int16
 * @param  packet: 数据包
 * @param  offset: 字节偏移
 * @retval 解析出的数值；越界返回 0
 */
int16_t CMD_HexReadInt16(const CmdHexDataPacket_T *packet, uint16_t offset);
/**
 * @brief  从数据区偏移处读取 uint16
 * @param  packet: 数据包
 * @param  offset: 字节偏移
 * @retval 解析出的数值；越界返回 0
 */
uint16_t CMD_HexReadUint16(const CmdHexDataPacket_T *packet, uint16_t offset);
/**
 * @brief  从数据区偏移处读取 int8
 * @param  packet: 数据包
 * @param  offset: 字节偏移
 * @retval 解析出的数值；越界返回 0
 */
int8_t CMD_HexReadInt8(const CmdHexDataPacket_T *packet, uint16_t offset);
/**
 * @brief  从数据区偏移处读取 uint8
 * @param  packet: 数据包
 * @param  offset: 字节偏移
 * @retval 解析出的数值；越界返回 0
 */
uint8_t CMD_HexReadUint8(const CmdHexDataPacket_T *packet, uint16_t offset);

/**
 * @brief 按字节偏移向数据包数据区写入数值（按小端序）
 */
/* 向数据包写入特定偏移的数据 */
/**
 * @brief  向数据区偏移处写入 double
 * @param  packet: 数据包
 * @param  offset: 字节偏移
 * @param  value: 待写入数值
 * @retval 无
 * @note   越界写入被忽略。
 */
void CMD_HexWriteDouble(CmdHexDataPacket_T *packet, uint16_t offset, double value);
/**
 * @brief  向数据区偏移处写入 float
 * @param  packet: 数据包
 * @param  offset: 字节偏移
 * @param  value: 待写入数值
 * @retval 无
 */
void CMD_HexWriteFloat(CmdHexDataPacket_T *packet, uint16_t offset, float value);
/**
 * @brief  向数据区偏移处写入 int32
 * @param  packet: 数据包
 * @param  offset: 字节偏移
 * @param  value: 待写入数值
 * @retval 无
 */
void CMD_HexWriteInt32(CmdHexDataPacket_T *packet, uint16_t offset, int32_t value);
/**
 * @brief  向数据区偏移处写入 uint32
 * @param  packet: 数据包
 * @param  offset: 字节偏移
 * @param  value: 待写入数值
 * @retval 无
 */
void CMD_HexWriteUint32(CmdHexDataPacket_T *packet, uint16_t offset, uint32_t value);
/**
 * @brief  向数据区偏移处写入 int16
 * @param  packet: 数据包
 * @param  offset: 字节偏移
 * @param  value: 待写入数值
 * @retval 无
 */
void CMD_HexWriteInt16(CmdHexDataPacket_T *packet, uint16_t offset, int16_t value);
/**
 * @brief  向数据区偏移处写入 uint16
 * @param  packet: 数据包
 * @param  offset: 字节偏移
 * @param  value: 待写入数值
 * @retval 无
 */
void CMD_HexWriteUint16(CmdHexDataPacket_T *packet, uint16_t offset, uint16_t value);
/**
 * @brief  向数据区偏移处写入 int8
 * @param  packet: 数据包
 * @param  offset: 字节偏移
 * @param  value: 待写入数值
 * @retval 无
 */
void CMD_HexWriteInt8(CmdHexDataPacket_T *packet, uint16_t offset, int8_t value);
/**
 * @brief  向数据区偏移处写入 uint8
 * @param  packet: 数据包
 * @param  offset: 字节偏移
 * @param  value: 待写入数值
 * @retval 无
 */
void CMD_HexWriteUint8(CmdHexDataPacket_T *packet, uint16_t offset, uint8_t value);

#ifdef __cplusplus
}
#endif

#endif
