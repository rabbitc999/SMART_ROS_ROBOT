#include "cmd.h"
#include <string.h>   /* memcpy：命令行队列深拷贝 */
#include "cmd_io.h"   /* CMD_PrintErr / CMD_IO_Flush：队列满时立即回错误 */

static uint64_t s_CmdArena[CMD_RUNTIME_ARENA_SIZE / sizeof(uint64_t)];
CmdRuntimeStats_T g_CMD_RuntimeStats;

/**
 * @brief  HEX 运行时回调：把解析好的 HEX 数据包转交给命令处理层
 * @param  context: 运行时上下文（本模块未使用）
 * @param  port: 串口号，标识数据包来源
 * @param  packet: 已解析的 HEX 数据包（含命令号、funcId、数据区）
 * @retval 无
 */
static void CMD_RuntimeHexPacket(void *context, uint8_t port, CmdHexDataPacket_T *packet)
{
    (void)context;
    CMD_HexProcess(port, packet);
}

/*
 * 命令行队列：把"收包"和"执行"解耦。
 *
 * 改之前的写法是 CMD_StrProcess(port, line, length) 直接内联，
 * 于是 FL_Input() 不返回，Cmd_Task 就出不来 —— 脚本里写 while(1)
 * 会把整个主循环连同 UI、按键、IMU 一起锁死。
 *
 * 现在 CMD_Task 只负责把整行投递进队列（微秒级返回），
 * 真正的执行放到 run_tasks.c 的 Felis_Task 里。
 *
 * 八个槽位 × 256 字节 = 2 KiB。RAM 余量还有 68 KiB，这点开销换来的
 * 是"连续贴 8 条命令不会丢"。实测 4 槽时连发 12 条会拒掉 9 条，
 * 对脚本批量下发（ROS 侧一次灌多条）不够用。
 */
#define CMD_LINE_QUEUE_SIZE 8U

static CmdLineItem_T     s_LineQueue[CMD_LINE_QUEUE_SIZE];
static volatile uint16_t s_LineHead;   /* 消费者下标（Felis_Task） */
static volatile uint16_t s_LineTail;   /* 生产者下标（CMD_Task） */

/**
 * @brief  字符串运行时回调：把一行命令投递进执行队列而不立即执行
 * @param  context: 运行时上下文（本模块未使用）
 * @param  port: 串口号，标识命令行来源
 * @param  line: 命令行文本（不含结尾换行）
 * @param  length: line 的有效字节数
 * @retval 无
 * @note   队列满时回 busy 并立即 Flush；深拷贝见 CMD_LineQueuePush。
 */
static void CMD_RuntimeStringLine(void *context, uint8_t port, char *line, uint16_t length)
{
    (void)context;

    /* 只入队，不执行 */
    if (CMD_LineQueuePush(port, line, length) != 0U)
    {
        /* 队列满说明前面的命令还在跑。丢这一条并明确回错误，
         * 不要静默丢弃 —— 用户会以为命令生效了。
         *
         * 这里必须紧跟一次 CMD_IO_Flush()：CMD_PrintErr 只把文本写进
         * 缓冲，而 CMD_StrProcess() 每次开头都调 CMD_IO_Begin() 清空缓冲。
         * 不立刻送出去的话，这条 "busy" 会被下一条命令的 Begin 直接抹掉，
         * 实测表现为"丢了一大半命令却一条 busy 都没有"。
         *
         * 这里的 printf+flush 是同步的，但只有几个字节，
         * 不会把 Cmd_Task 拖慢到影响 10 ms 节拍。 */
        CMD_PrintErr(port, "busy: previous command still running\r\n");
        CMD_IO_Flush(port);
    }
}

/**
 * @brief  把一行命令深拷贝后压入执行队列（生产者：Cmd_Task）
 * @param  port: 串口号，随命令一起保存以便回显到正确端口
 * @param  line: 命令行文本首地址
 * @param  length: 文本字节数，必须小于 CMD_STR_BUFFER_SIZE
 * @retval 0 入队成功；1 参数为空 / 队列已满 / 命令行过长
 * @note   必须深拷贝：line 指向运行时临时行缓冲，下次收包即被覆盖。
 */
uint8_t CMD_LineQueuePush(uint8_t port, const char *line, uint16_t length)
{
    uint16_t nextTail;
    CmdLineItem_T *slot;

    if (line == NULL) { return 1U; }

    nextTail = (uint16_t)((s_LineTail + 1U) % CMD_LINE_QUEUE_SIZE);
    if (nextTail == s_LineHead)
    {
        return 1U;   /* 满 */
    }

    slot = &s_LineQueue[s_LineTail];

    /* 必须深拷贝：line 指向 cmd_runtime 的临时行缓冲，
     * 下次收包就被覆盖了。只存指针是本类改造最常见的 bug。 */
    /* 超长命令：截断后执行的是一段残缺脚本，比直接拒绝更糟 ——
     * 用户看到的是"没反应"或者莫名其妙的结果。这里明确报错并丢弃。
     * 实测边界：249 字节的正常脚本能跑，349 字节就静默失败。 */
    if (length >= (uint16_t)CMD_STR_BUFFER_SIZE)
    {
        CMD_PrintErr(port, "line too long (%u > %u)\r\n",
                     (unsigned)length, (unsigned)(CMD_STR_BUFFER_SIZE - 1U));
        CMD_IO_Flush(port);
        return 1U;
    }
    memcpy(slot->line, line, length);
    slot->line[length] = '\0';
    slot->length = length;
    slot->port   = port;

    s_LineTail = nextTail;
    return 0U;
}

/**
 * @brief  查询执行队列中是否有待处理的命令行
 * @param  无
 * @retval 1 队列非空；0 队列为空
 */
uint8_t CMD_LinePending(void)
{
    return (s_LineHead != s_LineTail) ? 1U : 0U;
}

/**
 * @brief  从执行队列取出一条命令行（消费者：Felis_Task）
 * @param  out: 输出缓冲，整条 CmdLineItem_T 被拷入
 * @retval 1 取出成功；0 参数为空或队列空
 * @note   消费者与生产者处于同一任务上下文、不并发，下标无需临界区。
 */
uint8_t CMD_LinePop(CmdLineItem_T *out)
{
    if (out == NULL) { return 0U; }
    if (s_LineHead == s_LineTail) { return 0U; }

    /* 直接整体拷贝出去，槽位立刻可复用。
     * 消费者是单线程（Felis_Task），生产者在同一个任务上下文（CMD_Task），
     * 二者不会并发，所以下标不需要临界区。 */
    *out = s_LineQueue[s_LineHead];
    s_LineHead = (uint16_t)((s_LineHead + 1U) % CMD_LINE_QUEUE_SIZE);
    return 1U;
}

/**
 * @brief  IDLE 运行时回调：把串口 IDLE 中断收到的单字节送入命令解析器
 * @param  context: 运行时上下文（本模块未使用）
 * @param  port: 串口号
 * @param  byte: 收到的字节
 * @retval 无
 */
static void CMD_RuntimeIdleByte(void *context, uint8_t port, uint8_t byte)
{
    (void)context;
    CMD_IDLE_Read((UartPort_T)port, byte);
}

/**
 * @brief  CRC 错误回调：组一帧错误应答回给上位机，便于定位通信问题
 * @param  context: 运行时上下文（本模块未使用）
 * @param  port: 串口号
 * @param  command: 出错的命令号
 * @param  calculated: 本地计算出的 CRC
 * @param  received: 报文中携带的 CRC
 * @retval 无
 * @note   错误帧把两个 CRC 都回传，现场可直接比对是位错还是字节序错。
 */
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

/**
 * @brief  发送回调：把运行时产生的字节写入对应串口的 TX FIFO
 * @param  context: 运行时上下文（本模块未使用）
 * @param  port: 串口号
 * @param  data: 待发送数据首地址
 * @param  length: 待发送字节数
 * @retval 1 已入队；0 端口无效 / 发送未使能 / FIFO 剩余空间不足
 * @note   空间不足时直接返回 0 而不是阻塞，避免拖慢命令解析节拍。
 */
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

/**
 * @brief  毫秒时钟回调：向运行时提供统一时基用于超时判定
 * @param  context: 运行时上下文（本模块未使用）
 * @retval 当前 HAL 系统毫秒计数（HAL_GetTick()）
 */
static uint32_t CMD_RuntimeMilliseconds(void *context)
{
    (void)context;
    return HAL_GetTick();
}

/**
 * @brief  命令模块初始化：装配运行时回调、初始化 io/HEX/字符串子系统
 * @param  无
 * @retval 无
 * @note   只开启 COM1 与 COM4 两个 USB 口做命令控制台；COM2 留给蓝牙、
 *         COM3 留给雷达，避免解析器吞掉它们的二进制流。
 */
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

/**
 * @brief  兼容入口：把一段接收缓冲喂给命令运行时解析（协议归运行时所有）
 * @param  comX: 串口号
 * @param  rxData: 接收数据首地址
 * @param  rxDataLength: 接收字节数
 * @param  strictMode: 是否按严格模式校验帧
 * @retval 运行时的处理结果（0 成功，非 0 见运行时错误码）
 */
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
