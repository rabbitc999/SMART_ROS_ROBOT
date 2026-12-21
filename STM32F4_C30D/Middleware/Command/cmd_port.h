#ifndef __CMD_PORT_H
#define __CMD_PORT_H

#include "bsp_uart.h"
#include "cmd_io.h"

#define CMD_RECEIVE_DATA_BUFFER_SIZE 512

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 命令模块全局控制块：各串口的接收缓冲、广播标志与接收模式
 */
/* 命令模式控制块 */
typedef struct __CMD_T
{
    uint8_t dataOutputShowFlag[COM_COUNT];                      /* 数据输出标志位 */
    char receiveData[COM_COUNT][CMD_RECEIVE_DATA_BUFFER_SIZE];  /* 串口接收数据缓冲区 */
    uint16_t comBoardCastDeltaTime[COM_COUNT];                  /* 数据广播间隔时间 */
    uint8_t comBoardCast;                                       /* 数据广播标志位 */
    uint8_t hexStrictMode;                                      /* HEX严格模式标志位 */
    uint8_t receiveMode;                                        /* 命令接收模式标志位 */
    uint8_t lidarReceiveCom;                                    /* 雷达接收串口（默认为255） */
} CMD_T;

extern CMD_T g_CMD;

/**
 * @brief  通过指定串口发送字节数组
 * @param  comX: 串口号
 * @param  array: 数据首地址
 * @param  length: 字节数
 * @retval 无
 */
void CMD_SendArray(uint16_t comX, uint8_t *array, uint16_t length);
/**
 * @brief  cmd_io 的底层发送 sink：把 stdout/stderr 缓冲交给串口
 * @param  comX: 串口号
 * @param  pData: 数据首地址
 * @param  length: 字节数
 * @param  isErr: 0=stdout，1=stderr
 * @retval 无
 */
void CMD_IO_UartSink(uint16_t comX, const char *pData,
                     uint32_t length, uint8_t isErr);
/**
 * @brief  请求在指定串口触发一次状态数据输出
 * @param  comX: 串口号
 * @retval 无
 */
void CMD_OutputData(uint8_t comX);
/**
 * @brief  命令端口层初始化
 * @param  无
 * @retval 无
 */
void CMD_PortInit(void);
/**
 * @brief  命令端口前台处理：从各串口 FIFO 取数据送进运行时
 * @param  无
 * @retval 无
 */
void CMD_PortProcess(void);
/**
 * @brief  IDLE 收字节回调：把单字节送入对应端口的运行时解析
 * @param  comX: 串口端口枚举
 * @param  ch: 收到的字节
 * @retval 无
 */
void CMD_IDLE_Read(UartPort_T comX, char ch);
/**
 * @brief  原始二进制数据入口：雷达等直通端口的原始流不去解析命令
 * @param  comX: 串口端口枚举
 * @param  array: 原始数据首地址
 * @param  size: 字节数
 * @retval 无
 */
void UART_RawDataProtocolHandler(UartPort_T comX, uint8_t *array, uint32_t size);

#ifdef __cplusplus
}
#endif

#endif
