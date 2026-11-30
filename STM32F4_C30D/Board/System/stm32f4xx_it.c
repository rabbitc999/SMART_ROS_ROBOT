#include "bsp_system.h"
#include "stm32f4xx_it.h"

/**
  * @brief  SysTick 中断服务程序（HAL 1ms 时基）
  */
void SysTick_Handler(void)
{
    HAL_IncTick();
}

/**
  * @brief  USART1 中断服务程序
  */
void USART1_IRQHandler(void)
{
    UART_IdleProcess(COM1);
    HAL_UART_IRQHandler(UART_GetHandle(COM1));
}

/**
  * @brief  USART2 中断服务程序
  */
void USART2_IRQHandler(void)
{
    UART_IdleProcess(COM2);
    HAL_UART_IRQHandler(UART_GetHandle(COM2));
}

/**
  * @brief  USART3 中断服务程序（第二路 USB 转串口）
  */
void USART3_IRQHandler(void)
{
    UART_IdleProcess(COM4);
    HAL_UART_IRQHandler(UART_GetHandle(COM4));
}

/**
  * @brief  UART5 中断服务程序
  */
void UART5_IRQHandler(void)
{
    UART_IdleProcess(COM3);
    HAL_UART_IRQHandler(UART_GetHandle(COM3));
}

/**
  * @brief  DMA1 Stream0 中断服务程序（UART5 RX）
  */
void DMA1_Stream0_IRQHandler(void)
{
    UART_DMA_IRQHandler(DMA1_Stream0);
}

/**
  * @brief  DMA1 Stream1 中断服务程序（USART3 RX）
  */
void DMA1_Stream1_IRQHandler(void)
{
    UART_DMA_IRQHandler(DMA1_Stream1);
}

/**
  * @brief  DMA1 Stream3 中断服务程序（USART3 TX）
  */
void DMA1_Stream3_IRQHandler(void)
{
    UART_DMA_IRQHandler(DMA1_Stream3);
}

/**
  * @brief  DMA1 Stream5 中断服务程序（USART2 RX）
  */
void DMA1_Stream5_IRQHandler(void)
{
    UART_DMA_IRQHandler(DMA1_Stream5);
}

/**
  * @brief  DMA1 Stream6 中断服务程序（USART2 TX）
  */
void DMA1_Stream6_IRQHandler(void)
{
    UART_DMA_IRQHandler(DMA1_Stream6);
}

/**
  * @brief  DMA1 Stream7 中断服务程序（UART5 TX）
  */
void DMA1_Stream7_IRQHandler(void)
{
    UART_DMA_IRQHandler(DMA1_Stream7);
}

/**
  * @brief  DMA2 Stream2 中断服务程序（USART1 RX）
  */
void DMA2_Stream2_IRQHandler(void)
{
    UART_DMA_IRQHandler(DMA2_Stream2);
}

/**
  * @brief  DMA2 Stream7 中断服务程序（USART1 TX）
  */
void DMA2_Stream7_IRQHandler(void)
{
    UART_DMA_IRQHandler(DMA2_Stream7);
}

/**
  * @brief  EXTI9_5 中断服务程序（EXTI7：后超声波 ECHO = PA7）
  * @note   与前超声波共用超声波驱动的统一中断入口
  */
void EXTI9_5_IRQHandler(void)
{
    Ultrasonic_EXTI_IRQHandler();
}

/**
  * @brief  EXTI15_10 中断服务程序（EXTI15：前超声波 ECHO = PD15）
  * @note   与前超声波共用超声波驱动的统一中断入口
  */
void EXTI15_10_IRQHandler(void)
{
    Ultrasonic_EXTI_IRQHandler();
}
