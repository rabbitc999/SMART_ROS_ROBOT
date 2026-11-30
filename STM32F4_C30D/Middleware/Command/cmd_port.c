#include "cmd.h"
#include "cmd_port.h"
#include "bsp_system.h"

#include <stdarg.h>
#include <string.h>

/* 命令模块全局控制块，各标志位按串口下标使用 */
CMD_T g_CMD = { 0 };

/* 前台解析暂存区：从串口 RxFIFO 取出的一批数据先落在这里，再交给命令运行时 */
static uint8_t s_CmdParseStage[CMD_RECEIVE_DATA_BUFFER_SIZE];

/**
 * @brief  命令模块串口接入初始化
 * @param  无
 * @retval 无
 * @note   必须在 UART_Init() 之后、CMD_Init() 之后调用（receiveMode 由 CMD_Init 置位）。
 *         本移植版不再往串口注册「接收完成回调」：bsp_uart 的回调运行在 DMA/IDLE
 *         中断上下文里，而命令处理器会调用 CMD_Printf 输出回复；一旦回复超过 TX FIFO
 *         容量，中断上下文的等待无法被 DMA 完成中断打破（同优先级不能抢占），
 *         实测会导致整机卡死在中断里（help 一次输出约 2KB 即触发）。
 *         因此改为「中断只入 FIFO，解析与回复全部在前台 CMD_PortProcess() 完成」，
 *         既保留了循环 DMA + 双中断 + 软件 FIFO 的接收架构，也不增加额外缓冲。
 */
void CMD_PortInit(void)
{
    uint8_t i;

    for (i = 0U; i < (uint8_t)COM_COUNT; i++)
    {
        if ((g_CMD.receiveMode & (uint8_t)(0x01U << i)) == 0U)
        {
            continue;
        }
        UART_SetReceiveFinishCallback((UartPort_T)i, NULL);
        UART_ClearRxFIFO((UartPort_T)i);
    }
}

/**
 * @brief  命令模块前台处理：把串口 RxFIFO 中已收到的数据送入命令运行时
 * @param  无
 * @retval 无
 * @note   必须在主循环中周期调用（建议 10ms 以内一次）。只有开启命令接收的串口
 *         会被处理，接雷达的 COM3 不参与，避免 460800 连续二进制流被误解析。
 */
void CMD_PortProcess(void)
{
    uint8_t i;
    uint32_t length;

    for (i = 0U; i < (uint8_t)COM_COUNT; i++)
    {
        if ((g_CMD.receiveMode & (uint8_t)(0x01U << i)) == 0U)
        {
            continue;
        }

        /* 每口最多连续处理一整批，避免某个高频口长期占用主循环 */
        length = UART_ReadRx((UartPort_T)i, s_CmdParseStage, sizeof(s_CmdParseStage));
        while (length > 0U)
        {
            /* 保留最近一帧镜像，供调试观察（长度已按缓冲区截断） */
            Memory_Copy(g_CMD.receiveData[i], s_CmdParseStage, length);
            g_CMD.receiveData[i][length] = '\0';

            (void)CMD_ProcessDFA(i, s_CmdParseStage, (uint16_t)length,
                                 (uint8_t)((g_CMD.hexStrictMode >> i) & 0x01U));

            length = UART_ReadRx((UartPort_T)i, s_CmdParseStage, sizeof(s_CmdParseStage));
        }
    }
}

/**
 * @brief 格式化发送数据
 * @param comX 串口号
 * @param array 数据数组
 * @param length 数据长度
 */
void CMD_SendArray(uint16_t comX, uint8_t *array, uint16_t length)
{
    UART_SendArray((UartPort_T)comX, array, length);
}

/**
 * @brief 默认输出下沉：stdout 与 stderr 都回显到串口
 * @param comX 串口号
 * @param pData 缓冲区首地址
 * @param length 字节数
 * @param isErr 0 为 stdout，非 0 为 stderr；当前两者都回显
 */
void CMD_IO_UartSink(uint16_t comX, const char *pData,
                     uint32_t length, uint8_t isErr)
{
    (void)isErr;
    UART_SendArray((UartPort_T)comX, (uint8_t *)pData, (uint16_t)length);
}

/**
 * @brief 输出数据
 * @param comX: 串口号
 * @note  仅在对应串口开启广播标志时，发送一帧空数据包（命令 0x04）
 */
void CMD_OutputData(uint8_t comX)
{
    /* 广播数据包 */
    CmdHexDataPacket_T transmitPacket = {
        .commandId = 0x04,
        .funcId = 0x00,
        .dataLength = 0
    };

    /* 状态数据广播 */
    if ((g_CMD.comBoardCast & (uint8_t)(0x01U << comX)) != 0U)
    {
        CMD_HexShow((uint16_t)comX, &transmitPacket);
    }
}

/**
 * @brief HEX空闲读取函数（弱函数，应用层可重定义）
 * @param comX: 串口号
 * @param ch: 当前字符输入
 */
__weak void CMD_IDLE_Read(UartPort_T comX, char ch)
{
    (void)comX;
    (void)ch;
}
