#include "bsp_uart.h"
#include "bsp_periph.h"

/* 静态全局控制块 */
static UartBlock_T s_UartBlock[COM_COUNT];

/**
  * @brief  根据端口号查找控制块
  * @param  comX 串口端口
  * @retval 控制块指针，端口非法时返回 NULL
  */
UartBlock_T *UART_FindBlockByPort(UartPort_T comX)
{
    if (comX >= COM_COUNT)
    {
        return NULL;
    }

    return &s_UartBlock[comX];
}

/**
  * @brief  根据 HAL 句柄反查控制块
  * @param  huart HAL UART 句柄
  * @retval 控制块指针，未找到时返回 NULL
  */
static UartBlock_T *UART_FindBlockByHandle(UART_HandleTypeDef *huart)
{
    uint32_t i;

    if (huart == NULL)
    {
        return NULL;
    }

    for (i = 0U; i < COM_COUNT; i++)
    {
        if ((s_UartBlock[i].InitFlag != 0U) && (huart == &s_UartBlock[i].UART_Handle))
        {
            return &s_UartBlock[i];
        }
    }

    return NULL;
}

/**
  * @brief  配置指定串口的 GPIO 引脚
  * @param  port TX GPIO 端口
  * @param  txPin TX 引脚
  * @param  rxPin RX 引脚
  * @param  alternate GPIO 复用功能
  * @note   RX 必须用 AF 模式；普通输入模式 HAL 不会写 AFR，引脚不会接到 UART 外设
  */
static void UART_GPIO_Init(GPIO_TypeDef *port, uint16_t txPin, uint16_t rxPin, uint32_t alternate)
{
    GPIO_InitTypeDef gpioInit = { 0 };

    BSP_GPIO_InitEx(port, txPin, OUT_AF_PP, alternate);

    BSP_GPIO_ClkEnable(port);
    gpioInit.Pin = rxPin;
    gpioInit.Mode = GPIO_MODE_AF_PP;
    gpioInit.Pull = GPIO_NOPULL;
    gpioInit.Speed = GPIO_SPEED_FREQ_HIGH;
    gpioInit.Alternate = alternate;
    HAL_GPIO_Init(port, &gpioInit);
}

#if UART_RX_USE_DMA
/**
  * @brief  初始化单个串口的 DMA 接收通道（循环模式）
  * @param  block 串口控制块指针
  * @param  dmaInstance DMA 控制器（DMA1/DMA2）
  * @param  stream DMA 流
  * @param  channel DMA 通道
  * @note   DMA_CIRCULAR 配合 HT/TC/IDLE 三类事件，接收流永不中断，无需反复重启 DMA
  */
static void UART_RxDMA_Init(UartBlock_T *block, DMA_TypeDef *dmaInstance, DMA_Stream_TypeDef *stream, uint32_t channel)
{
    DMA_HandleTypeDef *dmaHandle = &block->RxDMAHandle;

    BSP_DMA_ClkEnable(dmaInstance);

    dmaHandle->Instance = stream;
    dmaHandle->Init.Channel = channel;
    dmaHandle->Init.Direction = DMA_PERIPH_TO_MEMORY;
    dmaHandle->Init.PeriphInc = DMA_PINC_DISABLE;
    dmaHandle->Init.MemInc = DMA_MINC_ENABLE;
    dmaHandle->Init.PeriphDataAlignment = DMA_PDATAALIGN_BYTE;
    dmaHandle->Init.MemDataAlignment = DMA_MDATAALIGN_BYTE;
// 接收用循环模式：RxFIFO 满后 DMA 自动回卷，配合 IDLE 中断收任意长帧
    dmaHandle->Init.Mode = DMA_CIRCULAR;
    dmaHandle->Init.Priority = DMA_PRIORITY_VERY_HIGH;
    dmaHandle->Init.FIFOMode = DMA_FIFOMODE_DISABLE;
    if (HAL_DMA_Init(dmaHandle) != HAL_OK)
    {
        Assert_Failed(__FILE__, __LINE__);
    }

    __HAL_LINKDMA(&block->UART_Handle, hdmarx, *dmaHandle);
}
#endif /* UART_RX_USE_DMA */

/**
  * @brief  初始化单个串口的 DMA 发送通道（单次模式）
  * @param  block 串口控制块指针
  * @param  dmaInstance DMA 控制器（DMA1/DMA2）
  * @param  stream DMA 流
  * @param  channel DMA 通道
  */
static void UART_TxDMA_Init(UartBlock_T *block, DMA_TypeDef *dmaInstance, DMA_Stream_TypeDef *stream, uint32_t channel)
{
    DMA_HandleTypeDef *dmaHandle = &block->TxDMAHandle;

    BSP_DMA_ClkEnable(dmaInstance);

    dmaHandle->Instance = stream;
    dmaHandle->Init.Channel = channel;
    dmaHandle->Init.Direction = DMA_MEMORY_TO_PERIPH;
    dmaHandle->Init.PeriphInc = DMA_PINC_DISABLE;
    dmaHandle->Init.MemInc = DMA_MINC_ENABLE;
    dmaHandle->Init.PeriphDataAlignment = DMA_PDATAALIGN_BYTE;
    dmaHandle->Init.MemDataAlignment = DMA_MDATAALIGN_BYTE;
    dmaHandle->Init.Mode = DMA_NORMAL;
    dmaHandle->Init.Priority = DMA_PRIORITY_MEDIUM;
    dmaHandle->Init.FIFOMode = DMA_FIFOMODE_DISABLE;
    if (HAL_DMA_Init(dmaHandle) != HAL_OK)
    {
        Assert_Failed(__FILE__, __LINE__);
    }

    __HAL_LINKDMA(&block->UART_Handle, hdmatx, *dmaHandle);
}

/**
  * @brief  启动循环 DMA + 空闲中断接收（仅初始化或错误恢复时调用一次）
  * @param  block 串口控制块指针
  * @note   循环 DMA 启动后持续运行，HT/TC/IDLE 事件均由 RxEventCallback 用实时游标发布数据，
  *         不再重启 DMA，避免连续数据流在重启窗口丢字节
  */
static void UART_StartReceive(UartBlock_T *block)
{
    if ((block == NULL) || (block->UART_Handle.RxState != HAL_UART_STATE_READY))
    {
        return;
    }

#if UART_RX_USE_DMA
    /* DMA 模式：循环 DMA + HT/TC/IDLE，缓冲永不重启，由实时游标发布数据 */
    block->RxDmaPosition = 0U;
    if (HAL_UARTEx_ReceiveToIdle_DMA(&block->UART_Handle, block->RxDmaBuffer,
                                     UART_RX_DMA_SIZE) != HAL_OK)
    {
        block->RxErrors++;
    }
#else
    /* 中断模式：参考 H743 工程的 UART_ReceiveToIdle。
       HAL_UARTEx_ReceiveToIdle_IT 内部开 RXNE + IDLEIE，收满或 IDLE 时进
       HAL_UARTEx_RxEventCallback。标志位由 HAL 全权处理，本工程不碰任何寄存器，
       也不占用 DMA 流。 */
    block->RxDmaPosition = 0U;
    if (HAL_UARTEx_ReceiveToIdle_IT(&block->UART_Handle, block->RxDmaBuffer,
                                    UART_RX_IT_SIZE) != HAL_OK)
    {
        block->RxErrors++;
    }
#endif
}

/**
  * @brief  把循环 DMA 缓冲的一段数据发布到 RX FIFO
  * @param  block 串口控制块指针
  * @param  offset DMA 缓冲内起始偏移
  * @param  length 本段字节数
  * @note   在中断临界区内调用；FIFO 满时计入丢弃字节，不阻塞中断
  */
static void UART_PublishRx(UartBlock_T *block, uint32_t offset, uint32_t length)
{
    uint8_t *data;

    if ((block == NULL) || (length == 0U))
    {
        return;
    }

    data = &block->RxDmaBuffer[offset];
    if (FIFO_WriteBuffer(&block->RxFIFO, data, length) != FIFO_OK)
    {
        block->RxDroppedBytes += length;
        return;
    }

    block->RxBytes += length;
    if (block->receiveFinishCallback != NULL)
    {
        block->receiveFinishCallback(block->PortNumber, data, length);
    }
}

/**
  * @brief  IDLE 事件的预处理（F4 HAL 的已知限制，必须在 HAL_UART_IRQHandler 之前调用）
  * @param  comX 串口端口
  * @note   F4 HAL v1.8.6 的 HAL_UART_IRQHandler 在"无错误 + RXNE"分支里直接
  *         UART_Receive_IT() 然后 return，走不到后面的 IDLE 处理；
  *         只有在"收满 Size 字节"时才会进 RxEventCallback。这意味着 IDLE
  *         永远不会触发回调，命令解析拿不到数据（2026-11-30 实测：
  *         SR=0xF8 里 RXNE/IDLE 一直挂着，DR 从没被读走）。
  *         这里在主中断入口先把 IDLE 单独摘出来处理，再交给 HAL 收 RXNE：
  *           - 收到过数据（RxItCount > 0）→ 发布这一段并重启接收
  *           - 没收到数据 → 只清标志，避免 IDLE 噪声反复进中断
  */
void UART_IdleProcess(UartPort_T comX)
{
    UartBlock_T *block = UART_FindBlockByPort(comX);

    if ((block == NULL) || (block->InitFlag == 0U))
    {
        return;
    }

#if UART_RX_USE_DMA
    /* DMA 模式下 IDLE 由 HAL 的循环游标机制处理，这里不介入 */
#else
// 检测 IDLE 标志：一帧结束（总线空闲）才把 DMA 收到的数据推进 RxFIFO
    if ((block->UART_Handle.Instance->SR & USART_SR_IDLE) != 0U)
    {
        uint32_t received;

        block->RxIdleEvents++;

        /* 已收字节 = 本轮请求长度 - 剩余计数（HAL 每收一字节递减 RxXferCount） */
        received = (uint32_t)block->UART_Handle.RxXferSize -
                   (uint32_t)block->UART_Handle.RxXferCount;

        if ((received > 0U) && (received <= UART_RX_IT_SIZE))
        {
            UART_PublishRx(block, 0U, received);
        }

        /* 读 SR 再读 DR 清 IDLE（F4 唯一可靠方式；DR 里可能还有最后一个字节，
           但上面已按 RxXferCount 一并发布，不重复计算） */
        (void)block->UART_Handle.Instance->SR;
        (void)block->UART_Handle.Instance->DR;

        /* 重新挂起一轮中断接收 */
        block->UART_Handle.RxState = HAL_UART_STATE_READY;
        (void)HAL_UARTEx_ReceiveToIdle_IT(&block->UART_Handle,
                                          block->RxDmaBuffer, UART_RX_IT_SIZE);
    }
#endif
}
/**
  * @brief  初始化全部串口（DMA 循环接收 + FIFO + 双中断）
  * @note   USART1: PA9/PA10 115200（板载 CH9102F USB1）；USART2: PD5/PD6 9600（蓝牙）；
  *         UART5: PC12/PD2 460800（N10 雷达）；USART3: PD8/PD9 115200（板载 CH9102F USB3）。
  *         RX 中断源：DMA 半传输(HT)/全传输(TC) + 串口 IDLE；TX 中断源：DMA 发送完成(TC)。
  */
void UART_Init(void)
{
    UartBlock_T *block;
    uint32_t baud[COM_COUNT] = { 115200, 9600, 460800, 115200 };

    /* ---- 串口静态参数配置 ---- */
    block = &s_UartBlock[COM1];
    block->PortNumber = COM1;
    block->UART_Handle.Instance = USART1;
    block->UART_IRQn = USART1_IRQn;
    block->RxDMA_IRQn = DMA2_Stream2_IRQn;
    block->TxDMA_IRQn = DMA2_Stream7_IRQn;
    block->RxEnable = 1;
    block->TxEnable = 1;

    block = &s_UartBlock[COM2];
    block->PortNumber = COM2;
    block->UART_Handle.Instance = USART2;
    block->UART_IRQn = USART2_IRQn;
    block->RxDMA_IRQn = DMA1_Stream5_IRQn;
    block->TxDMA_IRQn = DMA1_Stream6_IRQn;
    block->RxEnable = 1;
    block->TxEnable = 1;

    block = &s_UartBlock[COM3];
    block->PortNumber = COM3;
    block->UART_Handle.Instance = UART5;
    block->UART_IRQn = UART5_IRQn;
    block->RxDMA_IRQn = DMA1_Stream0_IRQn;
    block->TxDMA_IRQn = DMA1_Stream7_IRQn;
    block->RxEnable = 1;
    block->TxEnable = 1;

    block = &s_UartBlock[COM4];
    block->PortNumber = COM4;
    block->UART_Handle.Instance = USART3;
    block->UART_IRQn = USART3_IRQn;
    block->RxDMA_IRQn = DMA1_Stream1_IRQn;
    block->TxDMA_IRQn = DMA1_Stream3_IRQn;
    block->RxEnable = 1;
    block->TxEnable = 1;

    /* ---- 逐个初始化 ---- */
    for (uint32_t i = 0; i < COM_COUNT; i++)
    {
        block = &s_UartBlock[i];

        FIFO_Init(&block->RxFIFO, block->RxBuffer, 1, UART_RX_FIFO_SIZE);
#if UART_TX_USE_BUFFER
        FIFO_Init(&block->TxFIFO, block->TxBuffer, 1, UART_TX_FIFO_SIZE);
        block->TxBusyFlag = 0U;
#endif

        BSP_USART_ClkEnable(block->UART_Handle.Instance);

        if (block->UART_Handle.Instance == USART1)
        {
            UART_GPIO_Init(GPIOA, GPIO_PIN_9, GPIO_PIN_10, GPIO_AF7_USART1);
            #if UART_RX_USE_DMA
            UART_RxDMA_Init(block, DMA2, DMA2_Stream2, DMA_CHANNEL_4);
#endif
            UART_TxDMA_Init(block, DMA2, DMA2_Stream7, DMA_CHANNEL_4);
        }
        else if (block->UART_Handle.Instance == USART2)
        {
            UART_GPIO_Init(GPIOD, GPIO_PIN_5, GPIO_PIN_6, GPIO_AF7_USART2);
            #if UART_RX_USE_DMA
            UART_RxDMA_Init(block, DMA1, DMA1_Stream5, DMA_CHANNEL_4);
#endif
            UART_TxDMA_Init(block, DMA1, DMA1_Stream6, DMA_CHANNEL_4);
        }
        else if (block->UART_Handle.Instance == UART5)
        {
            GPIO_InitTypeDef gpioInit = { 0 };

            /* UART5 TX=PC12, RX=PD2，分属两个 GPIO 端口 */
            BSP_GPIO_InitEx(GPIOC, GPIO_PIN_12, OUT_AF_PP, GPIO_AF8_UART5);
            BSP_GPIO_ClkEnable(GPIOD);
            gpioInit.Pin = GPIO_PIN_2;
            gpioInit.Mode = GPIO_MODE_AF_PP;
            gpioInit.Pull = GPIO_NOPULL;
            gpioInit.Speed = GPIO_SPEED_FREQ_HIGH;
            gpioInit.Alternate = GPIO_AF8_UART5;
            HAL_GPIO_Init(GPIOD, &gpioInit);
            #if UART_RX_USE_DMA
            UART_RxDMA_Init(block, DMA1, DMA1_Stream0, DMA_CHANNEL_4);
#endif
            UART_TxDMA_Init(block, DMA1, DMA1_Stream7, DMA_CHANNEL_4);
        }
        else if (block->UART_Handle.Instance == USART3)
        {
            /* USART3 TX=PD8, RX=PD9（第二颗 CH9102F） */
            UART_GPIO_Init(GPIOD, GPIO_PIN_8, GPIO_PIN_9, GPIO_AF7_USART3);
            #if UART_RX_USE_DMA
            UART_RxDMA_Init(block, DMA1, DMA1_Stream1, DMA_CHANNEL_4);
#endif
            UART_TxDMA_Init(block, DMA1, DMA1_Stream3, DMA_CHANNEL_4);
        }

        block->UART_Handle.Init.BaudRate = baud[i];
        block->UART_Handle.Init.WordLength = UART_WORDLENGTH_8B;
        block->UART_Handle.Init.StopBits = UART_STOPBITS_1;
        block->UART_Handle.Init.Parity = UART_PARITY_NONE;
        block->UART_Handle.Init.Mode = UART_MODE_TX_RX;
        block->UART_Handle.Init.HwFlowCtl = UART_HWCONTROL_NONE;
        block->UART_Handle.Init.OverSampling = UART_OVERSAMPLING_16;
        if (HAL_UART_Init(&block->UART_Handle) != HAL_OK)
        {
            Assert_Failed(__FILE__, __LINE__);
        }

        BSP_NVIC_Init(block->UART_IRQn, 1, 1);
#if UART_RX_USE_DMA
        BSP_NVIC_Init(block->RxDMA_IRQn, 2, 0);
#endif
        BSP_NVIC_Init(block->TxDMA_IRQn, 2, 0);

        block->InitFlag = 1U;

        /* 启动循环 DMA + IDLE 接收，之后由中断事件持续发布数据 */
        UART_StartReceive(block);
    }
}

/**
  * @brief  查询接收 FIFO 状态
  * @param  comX 串口端口
  * @retval 接收状态
  */
UartRxState_T UART_ProcessRx(UartPort_T comX)
{
    UartBlock_T *block = UART_FindBlockByPort(comX);

    if ((block == NULL) || (block->InitFlag == 0U))
    {
        return UART_RX_STATE_ERROR;
    }

    if (FIFO_GetLength(&block->RxFIFO) > 0U)
    {
        return UART_RX_STATE_HAS_DATA;
    }

    return UART_RX_STATE_COMPLETE;
}

/**
  * @brief  获取接收 FIFO 中待读取的字节数
  * @param  comX 串口端口
  * @retval 待读字节数，端口非法时返回 0
  */
uint32_t UART_GetRxLength(UartPort_T comX)
{
    UartBlock_T *block = UART_FindBlockByPort(comX);

    if ((block == NULL) || (block->InitFlag == 0U))
    {
        return 0U;
    }

    return FIFO_GetLength(&block->RxFIFO);
}

/**
  * @brief  从接收 FIFO 读取数据（主循环调用，与中断写入构成单生产者单消费者）
  * @param  comX 串口端口
  * @param  buffer 目标缓冲区
  * @param  maxLength 最大读取长度
  * @retval 实际读取字节数
  */
uint32_t UART_ReadRx(UartPort_T comX, uint8_t *buffer, uint32_t maxLength)
{
    UartBlock_T *block = UART_FindBlockByPort(comX);
    uint32_t length;
    uint32_t primask;

    if ((block == NULL) || (buffer == NULL) || (maxLength == 0U) || (block->InitFlag == 0U))
    {
        return 0U;
    }

    length = FIFO_GetLength(&block->RxFIFO);
    if (length > maxLength)
    {
        length = maxLength;
    }

    if (length == 0U)
    {
        return 0U;
    }

    primask = __get_PRIMASK();
    __disable_irq();
    length = FIFO_ReadBuffer(&block->RxFIFO, buffer, length);
    __set_PRIMASK(primask);

    return length;
}

#if UART_TX_USE_BUFFER
/**
  * @brief  从发送 FIFO 取一批数据并启动 DMA 发送
  * @param  comX 串口端口
  * @retval 发送状态
  * @note   启动后关闭 TX DMA 的 HT 中断：发送只需完成(TC)事件，半传输无意义
  */
UartTxState_T UART_ProcessTx(UartPort_T comX)
{
    UartBlock_T *block = UART_FindBlockByPort(comX);
    uint32_t length;
    uint32_t primask;
    UartTxState_T state;
    HAL_StatusTypeDef status;

    if ((block == NULL) || (block->InitFlag == 0U))
    {
        return UART_TX_STATE_ERROR;
    }

    /* 临界区：主循环与 TX DMA 完成中断都会调用本函数，必须保证 TxFIFO 单消费者，
       否则两处同时读 FIFO 并启动 DMA，会覆盖 TxDmaBuffer 导致发送内容错乱 */
    primask = __get_PRIMASK();
    __disable_irq();

    if (block->TxBusyFlag != 0U)
    {
        __set_PRIMASK(primask);
        return UART_TX_STATE_BUSY;
    }

    length = FIFO_GetLength(&block->TxFIFO);
    if (length == 0U)
    {
        __set_PRIMASK(primask);
        return UART_TX_STATE_COMPLETE;
    }

    if (length > UART_TX_DMA_SIZE)
    {
        length = UART_TX_DMA_SIZE;
    }

    if (FIFO_ReadBuffer(&block->TxFIFO, block->TxDmaBuffer, length) == 0U)
    {
        __set_PRIMASK(primask);
        return UART_TX_STATE_ERROR;
    }

    block->TxBusyFlag = 1U;
    if (block->transmitStartCallback != NULL)
    {
        block->transmitStartCallback(comX);
    }

    status = HAL_UART_Transmit_DMA(&block->UART_Handle, block->TxDmaBuffer, (uint16_t)length);
    __HAL_DMA_DISABLE_IT(&block->TxDMAHandle, DMA_IT_HT);

    if (status != HAL_OK)
    {
        /* 启动失败：本批数据已从 FIFO 取出，计入丢弃字节数并释放忙标志，让后续调用可重试 */
        block->TxBusyFlag = 0U;
        block->TxErrors++;
        block->TxDroppedBytes += length;
        state = UART_TX_STATE_ERROR;
    }
    else
    {
        state = (FIFO_GetLength(&block->TxFIFO) > 0U)
                ? UART_TX_STATE_HAS_DATA : UART_TX_STATE_BUSY;
    }

    __set_PRIMASK(primask);

    return state;
}
#endif

/**
  * @brief  串口发送字节数组（写入 FIFO，由 DMA 完成中断异步续发）
  * @param  comX 串口端口
  * @param  array 数据数组
  * @param  size 数据长度
  * @note   数据长于 TX FIFO 时自动分块入队；FIFO 满时驱动一次发送并限时等待腾出空间，
  *         超时仍未腾出才丢弃剩余数据并计入 TxDroppedBytes，避免静默整批丢弃
  */
void UART_SendArray(UartPort_T comX, uint8_t *array, uint16_t size)
{
    UartBlock_T *block = UART_FindBlockByPort(comX);
    uint32_t remaining = size;
    uint32_t offset = 0U;
    uint32_t chunk;
    uint32_t primask;
    uint32_t deadline;

    if ((block == NULL) || (array == NULL) || (size == 0U) || (block->InitFlag == 0U))
    {
        return;
    }

#if UART_TX_USE_BUFFER
    while (remaining > 0U)
    {
        chunk = FIFO_GetRemain(&block->TxFIFO);
        if (chunk > remaining)
        {
            chunk = remaining;
        }

        if (chunk == 0U)
        {
            /* 中断上下文不允许忙等：DMA 完成中断与串口中断同优先级、不能抢占，
               在中断里等待 FIFO 腾空会死锁（等不到 HAL_GetTick 前进），
               这里直接丢弃剩余数据并计数，交由调用方在前台重发。 */
            if (__get_IPSR() != 0U)
            {
                block->TxErrors++;
                block->TxDroppedBytes += remaining;
                return;
            }

            /* FIFO 满：先驱动一次 DMA，再限时等待 TX 完成中断腾出空间 */
            UART_ProcessTx(comX);
            deadline = HAL_GetTick() + 100U;
            while (FIFO_GetRemain(&block->TxFIFO) == 0U)
            {
                if ((int32_t)(HAL_GetTick() - deadline) >= 0)
                {
                    block->TxErrors++;
                    block->TxDroppedBytes += remaining;
                    return;
                }
            }
            continue;
        }

        primask = __get_PRIMASK();
        __disable_irq();
        (void)FIFO_WriteBuffer(&block->TxFIFO, &array[offset], chunk);
        __set_PRIMASK(primask);

        offset += chunk;
        remaining -= chunk;
        UART_ProcessTx(comX);
    }
#else
    HAL_UART_Transmit(&block->UART_Handle, array, size, 1000U);
#endif
}

/**
  * @brief  串口发送字符串（写入 FIFO）
  * @param  comX 串口端口
  * @param  string 字符串
  */
void UART_SendString(UartPort_T comX, const char *string)
{
    if (string != NULL)
    {
        UART_SendArray(comX, (uint8_t *)string, (uint16_t)strlen(string));
    }
}

/**
  * @brief  格式化输出到串口（写入 FIFO）
  * @param  comX 串口端口
  * @param  format 格式字符串
  * @note   变参列表由 UART_VaListPrintf 处理
  */
void UART_Printf(UartPort_T comX, const char *format, ...)
{
    va_list args;

    if (format == NULL)
    {
        return;
    }

    va_start(args, format);
    UART_VaListPrintf(comX, format, args);
    va_end(args);
}

/**
  * @brief  变参格式化输出到串口
  * @param  comX 串口端口
  * @param  format 格式字符串
  * @param  arg 变参列表
  */
void UART_VaListPrintf(UartPort_T comX, const char *format, va_list arg)
{
    char buffer[UART_BUFFER_SIZE];
    int length;

    if (format == NULL)
    {
        return;
    }

    length = vsnprintf(buffer, sizeof(buffer), format, arg);
    if (length > 0)
    {
        UART_SendString(comX, buffer);
    }
}

/**
  * @brief  立即发送字节数组（阻塞方式，不经过 FIFO）
  * @param  comX 串口端口
  * @param  array 数据数组
  * @param  size 数据长度
  */
void UART_SendArrayImm(UartPort_T comX, uint8_t *array, uint16_t size)
{
    UartBlock_T *block = UART_FindBlockByPort(comX);

    if ((block == NULL) || (array == NULL) || (size == 0U) || (block->InitFlag == 0U))
    {
        return;
    }

    HAL_UART_Transmit(&block->UART_Handle, array, size, 1000U);
}

/**
  * @brief  立即发送字符串（阻塞方式）
  * @param  comX 串口端口
  * @param  string 字符串
  */
void UART_SendStringImm(UartPort_T comX, const char *string)
{
    if (string != NULL)
    {
        UART_SendArrayImm(comX, (uint8_t *)string, (uint16_t)strlen(string));
    }
}

/**
  * @brief  立即格式化输出（阻塞方式）
  * @param  comX 串口端口
  * @param  format 格式字符串
  */
void UART_PrintfImm(UartPort_T comX, const char *format, ...)
{
    char buffer[UART_BUFFER_SIZE];
    va_list args;
    int length;

    if (format == NULL)
    {
        return;
    }

    va_start(args, format);
    length = vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);

    if (length > 0)
    {
        UART_SendStringImm(comX, buffer);
    }
}

/**
  * @brief  判断接收 FIFO 中是否包含指定数组
  * @param  comX 串口端口
  * @param  array 目标数组
  * @param  size 数组长度
  * @retval 1-包含，0-不包含
  */
uint8_t UART_IsReceivedArray(UartPort_T comX, uint8_t *array, uint16_t size)
{
    UartBlock_T *block = UART_FindBlockByPort(comX);

    if ((block == NULL) || (array == NULL) || (size == 0U))
    {
        return 0U;
    }

    return (uint8_t)FIFO_IsContains(&block->RxFIFO, array, size);
}

/**
  * @brief  判断接收 FIFO 中是否包含指定字符串
  * @param  comX 串口端口
  * @param  string 目标字符串
  * @retval 1-包含，0-不包含
  */
uint8_t UART_IsReceivedString(UartPort_T comX, const char *string)
{
    if (string == NULL)
    {
        return 0U;
    }

    return UART_IsReceivedArray(comX, (uint8_t *)string, (uint16_t)strlen(string));
}

/**
  * @brief  清空接收 FIFO
  * @param  comX 串口端口
  */
void UART_ClearRxFIFO(UartPort_T comX)
{
    UartBlock_T *block = UART_FindBlockByPort(comX);

    if (block != NULL)
    {
        FIFO_Clear(&block->RxFIFO);
    }
}

/**
  * @brief  清空发送 FIFO
  * @param  comX 串口端口
  */
void UART_ClearTxFIFO(UartPort_T comX)
{
    UartBlock_T *block = UART_FindBlockByPort(comX);

    if (block != NULL)
    {
#if UART_TX_USE_BUFFER
        FIFO_Clear(&block->TxFIFO);
#endif
    }
}

/**
  * @brief  修改串口波特率
  * @param  comX 串口端口
  * @param  newBaud 新波特率
  * @note   重配前先终止循环 DMA 接收，重配后重新启动
  */
void UART_SetBaudRate(UartPort_T comX, uint32_t newBaud)
{
    UartBlock_T *block = UART_FindBlockByPort(comX);

    if ((block == NULL) || (block->InitFlag == 0U))
    {
        return;
    }

    HAL_UART_AbortReceive(&block->UART_Handle);
    HAL_UART_DeInit(&block->UART_Handle);
    block->UART_Handle.Init.BaudRate = newBaud;
    if (HAL_UART_Init(&block->UART_Handle) != HAL_OK)
    {
        Assert_Failed(__FILE__, __LINE__);
    }
    UART_StartReceive(block);
}

/**
  * @brief  修改串口校验位
  * @param  comX 串口端口
  * @param  parity 校验位（UART_PARITY_NONE/EVEN/ODD）
  */
void UART_SetParity(UartPort_T comX, uint32_t parity)
{
    UartBlock_T *block = UART_FindBlockByPort(comX);

    if ((block == NULL) || (block->InitFlag == 0U))
    {
        return;
    }

    HAL_UART_AbortReceive(&block->UART_Handle);
    HAL_UART_DeInit(&block->UART_Handle);
    block->UART_Handle.Init.Parity = parity;
    if (HAL_UART_Init(&block->UART_Handle) != HAL_OK)
    {
        Assert_Failed(__FILE__, __LINE__);
    }
    UART_StartReceive(block);
}

/**
  * @brief  修改串口停止位
  * @param  comX 串口端口
  * @param  stopBits 停止位（UART_STOPBITS_1/2）
  */
void UART_SetStopBits(UartPort_T comX, uint32_t stopBits)
{
    UartBlock_T *block = UART_FindBlockByPort(comX);

    if ((block == NULL) || (block->InitFlag == 0U))
    {
        return;
    }

    HAL_UART_AbortReceive(&block->UART_Handle);
    HAL_UART_DeInit(&block->UART_Handle);
    block->UART_Handle.Init.StopBits = stopBits;
    if (HAL_UART_Init(&block->UART_Handle) != HAL_OK)
    {
        Assert_Failed(__FILE__, __LINE__);
    }
    UART_StartReceive(block);
}

/**
  * @brief  设置串口接收完成回调
  * @param  comX 串口端口
  * @param  finishCallback 回调函数指针
  */
void UART_SetReceiveFinishCallback(UartPort_T comX, UartReceiveCallback_T finishCallback)
{
    UartBlock_T *block = UART_FindBlockByPort(comX);

    if (block != NULL)
    {
        block->receiveFinishCallback = finishCallback;
    }
}

/**
  * @brief  设置串口发送开始回调
  * @param  comX 串口端口
  * @param  startCallback 回调函数指针
  */
void UART_SetTransmitStartCallback(UartPort_T comX, UartSimpleCallback_T startCallback)
{
    UartBlock_T *block = UART_FindBlockByPort(comX);

    if (block != NULL)
    {
        block->transmitStartCallback = startCallback;
    }
}

/**
  * @brief  设置串口发送完成回调
  * @param  comX 串口端口
  * @param  finishCallback 回调函数指针
  */
void UART_SetTransmitFinishCallback(UartPort_T comX, UartSimpleCallback_T finishCallback)
{
    UartBlock_T *block = UART_FindBlockByPort(comX);

    if (block != NULL)
    {
        block->transmitFinishCallback = finishCallback;
    }
}

/**
  * @brief  兼容旧接口：把外部数据写入接收 FIFO 并触发回调
  * @param  comX 串口端口
  * @param  buffer 数据缓冲区
  * @param  length 数据长度
  * @note   循环 DMA 架构下中断不再调用本函数，仅保留给外部手工注入数据使用
  */
void UART_RxCpltCallback(UartPort_T comX, uint8_t *buffer, uint32_t length)
{
    UartBlock_T *block = UART_FindBlockByPort(comX);

    if ((block == NULL) || (buffer == NULL) || (length == 0U))
    {
        return;
    }

    if (FIFO_WriteBuffer(&block->RxFIFO, buffer, length) == FIFO_OK)
    {
        block->RxBytes += length;
        if (block->receiveFinishCallback != NULL)
        {
            block->receiveFinishCallback(comX, buffer, length);
        }
    }
    else
    {
        block->RxDroppedBytes += length;
    }
}

/**
  * @brief  获取指定串口的 HAL 句柄（供中断服务程序调用）
  * @param  comX 串口端口
  * @retval UART 句柄指针，端口非法时返回 NULL
  */
UART_HandleTypeDef *UART_GetHandle(UartPort_T comX)
{
    UartBlock_T *block = UART_FindBlockByPort(comX);

    if (block != NULL)
    {
        return &block->UART_Handle;
    }

    return NULL;
}

/**
  * @brief  DMA 中断统一入口（由 stm32f4xx_it.c 的各 Stream IRQHandler 调用）
  * @param  stream DMA 流实例
  */
void UART_DMA_IRQHandler(DMA_Stream_TypeDef *stream)
{
    uint32_t i;

    if (stream == NULL)
    {
        return;
    }

    for (i = 0U; i < COM_COUNT; i++)
    {
        UartBlock_T *block = &s_UartBlock[i];

        if (block->InitFlag == 0U)
        {
            continue;
        }

        if (block->RxDMAHandle.Instance == stream)
        {
            HAL_DMA_IRQHandler(&block->RxDMAHandle);
            return;
        }
#if UART_TX_USE_BUFFER
        if (block->TxDMAHandle.Instance == stream)
        {
            HAL_DMA_IRQHandler(&block->TxDMAHandle);
            return;
        }
#endif
    }
}

/**
  * @brief  RX 事件回调：DMA 半传输/全传输 + 串口 IDLE 三类中断的统一入口
  * @param  huart UART 句柄
  * @param  size HAL 给出的事件位置（不使用，改用实时 DMA 游标）
  * @note   用 __HAL_DMA_GET_COUNTER 读取实时写指针，配合 RxDmaPosition 游标计算新增区间，
  *         可避免延迟的 HT 中断重放已发布的 IDLE 区间；循环 DMA 全程保持使能，不重启
  */
void HAL_UARTEx_RxEventCallback(UART_HandleTypeDef *huart, uint16_t size)
{
    UartBlock_T *block = UART_FindBlockByHandle(huart);
    HAL_UART_RxEventTypeTypeDef event;
    uint32_t primask;

    if (block == NULL)
    {
        return;
    }

    /* 统计事件来源，便于调试时确认 HT/TC/IDLE 三条中断链路都在工作 */
    event = HAL_UARTEx_GetRxEventType(huart);
    if (event == HAL_UART_RXEVENT_IDLE)
    {
        block->RxIdleEvents++;
    }
    else if (event == HAL_UART_RXEVENT_HT)
    {
        block->RxHalfEvents++;
    }
    else
    {
        block->RxFullEvents++;
    }

    primask = __get_PRIMASK();
    __disable_irq();

#if UART_RX_USE_DMA
    {
        /* 实时游标：循环 DMA 的 NDTR 是剩余计数，已写入字节数 = 容量 - 剩余 */
        uint32_t capacity = UART_RX_DMA_SIZE;
        uint32_t position = capacity - __HAL_DMA_GET_COUNTER(&block->RxDMAHandle);
        uint32_t previous = block->RxDmaPosition;

        if (position == capacity)
        {
            position = 0U;
        }

        if (position < previous)
        {
            /* 环绕：先发布缓冲区尾部，再从头部继续 */
            UART_PublishRx(block, previous, capacity - previous);
            previous = 0U;
        }
        if (position > previous)
        {
            UART_PublishRx(block, previous, position - previous);
        }
        block->RxDmaPosition = position;
    }
    /* 循环 DMA 保持使能，HT/TC/IDLE 之后都无需重启接收 */
#else
    /* 中断模式：size 是本轮收到的字节数。发布后必须重新挂起接收，
       否则下一次数据没人接（HAL 在 IDLE/TC 之后会把 RxState 置回 READY）。 */
    if (size > 0U)
    {
        UART_PublishRx(block, 0U, size);
    }
    __set_PRIMASK(primask);
    UART_StartReceive(block);
    return;
#endif

    __set_PRIMASK(primask);
}

/**
  * @brief  TX DMA 完成中断回调：清忙标志并从发送 FIFO 续发下一批
  * @param  huart UART 句柄
  */
void HAL_UART_TxCpltCallback(UART_HandleTypeDef *huart)
{
    UartBlock_T *block = UART_FindBlockByHandle(huart);

    if (block == NULL)
    {
        return;
    }

    {
        uint32_t primask = __get_PRIMASK();
        __disable_irq();
        block->TxBusyFlag = 0U;
        __set_PRIMASK(primask);
    }

    block->TxCompleteEvents++;
    block->TxBytes += block->UART_Handle.TxXferSize;

    if (block->transmitFinishCallback != NULL)
    {
        block->transmitFinishCallback(block->PortNumber);
    }
#if UART_TX_USE_BUFFER
    /* 在中断上下文续发下一段；UART_ProcessTx 内部临界区保证与主循环互斥 */
    UART_ProcessTx(block->PortNumber);
#endif
}

/**
  * @brief  HAL 串口错误回调（清除错误标志，必要时重启循环 DMA 接收）
  * @param  huart UART 句柄
  */
void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
    UartBlock_T *block = UART_FindBlockByHandle(huart);

    if (block == NULL)
    {
        return;
    }

    block->RxErrors++;
    if ((huart->ErrorCode & HAL_UART_ERROR_DMA) != 0U)
    {
        block->TxErrors++;
        block->TxBusyFlag = 0U;
    }

    __HAL_UART_CLEAR_PEFLAG(huart);
    __HAL_UART_CLEAR_FEFLAG(huart);
    __HAL_UART_CLEAR_NEFLAG(huart);
    __HAL_UART_CLEAR_OREFLAG(huart);

    if (huart->RxState == HAL_UART_STATE_READY)
    {
        UART_StartReceive(block);
    }
}
