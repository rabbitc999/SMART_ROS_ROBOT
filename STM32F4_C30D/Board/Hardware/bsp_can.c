#include "bsp_can.h"
#include "bsp_periph.h"

/* CAN1 句柄 */
static CAN_HandleTypeDef s_CanHandle;

/**
  * @brief  初始化 CAN1（PD0=RX，PD1=TX，板载 VP230 收发器）
  * @param  无
  * @retval 无
  * @note   波特率 500kbps：APB1 42MHz / 6 / (1+11+2) = 500kHz；
  *         过滤器配置为接收全部报文，接收 FIFO0 由轮询方式读取。
  */
void CAN_Init(void)
{
    CAN_FilterTypeDef canFilter = { 0 };

    BSP_GPIO_InitEx(GPIOD, GPIO_PIN_0, IN_F, GPIO_AF9_CAN1);
    BSP_GPIO_InitEx(GPIOD, GPIO_PIN_1, OUT_AF_PP, GPIO_AF9_CAN1);
    __HAL_RCC_CAN1_CLK_ENABLE();

    s_CanHandle.Instance = CAN1;
    s_CanHandle.Init.Prescaler = 6;
    s_CanHandle.Init.Mode = CAN_MODE_NORMAL;
    s_CanHandle.Init.SyncJumpWidth = CAN_SJW_1TQ;
    s_CanHandle.Init.TimeSeg1 = CAN_BS1_11TQ;
    s_CanHandle.Init.TimeSeg2 = CAN_BS2_2TQ;
    s_CanHandle.Init.TimeTriggeredMode = DISABLE;
    s_CanHandle.Init.AutoBusOff = DISABLE;
    s_CanHandle.Init.AutoWakeUp = DISABLE;
    s_CanHandle.Init.AutoRetransmission = ENABLE;
    s_CanHandle.Init.ReceiveFifoLocked = DISABLE;
    s_CanHandle.Init.TransmitFifoPriority = DISABLE;
    if (HAL_CAN_Init(&s_CanHandle) != HAL_OK)
    {
        return; /* CAN 可选外设，初始化失败不阻塞其它 BSP */
    }

    /* 接收全部标准帧与扩展帧，存入 FIFO0 */
    canFilter.FilterBank = 0;
    canFilter.FilterMode = CAN_FILTERMODE_IDMASK;
    canFilter.FilterScale = CAN_FILTERSCALE_32BIT;
    canFilter.FilterIdHigh = 0;
    canFilter.FilterIdLow = 0;
    canFilter.FilterMaskIdHigh = 0;
    canFilter.FilterMaskIdLow = 0;
    canFilter.FilterFIFOAssignment = CAN_RX_FIFO0;
    canFilter.FilterActivation = ENABLE;
    canFilter.SlaveStartFilterBank = 14;
    if (HAL_CAN_ConfigFilter(&s_CanHandle, &canFilter) != HAL_OK)
    {
        return;
    }

    if (HAL_CAN_Start(&s_CanHandle) != HAL_OK)
    {
        return; /* 总线未接或收发器异常时保持 CAN 关闭，不影响主程序 */
    }
}

/**
  * @brief  发送一帧 CAN 报文
  * @param  id 报文 ID（标准帧 11 位）
  * @param  data 数据缓冲区指针
  * @param  length 数据长度（1~8）
  * @retval 1-成功，0-失败
  */
uint8_t CAN_SendMessage(uint32_t id, uint8_t *data, uint8_t length)
{
    CAN_TxHeaderTypeDef txHeader = { 0 };
    uint32_t txMailbox;

    if ((data == NULL) || (length == 0U) || (length > 8U))
    {
        return 0U;
    }

    txHeader.StdId = id;
    txHeader.ExtId = 0U;
    txHeader.RTR = CAN_RTR_DATA;
    txHeader.IDE = CAN_ID_STD;
    txHeader.DLC = length;
    txHeader.TransmitGlobalTime = DISABLE;

    if (HAL_CAN_AddTxMessage(&s_CanHandle, &txHeader, data, &txMailbox) != HAL_OK)
    {
        return 0U;
    }

    return 1U;
}

/**
  * @brief  查询 CAN 接收 FIFO0 是否有报文
  * @param  无
  * @retval 1-有报文，0-无报文
  */
uint8_t CAN_IsMessagePending(void)
{
    return (HAL_CAN_GetRxFifoFillLevel(&s_CanHandle, CAN_RX_FIFO0) > 0U) ? 1U : 0U;
}

/**
  * @brief  读取一帧 CAN 报文
  * @param  message 接收报文结构体指针
  * @retval 1-成功，0-失败
  */
uint8_t CAN_ReadMessage(CanRxMessage_T *message)
{
    CAN_RxHeaderTypeDef rxHeader = { 0 };

    if (message == NULL)
    {
        return 0U;
    }

    if (HAL_CAN_GetRxMessage(&s_CanHandle, CAN_RX_FIFO0, &rxHeader, message->data) != HAL_OK)
    {
        return 0U;
    }

    message->id = (rxHeader.IDE == CAN_ID_EXT) ? rxHeader.ExtId : rxHeader.StdId;
    message->length = rxHeader.DLC;
    message->isExtended = (rxHeader.IDE == CAN_ID_EXT) ? 1U : 0U;

    return 1U;
}
