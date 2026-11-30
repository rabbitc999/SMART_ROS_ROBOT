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
typedef struct __CanRxMessage_T
{
    uint32_t id;        /* 标准/扩展 ID */
    uint8_t data[8];    /* 数据场 */
    uint8_t length;     /* 数据长度 */
    uint8_t isExtended; /* 1-扩展帧，0-标准帧 */
} CanRxMessage_T;

void CAN_Init(void);
uint8_t CAN_SendMessage(uint32_t id, uint8_t *data, uint8_t length);
uint8_t CAN_ReadMessage(CanRxMessage_T *message);
uint8_t CAN_IsMessagePending(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_CAN_H */
