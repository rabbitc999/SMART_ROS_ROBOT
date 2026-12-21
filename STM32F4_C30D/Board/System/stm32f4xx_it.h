#ifndef __STM32F4XX_IT_H
#define __STM32F4XX_IT_H

#ifdef __cplusplus
extern "C" {
#endif

/**
  * @brief  SysTick 系统节拍中断服务例程
  * @return 无返回值
  */
void SysTick_Handler(void);
/**
  * @brief  USART1（COM1）中断服务例程，转交串口公共处理
  * @return 无返回值
  */
void USART1_IRQHandler(void);
/**
  * @brief  USART2（COM2，手柄接收）中断服务例程
  * @return 无返回值
  */
void USART2_IRQHandler(void);
/**
  * @brief  USART3（COM4）中断服务例程
  * @return 无返回值
  */
void USART3_IRQHandler(void);
/**
  * @brief  UART5（COM3，预留雷达）中断服务例程
  * @return 无返回值
  */
void UART5_IRQHandler(void);
/**
  * @brief  DMA1 Stream0 中断服务例程（USART3 RX）
  * @return 无返回值
  */
void DMA1_Stream0_IRQHandler(void);
/**
  * @brief  DMA1 Stream1 中断服务例程（USART3 TX）
  * @return 无返回值
  */
void DMA1_Stream1_IRQHandler(void);
/**
  * @brief  DMA1 Stream3 中断服务例程（USART2 TX）
  * @return 无返回值
  */
void DMA1_Stream3_IRQHandler(void);
/**
  * @brief  DMA1 Stream5 中断服务例程（USART1 RX）
  * @return 无返回值
  */
void DMA1_Stream5_IRQHandler(void);
/**
  * @brief  DMA1 Stream6 中断服务例程（USART1 TX）
  * @return 无返回值
  */
void DMA1_Stream6_IRQHandler(void);
/**
  * @brief  DMA1 Stream7 中断服务例程（USART2 RX / USART6）
  * @return 无返回值
  */
void DMA1_Stream7_IRQHandler(void);
/**
  * @brief  DMA2 Stream2 中断服务例程（USART1 RX 备用）
  * @return 无返回值
  */
void DMA2_Stream2_IRQHandler(void);
/**
  * @brief  DMA2 Stream7 中断服务例程（USART6 TX）
  * @return 无返回值
  */
void DMA2_Stream7_IRQHandler(void);
/**
  * @brief  EXTI9_5 外部中断服务例程（超声波回波捕获）
  * @return 无返回值
  */
void EXTI9_5_IRQHandler(void);
/**
  * @brief  EXTI15_10 外部中断服务例程
  * @return 无返回值
  */
void EXTI15_10_IRQHandler(void);

#ifdef __cplusplus
}
#endif

#endif /* __STM32F4XX_IT_H */
