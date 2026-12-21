#ifndef __BSP_PSTWO_H
#define __BSP_PSTWO_H

#include "bsp_system.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * @note 引脚冲突说明：
 *       PS2 手柄 CLK 使用 PE8，而新板 V1_1 的 LED 也使用 PE8。
 *       二者无法同时工作，默认 BSP_PS2_ENABLE = 0（禁用 PS2）。
 *       确认硬件上未使用 PE8 LED 后，将本宏改为 1 以启用 PS2 功能。
 */
#ifndef BSP_PS2_ENABLE
#define BSP_PS2_ENABLE 0
#endif

/* PS2 软件 SPI 引脚（按官方参考源码实现） */
#define PS2_DI_PORT     GPIOE
#define PS2_DI_PIN      GPIO_PIN_15 /* 数据输入 */
#define PS2_DO_PORT     GPIOE
#define PS2_DO_PIN      GPIO_PIN_12 /* 命令输出 */
#define PS2_CS_PORT     GPIOE
#define PS2_CS_PIN      GPIO_PIN_10 /* 片选 */
#define PS2_CLK_PORT    GPIOE
#define PS2_CLK_PIN     GPIO_PIN_8  /* 时钟，与 LED 冲突 */

/* 按键常量 */
#define PSB_SELECT      1U
#define PSB_L3          2U
#define PSB_R3          3U
#define PSB_START       4U
#define PSB_PAD_UP      5U
#define PSB_PAD_RIGHT   6U
#define PSB_PAD_DOWN    7U
#define PSB_PAD_LEFT    8U
#define PSB_L2          9U
#define PSB_R2          10U
#define PSB_L1          11U
#define PSB_R1          12U
#define PSB_GREEN       13U
#define PSB_RED         14U
#define PSB_BLUE        15U
#define PSB_PINK        16U

#define PSB_TRIANGLE    13U
#define PSB_CIRCLE      14U
#define PSB_CROSS       15U
#define PSB_SQUARE      16U

/* 摇杆模拟量在 g_Ps2Data 中的索引 */
#define PSS_RX          5U /* 右摇杆 X */
#define PSS_RY          6U /* 右摇杆 Y */
#define PSS_LX          7U /* 左摇杆 X */
#define PSS_LY          8U /* 左摇杆 Y */

/* 手柄数据缓冲区与按键状态（按下为 0，未按下为 1） */
extern uint8_t g_Ps2Data[9];
extern uint16_t g_Ps2Handkey;

/**
  * @brief  初始化 PS2 手柄接口（SPI 模拟时序）
  * @return 无返回值
  */
void PS2_Init(void);
/**
  * @brief  读取一帧 PS2 手柄数据
  * @return 无返回值
  */
void PS2_ReadData(void);
/**
  * @brief  获取 PS2 手柄按键状态
  * @return 按键状态位图
  */
uint8_t PS2_DataKey(void);
/**
  * @brief  获取 PS2 手柄指定通道的模拟量
  * @param  channel 模拟通道号
  * @return 该通道模拟值
  */
uint8_t PS2_AnalogData(uint8_t channel);
/**
  * @brief  获取 PS2 手柄红灯状态
  * @return 红灯状态值
  */
uint8_t PS2_RedLight(void);
/**
  * @brief  清除已缓存的 PS2 手柄数据
  * @return 无返回值
  */
void PS2_ClearData(void);
/**
  * @brief  重新握手并配置 PS2 手柄模式
  * @return 无返回值
  */
void PS2_SetInit(void);
/**
  * @brief  设置 PS2 手柄两个震动电机强度
  * @param  motor1 电机1 强度
  * @param  motor2 电机2 强度
  * @return 无返回值
  */
void PS2_Vibration(uint8_t motor1, uint8_t motor2);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_PSTWO_H */
