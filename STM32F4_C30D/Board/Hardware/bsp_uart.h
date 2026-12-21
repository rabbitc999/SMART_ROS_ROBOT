#ifndef __BSP_UART_H
#define __BSP_UART_H

#include "bsp_system.h"
#include "bsp_fifo.h"

#include <stdio.h>
#include <stdint.h>

/* 缓存大小设置 */
#define UART_BUFFER_SIZE        256  /* 兼容旧接口：printf 临时缓冲等 */
/* 接收方式（参考 H743 工程 bsp_uart.c 的 UART_ReceiveToIdle）：
 *   1 = HAL_UARTEx_ReceiveToIdle_DMA（循环 DMA + HT/TC/IDLE）
 *   0 = HAL_UARTEx_ReceiveToIdle_IT （纯中断 + IDLE，不占任何 DMA 流）
 * 两者都由 HAL 内部处理标志位，上层共用 RxEventCallback 与 RX FIFO。 */
#ifndef UART_RX_USE_DMA
#define UART_RX_USE_DMA         1
#endif

#define UART_RX_IT_SIZE         256  /* IDLE 中断模式的接收缓冲（一次性收满即回调） */
#define UART_RX_DMA_SIZE        256  /* RX 循环 DMA 缓冲：HT=128 / TC=256 */
#define UART_RX_FIFO_SIZE       1024 /* RX 软件 FIFO，容纳多帧数据 */
#define UART_TX_DMA_SIZE        256  /* TX DMA 暂存缓冲 */
#define UART_TX_FIFO_SIZE       512  /* TX 软件 FIFO */
#define UART_TX_USE_BUFFER      1

/* 超时时间设置 */
#define UART_RX_TIMEOUT         3000 /* 接收超时时间（未使用，保留接口） */

/* 串口调试设置 */
#define UART_DEBUG              COM1
#define DEBUG_PRINTF(...)       UART_Printf(UART_DEBUG, __VA_ARGS__)

#ifdef __cplusplus
extern "C" {
#endif

/* USART 端口：COM1=USART1(USB1)，COM2=USART2(蓝牙APP)，COM3=UART5(雷达)，COM4=USART3(USB3) */
/**
  * @brief  串口端口枚举，对应 COM1~COM4
  */
typedef enum __UartPort_T
{
    COM1, COM2, COM3, COM4, COM_COUNT
} UartPort_T;

/* 接收完成回调 */
/**
  * @brief  串口接收完成回调函数类型
  */
typedef void (*UartReceiveCallback_T)(UartPort_T comX, uint8_t *buffer, uint32_t length);
/* 发送开始/完成回调 */
/**
  * @brief  串口无参回调函数类型
  */
typedef void (*UartSimpleCallback_T)(UartPort_T comX);

/* USART 控制块 */
/**
  * @brief  串口内部块结构：句柄、DMA 缓冲与收发 FIFO
  */
typedef struct __UartBlock_T
{
    FIFO_T RxFIFO;
#if UART_TX_USE_BUFFER
    FIFO_T TxFIFO;
#endif

    /* FIFO 实现以 size = 容量 + 1 的下标访问存储区（多一个哨兵位区分空/满），
       因此存储区必须比逻辑容量多分配 1 字节，否则写指针绕到边界时会越界踩到相邻成员 */
    uint8_t RxBuffer[UART_RX_FIFO_SIZE + 1U]; /* RX 软件 FIFO 存储区 */
#if UART_TX_USE_BUFFER
    uint8_t TxBuffer[UART_TX_FIFO_SIZE + 1U]; /* TX 软件 FIFO 存储区 */
    uint8_t TxDmaBuffer[UART_TX_DMA_SIZE]; /* TX DMA 暂存 */
#endif
    uint8_t RxDmaBuffer[UART_RX_DMA_SIZE]; /* RX 循环 DMA 目标缓冲 */

    uint8_t InitFlag;
    UART_HandleTypeDef UART_Handle;
    DMA_HandleTypeDef RxDMAHandle;
#if UART_TX_USE_BUFFER
    DMA_HandleTypeDef TxDMAHandle;
#endif
    IRQn_Type UART_IRQn;
    IRQn_Type RxDMA_IRQn;
#if UART_TX_USE_BUFFER
    IRQn_Type TxDMA_IRQn;
#endif

    volatile uint32_t TxBytes, TxErrors, TxCompleteEvents, TxDroppedBytes;
    volatile uint32_t RxBytes, RxErrors, RxIdleEvents;
    volatile uint32_t RxHalfEvents;   /* DMA 半传输(HT)事件次数 */
    volatile uint32_t RxFullEvents;   /* DMA 全传输(TC)事件次数 */
    volatile uint32_t RxDroppedBytes; /* RX FIFO 满导致丢弃的字节数 */
    volatile uint32_t RxDmaPosition;  /* 已发布到的循环 DMA 写位置(0..UART_RX_DMA_SIZE-1) */
    volatile uint32_t RxItCount;       /* IDLE 中断模式：本轮已收到的字节数 */
    volatile uint8_t TxBusyFlag;

    UartPort_T PortNumber;
    uint8_t RxEnable;
    uint8_t TxEnable;

    UartReceiveCallback_T receiveFinishCallback;
    UartSimpleCallback_T transmitStartCallback;
    UartSimpleCallback_T transmitFinishCallback;
} UartBlock_T;

/* 发送状态 */
/**
  * @brief  串口发送处理状态枚举
  */
typedef enum __UartTxState_T
{
    UART_TX_STATE_COMPLETE, /* 发送完成，FIFO为空 */
    UART_TX_STATE_BUSY,     /* 正在发送 */
    UART_TX_STATE_HAS_DATA, /* FIFO 中还有数据 */
    UART_TX_STATE_ERROR     /* 错误状态 */
} UartTxState_T;

/* 接收状态 */
/**
  * @brief  串口接收处理状态枚举
  */
typedef enum __UartRxState_T
{
    UART_RX_STATE_COMPLETE, /* 无数据 */
    UART_RX_STATE_BUSY,     /* 接收中 */
    UART_RX_STATE_HAS_DATA, /* FIFO 中有数据 */
    UART_RX_STATE_ERROR     /* 错误状态 */
} UartRxState_T;

/* 函数定义 */
/**
  * @brief  初始化全部串口：GPIO、DMA、FIFO 与中断
  * @return 无返回值
  */
void UART_Init(void);
#if UART_TX_USE_BUFFER
/**
  * @brief  推进串口发送 FIFO（主循环调用）
  * @param  comX 串口号
  * @return 发送状态
  */
UartTxState_T UART_ProcessTx(UartPort_T comX);
#endif
/**
  * @brief  处理串口接收 FIFO（主循环调用）
  * @param  comX 串口号
  * @return 接收状态
  */
UartRxState_T UART_ProcessRx(UartPort_T comX);
/**
  * @brief  获取串口接收 FIFO 中当前数据长度
  * @param  comX 串口号
  * @return FIFO 中的数据字节数
  */
uint32_t UART_GetRxLength(UartPort_T comX);
/**
  * @brief  按消费者身份从接收 FIFO 读走数据
  * @param  comX 串口号
  * @param  buffer 输出缓冲区
  * @param  maxLength 最多读取字节数
  * @return 实际读取的字节数
  */
uint32_t UART_ReadRx(UartPort_T comX, uint8_t *buffer, uint32_t maxLength);
/**
  * @brief  通过 TxFIFO 异步发送字节数组
  * @param  comX 串口号
  * @param  array 数据数组
  * @param  size 字节数
  * @return 无返回值
  */
void UART_SendArray(UartPort_T comX, uint8_t *array, uint16_t size);
/**
  * @brief  通过 TxFIFO 异步发送字符串
  * @param  comX 串口号
  * @param  string 待发送字符串
  * @return 无返回值
  */
void UART_SendString(UartPort_T comX, const char *string);
/**
  * @brief  通过 TxFIFO 异步发送格式化字符串
  * @param  comX 串口号
  * @param  format 格式字符串
  * @return 无返回值
  */
void UART_Printf(UartPort_T comX, const char *format, ...);
/**
  * @brief  阻塞式立即发送字节数组（用于复位前提示）
  * @param  comX 串口号
  * @param  array 数据数组
  * @param  size 字节数
  * @return 无返回值
  */
void UART_SendArrayImm(UartPort_T comX, uint8_t *array, uint16_t size);
/**
  * @brief  阻塞式立即发送字符串（用于复位前提示）
  * @param  comX 串口号
  * @param  string 待发送字符串
  * @return 无返回值
  */
void UART_SendStringImm(UartPort_T comX, const char *string);
/**
  * @brief  阻塞式立即发送格式化字符串
  * @param  comX 串口号
  * @param  format 格式字符串
  * @return 无返回值
  */
void UART_PrintfImm(UartPort_T comX, const char *format, ...);
/**
  * @brief  判断接收 FIFO 中是否含指定字节序列
  * @param  comX 串口号
  * @param  array 待匹配数组
  * @param  size 数组长度
  * @return 1=包含，0=不包含
  */
uint8_t UART_IsReceivedArray(UartPort_T comX, uint8_t *array, uint16_t size);
/**
  * @brief  判断接收 FIFO 中是否含指定字符串
  * @param  comX 串口号
  * @param  string 待匹配字符串
  * @return 1=包含，0=不包含
  */
uint8_t UART_IsReceivedString(UartPort_T comX, const char *string);
/**
  * @brief  清空接收 FIFO
  * @param  comX 串口号
  * @return 无返回值
  */
void UART_ClearRxFIFO(UartPort_T comX);
/**
  * @brief  清空发送 FIFO
  * @param  comX 串口号
  * @return 无返回值
  */
void UART_ClearTxFIFO(UartPort_T comX);
/**
  * @brief  用 va_list 参数发送格式化字符串
  * @param  comX 串口号
  * @param  format 格式字符串
  * @param  arg 可变参数列表
  * @return 无返回值
  */
void UART_VaListPrintf(UartPort_T comX, const char *format, va_list arg);
/**
  * @brief  运行时修改串口波特率
  * @param  comX 串口号
  * @param  newBaud 新波特率
  * @return 无返回值
  */
void UART_SetBaudRate(UartPort_T comX, uint32_t newBaud);
/**
  * @brief  运行时修改串口校验位
  * @param  comX 串口号
  * @param  parity 校验位设置
  * @return 无返回值
  */
void UART_SetParity(UartPort_T comX, uint32_t parity);
/**
  * @brief  运行时修改串口停止位
  * @param  comX 串口号
  * @param  stopBits 停止位设置
  * @return 无返回值
  */
void UART_SetStopBits(UartPort_T comX, uint32_t stopBits);
/**
  * @brief  按串口号查找对应的内部块结构
  * @param  comX 串口号
  * @return 指向块的指针，NULL=未找到
  */
UartBlock_T *UART_FindBlockByPort(UartPort_T comX);

/* 中断入口辅助函数（供 stm32f4xx_it.c 调用） */
/**
  * @brief  串口 DMA 中断公共处理入口
  * @param  stream 触发中断的 DMA 流
  * @return 无返回值
  */
void UART_DMA_IRQHandler(DMA_Stream_TypeDef *stream);
/**
  * @brief  处理串口空闲中断（配合 DMA 接收一帧）
  * @param  comX 串口号
  * @return 无返回值
  */
void UART_IdleProcess(UartPort_T comX);
/**
  * @brief  获取串口对应的 HAL 句柄
  * @param  comX 串口号
  * @return 指向 UART 句柄的指针
  */
UART_HandleTypeDef *UART_GetHandle(UartPort_T comX);

/* 回调函数 */
/**
  * @brief  串口接收完成回调：把数据写入接收 FIFO
  * @param  comX 串口号
  * @param  buffer 接收到的数据
  * @param  length 数据长度
  * @return 无返回值
  */
void UART_RxCpltCallback(UartPort_T comX, uint8_t *buffer, uint32_t length);
/**
  * @brief  注册接收完成回调
  * @param  comX 串口号
  * @param  finishCallback 回调函数指针
  * @return 无返回值
  */
void UART_SetReceiveFinishCallback(UartPort_T comX, UartReceiveCallback_T finishCallback);
/**
  * @brief  注册发送开始回调
  * @param  comX 串口号
  * @param  startCallback 回调函数指针
  * @return 无返回值
  */
void UART_SetTransmitStartCallback(UartPort_T comX, UartSimpleCallback_T startCallback);
/**
  * @brief  注册发送完成回调
  * @param  comX 串口号
  * @param  finishCallback 回调函数指针
  * @return 无返回值
  */
void UART_SetTransmitFinishCallback(UartPort_T comX, UartSimpleCallback_T finishCallback);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_UART_H */
