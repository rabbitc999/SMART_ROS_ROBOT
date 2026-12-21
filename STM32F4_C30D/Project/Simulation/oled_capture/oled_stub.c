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

/**
 * @brief  GPIO 初始化桩（宿主机空操作）
 * @param  port: 端口指针（不使用）
 * @param  pin: 引脚号
 * @param  mode: 模式
 * @retval 无
 */
void BSP_GPIO_Init(void *port, uint16_t pin, GPIO_MODE_T mode)
{
    (void)port; (void)pin; (void)mode;
}

/**
 * @brief  GPIO 复用初始化桩（宿主机空操作）
 * @param  port: 端口指针
 * @param  pin: 引脚号
 * @param  mode: 模式
 * @param  af: 复用功能号
 * @retval 无
 */
void BSP_GPIO_InitEx(void *port, uint16_t pin, GPIO_MODE_T mode, uint8_t af)
{
    (void)port; (void)pin; (void)mode; (void)af;
}

/**
 * @brief  GPIO 写桩（宿主机空操作）
 * @param  port: 端口指针
 * @param  pin: 引脚号
 * @param  level: 电平
 * @retval 无
 */
void BSP_GPIO_WritePin(void *port, uint16_t pin, uint8_t level)
{
    (void)port; (void)pin; (void)level;
}

/**
 * @brief  GPIO 读桩（宿主机恒返回高电平）
 * @param  port: 端口指针
 * @param  pin: 引脚号
 * @retval 恒为 1
 */
uint8_t BSP_GPIO_ReadPin(void *port, uint16_t pin)
{
    (void)port; (void)pin;
    return 1U;
}

/**
 * @brief  GPIO 翻转桩（宿主机空操作）
 * @param  port: 端口指针
 * @param  pin: 引脚号
 * @retval 无
 */
void BSP_GPIO_TogglePin(void *port, uint16_t pin)
{
    (void)port; (void)pin;
}

/**
 * @brief  GPIO 时钟使能桩（宿主机空操作）
 * @param  port: 端口指针
 * @retval 无
 */
void BSP_GPIO_ClkEnable(void *port)
{
    (void)port;
}

/**
 * @brief  定时器时钟使能桩（宿主机空操作）
 * @param  tim: 定时器指针
 * @retval 无
 */
void BSP_TIM_ClkEnable(void *tim)
{
    (void)tim;
}

/**
 * @brief  DWT 初始化桩（宿主机空操作）
 * @param  无
 * @retval 无
 */
void DWT_Init(void)
{
}

/**
 * @brief  微秒延时桩（宿主机空操作，不模拟时序）
 * @param  us: 微秒数
 * @retval 无
 */
void DWT_DelayUs(uint32_t us)
{
    (void)us;
}

/**
 * @brief  毫秒延时桩（宿主机空操作）
 * @param  ms: 毫秒数
 * @retval 无
 */
void DWT_DelayMs(uint32_t ms)
{
    (void)ms;
}

/**
 * @brief  内存填充（转发标准 memset）
 * @param  dst: 目标地址
 * @param  value: 填充字节值
 * @param  len: 字节数
 * @retval dst 指针
 */
void *Memory_Set(void *dst, int value, uint32_t len)
{
    return memset(dst, value, (size_t)len);
}

/**
 * @brief  断言失败处理：打印位置并触发陷阱中止
 * @param  file: 源文件名
 * @param  line: 行号
 * @retval 无
 */
void Assert_Failed(const char *file, uint32_t line)
{
    fprintf(stderr, "Assert failed: %s:%u\n", file, (unsigned)line);
    __builtin_trap();
}
