#ifndef __CMD_RUNTIME_H
#define __CMD_RUNTIME_H

#include "cmd_hex.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 端口解析协议选择：自动识别 / 强制 HEX / 强制字符串 / 关闭
 */
typedef enum
{
    CMD_PROTOCOL_AUTO,
    CMD_PROTOCOL_HEX,
    CMD_PROTOCOL_STRING,
    CMD_PROTOCOL_DISABLED
} CmdProtocol_T;

/**
 * @brief 运行时回调集合：由宿主层装配，把底层收发能力注入协议运行时
 */
typedef struct
{
    void *context;
    void (*hexPacket)(void *, uint8_t, CmdHexDataPacket_T *);
    void (*stringLine)(void *, uint8_t, char *, uint16_t);
    void (*idleByte)(void *, uint8_t, uint8_t);
    void (*crcError)(void *, uint8_t, uint8_t, uint32_t, uint32_t);
    /* Must synchronously copy all bytes, or reject without sending any. */
    uint8_t (*send)(void *, uint16_t, const uint8_t *, uint16_t);
    uint32_t (*milliseconds)(void *);
} CmdRuntimeHooks_T;

/**
 * @brief 运行时统计快照：内存池用量、帧数与各类拒绝/错误计数
 */
typedef struct
{
    uint32_t capacity, usedBytes, peakBytes, liveBlocks;
    uint32_t allocationFailures, invalidFrees;
    uint32_t hexFrames, stringLines, crcErrors, stringOverflows;
    uint32_t timeouts, reentryRejected, transmitRejected;
} CmdRuntimeStats_T;

/* Foreground cooperative task only. Reset/init must not run inside callbacks. */
/**
 * @brief  用给定内存池与回调初始化协议运行时
 * @param  arena: 内存池首地址
 * @param  bytes: 池字节数
 * @param  hooks: 回调集合
 * @retval 1 成功；0 失败
 */
uint8_t CMD_RuntimeInit(void *arena, size_t bytes, const CmdRuntimeHooks_T *hooks);
/**
 * @brief  反初始化协议运行时
 * @param  无
 * @retval 无
 */
void CMD_RuntimeDeinit(void);
/**
 * @brief  轮询运行时：清理超时半帧并刷新内部状态
 * @param  无
 * @retval 无
 */
void CMD_RuntimePoll(void);
/**
 * @brief  把一段接收数据喂给指定端口的协议解析器
 * @param  port: 端口号
 * @param  data: 数据首地址
 * @param  bytes: 字节数
 * @param  strict: 严格模式标志
 * @retval 处理结果
 */
uint8_t CMD_RuntimeFeed(uint8_t port, const uint8_t *data, size_t bytes, uint8_t strict);
/**
 * @brief  设置指定端口的解析协议
 * @param  port: 端口号
 * @param  protocol: 协议枚举
 * @retval 1 成功；0 失败
 */
uint8_t CMD_RuntimeSetProtocol(uint8_t port, CmdProtocol_T protocol);
/**
 * @brief  复位指定端口的解析状态机
 * @param  port: 端口号
 * @retval 无
 */
void CMD_RuntimeResetPort(uint8_t port);
/**
 * @brief  通过运行时发送一帧 HEX（内部统一加时间戳并同步拷贝字节）
 * @param  port: 端口号
 * @param  packet: 数据包
 * @param  timestampMs: 时间戳（毫秒）
 * @retval 1 已发出；0 端口/空间不可用
 */
uint8_t CMD_RuntimeSendHex(uint16_t port, const CmdHexDataPacket_T *packet, uint64_t timestampMs);
/**
 * @brief  读取运行时统计快照
 * @param  stats: 输出统计结构
 * @retval 无
 */
void CMD_RuntimeGetStats(CmdRuntimeStats_T *stats);

/* C++ runtime 协议解析器共享的 TLSF 内存池。CMD_RuntimeInit 之前返回 NULL。
 * Felis 引擎经 FL_MemUsePool() 注册该池，使脚本内存按需动态分配，
 * 不再预留专用静态池。仅限前台任务上下文调用（与其他 runtime 接口一致）。 */
/**
 * @brief  取得协议运行时共享的 TLSF 内存池句柄，供 Felis 引擎注册
 * @retval 池指针；CMD_RuntimeInit 之前返回 NULL
 * @note   仅限前台任务上下文调用。
 */
void *CMD_RuntimeGetPool(void);

#ifdef __cplusplus
}
#endif

#endif
