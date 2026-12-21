#ifndef __BSP_REARLIGHT_H
#define __BSP_REARLIGHT_H

#include "bsp_system.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * 尾灯：PC7 上两颗级联 WS2812，左边是第一颗、右边是第二颗（编号与 H743 版一致）。
 *
 * 自动模式的判定门限、闪灯节奏、配色全部照搬 H743 工程 car.c 里的
 * Car_LightStateMachine()：20ms 一拍，20 拍（400ms）翻一次，
 * 转向侧黄灯、倒车两灯红、两者同时出现时转向侧黄另一侧红。
 * 额外加一条：急停锁存时两颗常红不闪，兼作危险警示灯。
 */

/* 灯位编号：级联链顺序 */
#define REAR_LIGHT_LEFT_ID      0U
#define REAR_LIGHT_RIGHT_ID     1U

/* 亮度上限（百分比） */
#define REAR_LIGHT_BRIGHT_MAX   100U

/* 自动模式门限：|w| > 0.45 rad/s（约 25 度/秒）算转向；v <= -0.09 m/s 算倒车 */
#define REAR_LIGHT_TURN_RPS     0.45f
#define REAR_LIGHT_BACK_MPS     (-0.09f)

/* 闪灯节奏：20ms 一拍，20 拍 = 400ms，与 H743 版 updateTime 一致 */
#define REAR_LIGHT_BLINK_TICKS  20U

/**
  * @brief  后照灯工作模式枚举：off / auto / custom
  */
typedef enum __RearLightMode_T
{
    REAR_LIGHT_MODE_OFF = 0,   /* 常灭 */
    REAR_LIGHT_MODE_AUTO,      /* 自动：转向闪烁 + 倒车刹车灯 */
    REAR_LIGHT_MODE_CUSTOM     /* 自定义：串口指定颜色常亮 */
} RearLightMode_T;

/**
  * @brief  初始化后照灯（WS2812），默认熄灭
  * @return 无返回值
  */
void            RearLight_Init(void);
/**
  * @brief  后照灯状态机节拍，由 20 ms 任务调用
  * @return 无返回值
  */
void            RearLight_Tick(void);              /* 20ms 任务调用 */
/**
  * @brief  设置后照灯工作模式（off/auto/custom）
  * @param  mode 目标模式
  * @return 无返回值
  */
void            RearLight_SetMode(RearLightMode_T mode);
/**
  * @brief  获取后照灯当前工作模式
  * @return 当前工作模式
  */
RearLightMode_T RearLight_GetMode(void);
/**
  * @brief  设置后照灯亮度百分比
  * @param  percent 亮度百分比，0~100
  * @return 无返回值
  */
void            RearLight_SetBrightness(uint8_t percent);
/**
  * @brief  获取后照灯亮度百分比
  * @return 亮度百分比，0~100
  */
uint8_t         RearLight_GetBrightness(void);
/**
  * @brief  设置自定义颜色分量并切到 custom 模式
  * @param  r 红色分量，0~255
  * @param  g 绿色分量，0~255
  * @param  b 蓝色分量，0~255
  * @return 无返回值
  */
void            RearLight_SetColor(uint8_t r, uint8_t g, uint8_t b);
/**
  * @brief  读取当前颜色分量
  * @param  r 输出：红色分量
  * @param  g 输出：绿色分量
  * @param  b 输出：蓝色分量
  * @return 无返回值
  */
void            RearLight_GetColor(uint8_t *r, uint8_t *g, uint8_t *b);
/**
  * @brief  把后照灯模式转换为中文名称
  * @param  mode 目标模式
  * @return 模式对应的名称字符串
  */
const char     *RearLight_ModeName(RearLightMode_T mode);
/**
  * @brief  把字符串解析为后照灯模式
  * @param  text 模式名称字符串
  * @param  mode 输出：解析得到的模式
  * @return 1=解析成功，0=无法识别
  */
uint8_t         RearLight_ParseMode(const char *text, RearLightMode_T *mode);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_REARLIGHT_H */
