#ifndef __BSP_CAN_H
#define __BSP_CAN_H

#include "bsp_system.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * CAN 总线预留开关（2026-11-28 用户确认：本项目不用 CAN，仅预留）
 *
 * BSP_CAN_ENABLE = 0：Board_Init() 不调用 CAN_Init()，VP230 收发器不上电工作，
 *                     驱动代码仍然完整保留，随时可以打开。
 * BSP_CAN_ENABLE = 1：恢复正常初始化（CAN_Init 里已配好 500kbps 与过滤器）。
 *
 * 注意：这里只关初始化，不清引脚；PA11/PA12 在上电默认态是浮空输入，
 *       不配置就不会干扰其他功能。
 */
#ifndef BSP_CAN_ENABLE
#define BSP_CAN_ENABLE 0
#endif

#define CAN_BAUDRATE_500K  500000U

/* CAN 接收报文结构 */
/**
  * @brief  CAN 接收报文结构
  */
typedef struct __CanRxMessage_T
{
    uint32_t id;        /* 标准/扩展 ID */
    uint8_t data[8];    /* 数据场 */
    uint8_t length;     /* 数据长度 */
    uint8_t isExtended; /* 1-扩展帧，0-标准帧 */
} CanRxMessage_T;

/**
  * @brief  初始化 CAN 控制器（500 kbps 与接收过滤器）
  * @return 无返回值
  */
void CAN_Init(void);
/**
  * @brief  发送一帧 CAN 报文
  * @param  id 报文 ID
  * @param  data 数据缓冲区
  * @param  length 有效数据长度
  * @return 0=成功，非 0=发送失败
  */
uint8_t CAN_SendMessage(uint32_t id, uint8_t *data, uint8_t length);
/**
  * @brief  读取一帧待处理的 CAN 报文
  * @param  message 输出：接收到的报文
  * @return 1=读到报文，0=无报文
  */
uint8_t CAN_ReadMessage(CanRxMessage_T *message);
/**
  * @brief  判断是否有待读取的 CAN 报文
  * @return 1=有报文，0=无
  */
uint8_t CAN_IsMessagePending(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_CAN_H */
