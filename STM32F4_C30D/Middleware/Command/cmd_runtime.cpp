#include "cmd_runtime.h"
#include "cmd_hex_parser.hpp"
#include "cmd_string_parser.hpp"
#include "../Allocator/pool.h"
#include <string.h>
#include "cmd_io.h"   /* CMD_PrintErr / CMD_IO_Flush：超长行提示 */

/* No STL, exceptions, RTTI, global new, or runtime static constructors. */
namespace
{
struct Channel
{
    Command::HexParser hex;
    Command::StringParser text;
    CmdProtocol_T protocol;
    uint8_t owner;
    uint32_t lastByteMs;
};

class Runtime
{
public:
    MemoryPool pool;
    CmdRuntimeHooks_T hooks;
    CmdRuntimeStats_T stats;
    Channel channels[CMD_COM_COUNT];
    bool initialized, feeding;

    /**
     * @brief  内存池分配回调，供命令解析器申请缓冲区
     * @param  context Runtime 实例指针
     * @param  bytes 需分配的字节数
     * @retval 分配到的内存指针；失败返回 nullptr 并累计分配失败次数
     */
    static void *allocate(void *context, size_t bytes)
    {
        Runtime *self = static_cast<Runtime *>(context);
        void *result = memoryPoolAllocate(&self->pool, bytes, 8);
        if (result == nullptr) ++self->stats.allocationFailures;
        return result;
    }

    /**
     * @brief  内存池释放回调，供命令解析器归还缓冲区
     * @param  context Runtime 实例指针
     * @param  pointer 待释放的内存指针
     * @retval 无
     */
    static void release(void *context, void *pointer)
    {
        Runtime *self = static_cast<Runtime *>(context);
        if (!memoryPoolRelease(&self->pool, pointer)) ++self->stats.invalidFrees;
    }

    /**
     * @brief  HEX 帧解析成功回调，累计帧数并转发给上层钩子
     * @param  context Runtime 实例指针
     * @param  port 来源端口号
     * @param  packet 解析出的 HEX 数据包
     * @retval 无
     */
    static void hexPacket(void *context, uint8_t port, CmdHexDataPacket_T *packet)
    {
        Runtime *self = static_cast<Runtime *>(context);
        ++self->stats.hexFrames;
        if (self->hooks.hexPacket != nullptr)
            self->hooks.hexPacket(self->hooks.context, port, packet);
    }

    /**
     * @brief  字符串行解析成功回调，累计行数并转发给上层钩子
     * @param  context Runtime 实例指针
     * @param  port 来源端口号
     * @param  line 解析出的字符串行
     * @param  length 字符串长度
     * @retval 无
     */
    static void stringLine(void *context, uint8_t port, char *line, uint16_t length)
    {
        Runtime *self = static_cast<Runtime *>(context);
        ++self->stats.stringLines;
        if (self->hooks.stringLine != nullptr)
            self->hooks.stringLine(self->hooks.context, port, line, length);
    }

    /**
     * @brief  CRC 校验错误回调，累计错误数并转发给上层钩子
     * @param  context Runtime 实例指针
     * @param  port 来源端口号
     * @param  command 命令字
     * @param  expected 期望 CRC 值
     * @param  received 实际收到的 CRC 值
     * @retval 无
     */
    static void crcError(void *context, uint8_t port, uint8_t command, uint32_t expected, uint32_t received)
    {
        Runtime *self = static_cast<Runtime *>(context);
        ++self->stats.crcErrors;
        if (self->hooks.crcError != nullptr)
            self->hooks.crcError(self->hooks.context, port, command, expected, received);
    }

    /**
     * @brief  字符串接收缓冲溢出回调：累计溢出次数并向端口回错误信息
     * @note   超长行会静默丢弃，必须显式回错以便排查（实测 349 字节即溢出）。
     * @param  context Runtime 实例指针
     * @param  port 来源端口号
     * @retval 无
     */
    static void overflow(void *context, uint8_t port)
    {
        Runtime *self = static_cast<Runtime *>(context);

        ++self->stats.stringOverflows;

        /* 原来这里只加一个统计计数，用户侧完全看不到 —— 症状是"长脚本发过去
         * 没反应"，很容易被误判成语法错或引擎卡死。
         *
         * 实测边界：249 字节的脚本正常执行，349 字节就静默丢弃。
         * 这里必须明确回错，否则排查成本极高。 */
        CMD_PrintErr(port, "line too long (max %u bytes)\r\n",
                     (unsigned)(CMD_STR_BUFFER_SIZE - 1U));
        CMD_IO_Flush(port);
    }

    /**
     * @brief  复位单个端口的解析状态与归属标记
     * @param  port 端口号
     * @retval 无
     */
    void reset(uint8_t port)
    {
        channels[port].hex.reset();
        channels[port].text.reset();
        channels[port].owner = 0;
    }

    /**
     * @brief  反初始化运行时，复位所有端口解析状态
     * @note   仅当已初始化时才执行复位。
     * @retval 无
     */
    void deinit()
    {
        if (initialized)
            for (uint8_t port = 0; port < CMD_COM_COUNT; ++port) reset(port);
        initialized = false;
    }

    /**
     * @brief  初始化运行时：内存池、钩子与各端口解析器
     * @param  arena 供内存池使用的内存块
     * @param  bytes 内存块字节数
     * @param  output 输出钩子集合，不可为空
     * @retval 1 初始化成功；0 参数非法或正在馈入数据
     */
    uint8_t init(void *arena, size_t bytes, const CmdRuntimeHooks_T *output)
    {
        if (feeding) return 0;
        deinit();
        memset(&stats, 0, sizeof(stats));
        if (output == nullptr || !memoryPoolInit(&pool, arena, bytes)) return 0;
        hooks = *output;
        Command::Allocator allocator = {this, allocate, release};
        Command::HexSink hexSink = {this, hexPacket, crcError};
        Command::StringSink stringSink = {this, stringLine, overflow};
        for (uint8_t port = 0; port < CMD_COM_COUNT; ++port)
        {
            Channel &channel = channels[port];
            channel.hex.init(allocator, hexSink, port);
            channel.text.init(allocator, stringSink, port, CMD_STR_BUFFER_SIZE);
            channel.protocol = CMD_PROTOCOL_AUTO;
            channel.owner = 0;
            channel.lastByteMs = 0;
        }
        initialized = true;
        return 1;
    }

    /* First byte of a text-protocol line. '$' must be accepted: every variable
     * reference and therefore every assignment ("$x := 5") starts the line
     * with it. Dropping it made the line arrive without its leading '$', which
     * surfaced as "unknown command: x" - with no hint about where the '$' went.
     * Accepting it here is enough on its own; no client-side prefix needed. */
    /**
     * @brief  判断字节是否为字符串命令的合法起始字符（字母或下划线）
     * @param  byte 待判断字节
     * @retval 1 是起始字符；0 否
     */
    static bool textStart(uint8_t byte)
    {
        return (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') ||
               byte == '_' || byte == '$';
    }

    /**
     * @brief  向指定端口馈入接收字节，按协议解析 HEX 或字符串命令
     * @note   支持自动协议识别、超时复位与重入保护；返回是否解析出完整 HEX 帧。
     * @param  port 端口号
     * @param  data 数据缓冲区
     * @param  bytes 数据字节数
     * @param  strict 是否启用严格解析
     * @retval 1 本次馈入产生至少一帧 HEX；0 其他情况
     */
    uint8_t feed(uint8_t port, const uint8_t *data, size_t bytes, bool strict)
    {
        if (!initialized || port >= CMD_COM_COUNT || data == nullptr || bytes == 0) return 0;
        if (feeding)
        {
            ++stats.reentryRejected;
            return 0;
        }
        Channel &channel = channels[port];
        if (channel.protocol == CMD_PROTOCOL_DISABLED) return 0;
        feeding = true;
        const uint32_t now = hooks.milliseconds != nullptr ? hooks.milliseconds(hooks.context) : 0;
        if ((channel.hex.active() || channel.text.active()) && hooks.milliseconds != nullptr &&
            uint32_t(now - channel.lastByteMs) >= CMD_RUNTIME_TIMEOUT_MS)
        {
            reset(port);
            ++stats.timeouts;
        }
        channel.lastByteMs = now;
        const uint32_t before = stats.hexFrames;
        for (size_t index = 0; index < bytes; ++index)
        {
            const uint8_t byte = data[index];
            if (channel.protocol == CMD_PROTOCOL_HEX)
                channel.hex.feed(byte, strict);
            else if (channel.protocol == CMD_PROTOCOL_STRING)
                channel.text.feed(byte);
            else
            {
                if (channel.owner == 0)
                {
                    if (byte == 0x55) channel.owner = 1;
                    else if (textStart(byte)) channel.owner = 2;
                    else
                    {
                        if (hooks.idleByte != nullptr) hooks.idleByte(hooks.context, port, byte);
                        continue;
                    }
                }
                /* ASCII 'U' is also the first HEX header byte. Replay a non-HEX prefix to text. */
                if (channel.owner == 1 && channel.hex.awaitingHeader() && byte != 0x55 && byte != 0xAA)
                {
                    channel.hex.reset();
                    channel.owner = 2;
                    channel.text.feed('U');
                }
                if (channel.owner == 1)
                {
                    channel.hex.feed(byte, strict);
                    if (!channel.hex.active()) channel.owner = 0;
                }
                else
                {
                    channel.text.feed(byte);
                    if (!channel.text.active()) channel.owner = 0;
                }
            }
        }
        feeding = false;
        return stats.hexFrames != before;
    }

    /**
     * @brief  构造并发送一帧 HEX 数据包（含帧头、时间戳、CRC 与帧尾）
     * @param  port 目标端口号
     * @param  packet 待发送数据包
     * @param  timestamp 时间戳（毫秒）
     * @retval 1 发送被底层接受；0 参数非法、内存不足或被拒
     */
    uint8_t send(uint16_t port, const CmdHexDataPacket_T *packet, uint64_t timestamp)
    {
        if (!initialized || port >= CMD_COM_COUNT || packet == nullptr ||
            packet->dataLength > CMD_HEX_MAX_PAYLOAD ||
            (packet->dataLength != 0 && packet->data == nullptr) || hooks.send == nullptr)
        {
            ++stats.transmitRejected;
            return 0;
        }
        const uint16_t length = packet->dataLength, bytes = length + 20;
        uint8_t *frame = static_cast<uint8_t *>(allocate(this, bytes));
        if (frame == nullptr)
        {
            ++stats.transmitRejected;
            return 0;
        }
        frame[0] = 0x55;
        frame[1] = 0xAA;
        frame[2] = packet->commandId;
        frame[3] = packet->funcId;
        frame[4] = length >> 8;
        frame[5] = length;
        for (unsigned i = 0; i < 8; ++i) frame[6 + i] = timestamp >> (56 - 8 * i);
        if (length != 0) memcpy(frame + 14, packet->data, length);
        const uint32_t crc = Command::HexParser::crc32(frame + 2, length + 12);
        for (unsigned i = 0; i < 4; ++i) frame[14 + length + i] = crc >> (24 - 8 * i);
        frame[18 + length] = 0xFF;
        frame[19 + length] = 0xFE;
        const uint8_t accepted = hooks.send(hooks.context, port, frame, bytes);
        release(this, frame);
        if (!accepted) ++stats.transmitRejected;
        return accepted;
    }
};

Runtime runtime;
}

extern "C"
{
/**
 * @brief  初始化命令运行时（对外 API）
 * @param  arena 供内存池使用的内存块
 * @param  bytes 内存块字节数
 * @param  hooks 输出钩子集合
 * @retval 1 成功；0 失败
 */
uint8_t CMD_RuntimeInit(void *arena, size_t bytes, const CmdRuntimeHooks_T *hooks)
{
    return runtime.init(arena, bytes, hooks);
}

/**
 * @brief  反初始化命令运行时（对外 API）
 * @note   正在馈入数据时跳过，避免破坏解析状态。
 * @retval 无
 */
void CMD_RuntimeDeinit(void)
{
    if (!runtime.feeding) runtime.deinit();
}

/**
 * @brief  轮询各端口，复位超时未完成的解析会话（对外 API）
 * @retval 无
 */
void CMD_RuntimePoll(void)
{
    if (!runtime.initialized || runtime.feeding || runtime.hooks.milliseconds == nullptr) return;
    const uint32_t now = runtime.hooks.milliseconds(runtime.hooks.context);
    for (uint8_t port = 0; port < CMD_COM_COUNT; ++port)
    {
        Channel &channel = runtime.channels[port];
        if ((channel.hex.active() || channel.text.active()) &&
            uint32_t(now - channel.lastByteMs) >= CMD_RUNTIME_TIMEOUT_MS)
        {
            runtime.reset(port);
            ++runtime.stats.timeouts;
        }
    }
}

/**
 * @brief  向端口馈入接收字节（对外 API）
 * @param  port 端口号
 * @param  data 数据缓冲区
 * @param  bytes 数据字节数
 * @param  strict 是否严格解析（非 0 为真）
 * @retval 1 产生完整 HEX 帧；0 其他
 */
uint8_t CMD_RuntimeFeed(uint8_t port, const uint8_t *data, size_t bytes, uint8_t strict)
{
    return runtime.feed(port, data, bytes, strict != 0);
}

/**
 * @brief  设置端口使用的解析协议（对外 API）
 * @param  port 端口号
 * @param  protocol 协议类型
 * @retval 1 成功；0 参数非法或正在馈入数据
 */
uint8_t CMD_RuntimeSetProtocol(uint8_t port, CmdProtocol_T protocol)
{
    if (!runtime.initialized || runtime.feeding || port >= CMD_COM_COUNT ||
        protocol < CMD_PROTOCOL_AUTO || protocol > CMD_PROTOCOL_DISABLED) return 0;
    runtime.reset(port);
    runtime.channels[port].protocol = protocol;
    return 1;
}

/**
 * @brief  复位指定端口的解析状态（对外 API）
 * @param  port 端口号
 * @retval 无
 */
void CMD_RuntimeResetPort(uint8_t port)
{
    if (runtime.initialized && !runtime.feeding && port < CMD_COM_COUNT) runtime.reset(port);
}

/**
 * @brief  发送 HEX 数据包（对外 API）
 * @param  port 目标端口号
 * @param  packet 待发送数据包
 * @param  timestampMs 时间戳（毫秒）
 * @retval 1 成功；0 失败
 */
uint8_t CMD_RuntimeSendHex(uint16_t port, const CmdHexDataPacket_T *packet, uint64_t timestampMs)
{
    return runtime.send(port, packet, timestampMs);
}

/**
 * @brief  获取 runtime 共享 TLSF 内存池
 * @param  无
 * @retval 池指针；CMD_RuntimeInit 之前返回 NULL
 * @note   供 Felis 引擎经 FL_MemUsePool() 注册，脚本内存按需动态分配
 */
void *CMD_RuntimeGetPool(void)
{
    return runtime.initialized ? static_cast<void *>(&runtime.pool) : nullptr;
}

/**
 * @brief  读取运行时统计信息（对外 API）
 * @param  stats 输出统计结构
 * @retval 无
 */
void CMD_RuntimeGetStats(CmdRuntimeStats_T *stats)
{
    if (stats == nullptr) return;
    *stats = runtime.stats;
    stats->capacity = static_cast<uint32_t>(runtime.pool.capacity);
    stats->usedBytes = static_cast<uint32_t>(runtime.pool.stats.liveBytes);
    stats->peakBytes = static_cast<uint32_t>(runtime.pool.stats.peakBytes);
    stats->liveBlocks = static_cast<uint32_t>(runtime.pool.stats.liveBlocks);
}
}
