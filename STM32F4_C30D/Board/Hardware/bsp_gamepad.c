/**
  * @file    bsp_gamepad.c
  * @brief   RC500 手柄接收：拼帧、校验、快照发布、链路健康
  * @note    蓝牙模块 BT10 插在板载 4P 座，走 COM2 = USART2 (PD5/PD6, 9600 8N1)。
  *          模块处于手柄连接模式时，会把手柄状态按 14 字节帧连续吐出，本文件负责
  *          拼帧、校验、发布快照，并在 Gamepad_Poll() 里做链路超时判定。
  *
  *          本文件不含任何控制语义：哪个键管什么、速度怎么映射、机械臂怎么动，
  *          全在 User/app_pad.c（APP 层）。驱动只回答「手柄现在是什么状态」，
  *          不回答「按这个键车要做什么」——换接收源时只换这一层。
  *
  *          按键映射与操作说明见 doc/05-gamepad-control.md。
  */

#include "bsp_gamepad.h"

/* ---------------- 接收解析 ---------------- */

/* 从 AA 开始的候选帧。只有凑满 14 字节且 BCC 通过才发布 */
static uint8_t s_RxBuffer[GAMEPAD_FRAME_LENGTH];
static uint8_t s_RxCount;

/* COM2 的 RX FIFO 只由本模块消费，每拍读走丢弃；9600bps 下 20ms 约 19 字节 */
#define GAMEPAD_TRASH_SIZE  64U
static uint8_t s_TrashBuffer[GAMEPAD_TRASH_SIZE];

/* 最新手柄状态。串口 DMA 回调写，主循环读。
   s_Sequence 为奇数表示正在写，读取端据此判断快照是否自洽。 */
static volatile GamepadState_T s_State;
static volatile uint8_t        s_Sequence;
static volatile uint32_t       s_ValidFrames;
static volatile uint32_t       s_BccErrors;
static volatile uint32_t       s_RawBytes;   /* COM2 收到的原始字节数，用于区分「没数据」与「帧不对」 */
static volatile uint32_t       s_LastFrameTick;
static volatile uint8_t        s_LinkAlive;
static uint32_t                s_TimeoutCount;  /* 掉线累计次数 */

/* ---------------- 内部函数声明 ---------------- */

static uint8_t Gamepad_CheckBcc(void);
static void    Gamepad_Resync(void);
static void    Gamepad_PublishFrame(void);
static uint8_t Gamepad_RxByte(uint8_t byte);
static void    Gamepad_UartCallback(UartPort_T comX, uint8_t *buffer, uint32_t length);

/**
  * @brief  校验当前候选帧的 BCC
  * @param  无
  * @retval 1 校验通过，0 失败
  * @note   异或覆盖前 13 字节，末字节为校验值
  */
static uint8_t Gamepad_CheckBcc(void)
{
    uint8_t i;
    uint8_t bcc = 0U;

    for (i = 0U; i < (GAMEPAD_FRAME_LENGTH - 1U); i++)
    {
// BCC 校验：对前 13 字节逐字节异或，与帧尾比对
        bcc ^= s_RxBuffer[i];
    }

// 校验通过=1；校验错直接丢弃整帧，避免半帧数据污染状态
    return (uint8_t)(bcc == s_RxBuffer[GAMEPAD_FRAME_LENGTH - 1U]);
}

/**
  * @brief  当前候选帧无效时，从缓冲区里重新寻找下一个帧头
  * @param  无
  * @retval 无
  * @note   找到 AA 55 就从该处保留；末尾只有单个 AA 时也留着等下一字节；
  *         找不到则清空。这样粘包、错长度、错校验都能自愈。
  */
static void Gamepad_Resync(void)
{
    uint8_t i;
    uint8_t keepFrom = s_RxCount;

    for (i = 1U; i < s_RxCount; i++)
    {
        if (s_RxBuffer[i] != GAMEPAD_FRAME_HEAD1)
        {
            continue;
        }

        /* 末尾只剩一个 AA 时也要保留，下一字节可能就是 55 */
        if (((uint8_t)(i + 1U) == s_RxCount) || (s_RxBuffer[i + 1U] == GAMEPAD_FRAME_HEAD2))
        {
            keepFrom = i;
            break;
        }
    }

    if (keepFrom < s_RxCount)
    {
        uint8_t kept = (uint8_t)(s_RxCount - keepFrom);

        for (i = 0U; i < kept; i++)
        {
            s_RxBuffer[i] = s_RxBuffer[keepFrom + i];
        }
        s_RxCount = kept;
    }
    else
    {
        s_RxCount = 0U;
    }
}

/**
  * @brief  把校验通过的帧发布为最新状态
  * @param  无
  * @retval 无
  * @note   运行在串口 DMA 回调（中断）里。写入前后翻转序列号，
  *         主循环据此判断是否读到了半新半旧的数据。
  */
static void Gamepad_PublishFrame(void)
{
    uint16_t keys;

    keys = (uint16_t)s_RxBuffer[11] | ((uint16_t)s_RxBuffer[12] << 8);

    s_Sequence++;
    s_State.lx = s_RxBuffer[3];
    s_State.ly = s_RxBuffer[4];
    s_State.rx = s_RxBuffer[5];
    s_State.ry = s_RxBuffer[6];
    s_State.lt = (uint16_t)s_RxBuffer[7] | ((uint16_t)s_RxBuffer[8] << 8);
    s_State.rt = (uint16_t)s_RxBuffer[9] | ((uint16_t)s_RxBuffer[10] << 8);
    s_State.keys = keys;
    s_Sequence++;

    s_ValidFrames++;
    s_LastFrameTick = HAL_GetTick();
    s_LinkAlive     = 1U;
}

/**
  * @brief  串口字节流状态机
  * @param  byte 本次收到的字节
  * @retval 1 该字节属于候选手柄帧，0 与本协议无关
  * @note   非 AA 开头的字节直接放行，不会长期占住解析器
  */
static uint8_t Gamepad_RxByte(uint8_t byte)
{
    /* 空闲：只有 AA 才算帧起点 */
    if (s_RxCount == 0U)
    {
        if (byte != GAMEPAD_FRAME_HEAD1)
        {
            return 0U;
        }
        s_RxBuffer[0] = byte;
        s_RxCount     = 1U;
        return 1U;
    }

    /* 已收到 AA，等 55；连续 AA 时把新的 AA 当作起点 */
    if (s_RxCount == 1U)
    {
        if (byte == GAMEPAD_FRAME_HEAD2)
        {
            s_RxBuffer[1] = byte;
            s_RxCount     = 2U;
        }
        else if (byte == GAMEPAD_FRAME_HEAD1)
        {
            s_RxBuffer[0] = byte;
        }
        else
        {
            s_RxCount = 0U;
        }
        return 1U;
    }

    s_RxBuffer[s_RxCount] = byte;
    s_RxCount++;

    /* 第三字节必须是固定长度 0x0A，否则立刻重新找帧头 */
    if ((s_RxCount == 3U) && (s_RxBuffer[2] != GAMEPAD_FRAME_PAYLOAD_LEN))
    {
        Gamepad_Resync();
        return 1U;
    }

    /* 凑满一帧：只发布校验正确的，之后无论如何都重新同步 */
    if (s_RxCount == GAMEPAD_FRAME_LENGTH)
    {
        if (Gamepad_CheckBcc() != 0U)
        {
            Gamepad_PublishFrame();
        }
        else
        {
            s_BccErrors++;
        }
        Gamepad_Resync();
    }

    return 1U;
}

/**
  * @brief  串口接收完成回调：把一段数据逐字节喂给解析器
  * @param  comX 串口号，固定为 COM2
  * @param  buffer 本次收到的数据
  * @param  length 字节数
  * @retval 无
  * @note   运行在 DMA 半传输/全传输/IDLE 中断里，只做拼帧，不做任何耗时操作
  */
static void Gamepad_UartCallback(UartPort_T comX, uint8_t *buffer, uint32_t length)
{
    uint32_t i;

    (void)comX;

    for (i = 0U; i < length; i++)
    {
        (void)Gamepad_RxByte(buffer[i]);
    }
}

/**
  * @brief  取一份自洽的手柄状态快照
  * @param  state 输出地址，不允许为空
  * @retval 1 链路有效；0 无数据或链路已超时
  * @note   返回 0 时仍会把 state 填成中位/全松开的样式，
  *         调用方可以直接按「不动」处理，不必再判空。
  */
uint8_t Gamepad_GetState(GamepadState_T *state)
{
    uint8_t seqBefore;
    uint8_t seqAfter;
    uint8_t retry;

    if (state == NULL)
    {
        return 0U;
    }

    if (s_LinkAlive == 0U)
    {
        state->lx   = GAMEPAD_AXIS_CENTER;
        state->ly   = GAMEPAD_AXIS_CENTER;
        state->rx   = GAMEPAD_AXIS_CENTER;
        state->ry   = GAMEPAD_AXIS_CENTER;
        state->lt   = 0U;
        state->rt   = 0U;
        state->keys = 0U;
        return 0U;
    }

    /* 序列号奇数表示中断正在写；前后不一致表示拷贝期间被更新过。
       最多重试几次，避免极端情况下把主循环卡在死循环里。 */
    for (retry = 0U; retry < 8U; retry++)
    {
        seqBefore = s_Sequence;
        if ((seqBefore & 1U) != 0U)
        {
            continue;
        }

        state->lx   = s_State.lx;
        state->ly   = s_State.ly;
        state->rx   = s_State.rx;
        state->ry   = s_State.ry;
        state->lt   = s_State.lt;
        state->rt   = s_State.rt;
        state->keys = s_State.keys;

        seqAfter = s_Sequence;
        if ((seqBefore == seqAfter) && ((seqAfter & 1U) == 0U))
        {
            return 1U;
        }
    }

    return 0U;
}

/**
  * @brief  查询链路是否有效
  * @param  无
  * @retval 1 最近 100 ms 内收到过有效帧
  */
uint8_t Gamepad_IsLinkAlive(void)
{
    return s_LinkAlive;
}

/**
  * @brief  读取接收统计
  * @param  stats 输出地址，允许为空
  * @retval 无
  */
void Gamepad_GetStats(GamepadStats_T *stats)
{
    if (stats == NULL)
    {
        return;
    }

    stats->validFrames = s_ValidFrames;
    stats->bccErrors   = s_BccErrors;
    stats->rawBytes    = s_RawBytes;
    stats->timeouts    = s_TimeoutCount;
}

/**
  * @brief  链路维护：读走 COM2 的 RX FIFO，并判定是否掉线
  * @param  无
  * @retval 1 链路有效（最近 GAMEPAD_LINK_TIMEOUT_MS 内收到过有效帧）；0 无效
  * @note   每 20 ms 的普通任务里无条件调用一次，应用层拿它当「链路心跳」。
  *         读走 FIFO 不是可选优化：该口没有别的消费者，写满后底层发布函数会
  *         直接返回，连接收回调都不再触发，表现为「手柄突然不响应」。
  *         用按消费者身份读走，不要换 UART_ClearRxFIFO()（与中断写入有竞态）。
  */
uint8_t Gamepad_Poll(void)
{
    uint32_t now;

    now = HAL_GetTick();

    /* 20 ms 内最多二十来字节，64 字节足够清空，也不会和中断里的写入打架 */
    s_RawBytes += UART_ReadRx(COM2, s_TrashBuffer, GAMEPAD_TRASH_SIZE);

    if ((s_LinkAlive != 0U) && ((now - s_LastFrameTick) > GAMEPAD_LINK_TIMEOUT_MS))
    {
        s_LinkAlive = 0U;
        s_TimeoutCount++;
    }

    return s_LinkAlive;
}

/**
  * @brief  初始化手柄接收：把 COM2 的接收数据接到本模块
  * @param  无
  * @retval 无
  * @note   必须在 UART_Init() 之后调用。COM2 没有开启命令解析
  *         （CMD_Init 的 receiveMode 只置了 COM1/COM4），两者不会抢数据。
  *         应用层状态不在这里清，见 AppPad_Init()。
  */
void Gamepad_Init(void)
{
    s_RxCount       = 0U;
    s_Sequence      = 0U;
    s_LinkAlive     = 0U;
    s_ValidFrames   = 0U;
    s_BccErrors     = 0U;
    s_RawBytes      = 0U;
    s_LastFrameTick = 0U;
    s_TimeoutCount  = 0U;

    s_State.lx   = GAMEPAD_AXIS_CENTER;
    s_State.ly   = GAMEPAD_AXIS_CENTER;
    s_State.rx   = GAMEPAD_AXIS_CENTER;
    s_State.ry   = GAMEPAD_AXIS_CENTER;
    s_State.lt   = 0U;
    s_State.rt   = 0U;
    s_State.keys = 0U;

    UART_SetReceiveFinishCallback(COM2, Gamepad_UartCallback);
}

