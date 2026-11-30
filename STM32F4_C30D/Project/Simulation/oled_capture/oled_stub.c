/**
  * @file oled_stub.c
  * @brief OLED 像素导出的宿主机桩：把 BSP 的 GPIO / DWT / 内存工具换成空实现
  *
  * 目的：让固件里真实的 Board/Hardware/bsp_oled.c 能在 PC 上编译，
  * 与 User/gui.c、User/gui_page.c 一起链接，渲染出真实界面。
  *
  * 这里**不模拟 SPI 时序**——导出的是 s_OledGram 显存内容，不是总线波形。
  * 所以 GPIO 桩全部空操作，DWT 延时直接返回。
  */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "bsp_periph.h"
#include "bsp_dwt.h"

/* 假端口数组：GPIO 桩不解引用，只要有非空地址即可 */
uint8_t g_HostFakeGpioPort[16] = { 0 };

void BSP_GPIO_Init(void *port, uint16_t pin, GPIO_MODE_T mode)
{
    (void)port; (void)pin; (void)mode;
}

void BSP_GPIO_InitEx(void *port, uint16_t pin, GPIO_MODE_T mode, uint8_t af)
{
    (void)port; (void)pin; (void)mode; (void)af;
}

void BSP_GPIO_WritePin(void *port, uint16_t pin, uint8_t level)
{
    (void)port; (void)pin; (void)level;
}

uint8_t BSP_GPIO_ReadPin(void *port, uint16_t pin)
{
    (void)port; (void)pin;
    return 1U;
}

void BSP_GPIO_TogglePin(void *port, uint16_t pin)
{
    (void)port; (void)pin;
}

void BSP_GPIO_ClkEnable(void *port)
{
    (void)port;
}

void BSP_TIM_ClkEnable(void *tim)
{
    (void)tim;
}

void DWT_Init(void)
{
}

void DWT_DelayUs(uint32_t us)
{
    (void)us;
}

void DWT_DelayMs(uint32_t ms)
{
    (void)ms;
}

void *Memory_Set(void *dst, int value, uint32_t len)
{
    return memset(dst, value, (size_t)len);
}

void Assert_Failed(const char *file, uint32_t line)
{
    fprintf(stderr, "Assert failed: %s:%u\n", file, (unsigned)line);
    __builtin_trap();
}
