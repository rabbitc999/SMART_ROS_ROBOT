#include "cmd.h"

static uint64_t s_CmdArena[CMD_RUNTIME_ARENA_SIZE / sizeof(uint64_t)];
CmdRuntimeStats_T g_CMD_RuntimeStats;

static void CMD_RuntimeHexPacket(void *context, uint8_t port, CmdHexDataPacket_T *packet)
{
    (void)context;
    CMD_HexProcess(port, packet);
}

static void CMD_RuntimeStringLine(void *context, uint8_t port, char *line, uint16_t length)
{
    (void)context;
    CMD_StrProcess(port, line, length);
}

static void CMD_RuntimeIdleByte(void *context, uint8_t port, uint8_t byte)
{
    (void)context;
    CMD_IDLE_Read((UartPort_T)port, byte);
}

static void CMD_RuntimeCrcError(void *context, uint8_t port, uint8_t command, uint32_t calculated, uint32_t received)
{
    (void)context;
    uint8_t data[9] = {0};
    CmdHexDataPacket_T packet = {0};
    packet.commandId = command;
    packet.funcId = CMD_HEX_CALLBACK_ERROR;
    packet.data = data;
    packet.dataLength = sizeof(data);
    CMD_HexWriteInt8(&packet, 0, CMD_HEX_CHECK_ERROR_CMD);
    CMD_HexWriteInt32(&packet, 1, calculated);
    CMD_HexWriteInt32(&packet, 5, received);
    CMD_SendHexData(port, &packet);
}

static uint8_t CMD_RuntimeSend(void *context, uint16_t port, const uint8_t *data, uint16_t length)
{
    (void)context;
    UartBlock_T *block = UART_FindBlockByPort((UartPort_T)port);
    if (block == NULL || !block->TxEnable || FIFO_GetRemain(&block->TxFIFO) < length)
    {
        return 0;
    }
    CMD_SendArray(port, (uint8_t *)data, length);
    return 1;
}

static uint32_t CMD_RuntimeMilliseconds(void *context)
{
    (void)context;
    return HAL_GetTick();
}

void CMD_Init(void)
{
    const CmdRuntimeHooks_T hooks = {
        .hexPacket = CMD_RuntimeHexPacket,
        .stringLine = CMD_RuntimeStringLine,
        .idleByte = CMD_RuntimeIdleByte,
        .crcError = CMD_RuntimeCrcError,
        .send = CMD_RuntimeSend,
        .milliseconds = CMD_RuntimeMilliseconds,
    };
    _Static_assert(CMD_COM_COUNT == COM_COUNT, "Command/UART port count mismatch");
    if (!CMD_RuntimeInit(s_CmdArena, sizeof(s_CmdArena), &hooks))
    {
        Assert_Failed(__FILE__, __LINE__);
        return;
    }
    CMD_IO_Init(CMD_IO_UartSink);
    CMD_HexProcInit();
    CMD_StringProcInit();
    /* 命令控制台只开两个 USB 串口：COM1(USART1/USB1) + COM4(USART3/USB3)，插哪个口都能敲命令。
       不开启 COM2(USART2)：该口接蓝牙模块，留给蓝牙 APP 协议，命令解析器不能吞它的数据；
       不开启 COM3(UART5)：该口接 N10 雷达，460800 连续二进制流同理不进解析器。 */
    g_CMD.receiveMode |= 0x09U;
    CMD_RuntimeGetStats(&g_CMD_RuntimeStats);
}

/* Compatibility entry point; protocol ownership is handled by the C++ runtime. */
uint8_t CMD_ProcessDFA(uint8_t comX, uint8_t *rxData, uint16_t rxDataLength, uint8_t strictMode)
{
    uint8_t result = CMD_RuntimeFeed(comX, rxData, rxDataLength, strictMode);
    CMD_RuntimeGetStats(&g_CMD_RuntimeStats);
    return result;
}

/**
 * @brief  命令模块前台任务
 * @param  无
 * @retval 无
 * @note   必须在主循环中周期调用（建议 10ms 以内一次）：
 *         1) 把串口 RxFIFO 里的数据取出送进命令运行时（解析与回复都在前台执行，
 *            不能放在串口中断里，否则大段回复会把系统卡死在中断上下文）；
 *         2) 处理已开启的 0x04 状态帧周期广播；
 *         3) 清理超过 CMD_RUNTIME_TIMEOUT_MS 仍未收完的半帧；
 *         4) 刷新运行时统计。
 *         不得在中断或接收回调内调用。
 */
void CMD_Task(void)
{
    /* 各串口上次广播时刻；广播间隔由 g_CMD.comBoardCastDeltaTime[口] 决定 */
    static uint32_t s_LastBroadcastMs[CMD_COM_COUNT] = { 0 };
    uint32_t now;
    uint32_t interval;
    uint8_t i;

    /* 1) 接收：中断只把数据放进 FIFO，这里取出并解析 */
    CMD_PortProcess();

    /* 2) 0x04 周期广播：只有置了 comBoardCast 对应位的串口才发 */
    now = HAL_GetTick();
    for (i = 0U; i < (uint8_t)CMD_COM_COUNT; i++)
    {
        if ((g_CMD.comBoardCast & (uint8_t)(0x01U << i)) == 0U)
        {
            s_LastBroadcastMs[i] = now;
            continue;
        }

        interval = g_CMD.comBoardCastDeltaTime[i];
        if (interval == 0U)
        {
            interval = 100U; /* 容错：间隔为 0 时按 100ms 处理，避免刷屏 */
        }

        if ((now - s_LastBroadcastMs[i]) >= interval)
        {
            s_LastBroadcastMs[i] = now;
            CMD_HexShow((uint16_t)i, &(CmdHexDataPacket_T){ .commandId = 0x04U, .funcId = 0x00U });
        }
    }

    /* 3) 超时半帧清理 + 4) 统计刷新 */
    CMD_RuntimePoll();
    CMD_RuntimeGetStats(&g_CMD_RuntimeStats);
}
