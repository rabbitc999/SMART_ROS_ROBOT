#ifndef __BSP_KEY_H
#define __BSP_KEY_H

#include "bsp_system.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 前置声明：状态机的真实定义在 bsp_key_sm.h。
   这里必须用前置声明而不是 include —— 实测直接 include 会形成
   bsp_key_sm.h -> bsp_system.h -> bsp_key.h -> bsp_key_sm.h 的环形包含，
   由于头文件保护，第二圈进来时枚举还没定义，编译报 unknown type name。
   因此调用方如果需要 KEY_VOLATGE_PRESSED 等枚举值，请自行 #include "bsp_key_sm.h"。 */
typedef enum __KeyVolatge_T KeyVolatge_T;
typedef enum __KeyEvent_T KeyEvent_T;
typedef enum __KeyState_T KeyState_T;
typedef struct __KeySM_T KeySM_T;

/*
 * 四路用户按键（2026-11-28：移植 H743 按键状态机 + 引脚/名称两次校正）
 *
 * 硬件：四路均为 GPIOC 上的上拉输入，低电平有效。
 * 引脚对应（2026-11-28 二次更正）：MODE=PC3、ENTER=PC5、UP=PC2、DOWN=PC1。
 * 逻辑：每个键配一个独立状态机（bsp_key_sm.c），支持
 *       单击 / 双击 / 长按 / 连击（repeat），主循环周期调用 Key_Tick() 推动。
 *
 * 与旧实现（Key4_Scan 下降沿单次触发）的区别：
 *   - 有 20ms 消抖，不再靠"读一次就判定"
 *   - 长按、双击、连击都是状态机输出的事件，不需要应用层自己数时间
 *   - 每个键可以单独设置 双击/连击 使能，互不影响
 */
typedef enum
{
    KEY_MODE = 0, /* PC3：模式键，默认开双击 */
    KEY_ENTER,    /* PC5：确认键 */
    KEY_UP,       /* PC2：上键，默认开连击 */
    KEY_DOWN,     /* PC1：下键，默认开连击 */
    KEY_NUMBER    /* 按键总数，用于数组边界判断 */
} KeyEnum_T;

void Key_Init(void);
KeyVolatge_T Key_GetVoltage(KeyEnum_T key);
void Key_Tick(void);
KeySM_T *Key_GetSm(KeyEnum_T key);

void Key_SetUpCallback(KeyEnum_T key, void (*callback)(void));
void Key_SetDownCallback(KeyEnum_T key, void (*callback)(void));
void Key_SetClickCallback(KeyEnum_T key, void (*callback)(void));
void Key_SetLongCallback(KeyEnum_T key, void (*callback)(void));
void Key_SetDoubleClickCallback(KeyEnum_T key, void (*callback)(void));
void Key_SetRepeatCallback(KeyEnum_T key, void (*callback)(void));
void Key_SetIdleCallback(KeyEnum_T key, void (*callback)(void));

uint8_t Key_IsClicked(KeyEnum_T key);
uint8_t Key_IsDoubleClicked(KeyEnum_T key);
uint8_t Key_IsLongPressed(KeyEnum_T key);
uint8_t Key_IsRepeated(KeyEnum_T key);
uint8_t Key_HasEvent(KeyEnum_T key, KeyEvent_T event);
uint8_t Key_IsAction(KeyEnum_T key);
uint8_t Key_IsAnyKeyPressed(void);

void Key_ClearEvent(KeyEnum_T key, KeyEvent_T event);
void Key_ResetState(KeyEnum_T key);
void Key_SetEvent(KeyEnum_T key, KeyEvent_T event);
void Key_ClearAll(void);

/* 按键事件累计统计：由 Key_Tick() 在事件产生时累加，
   不消费 Key_Is*() 的事件标志，所以显示/查询不会吞掉真实事件 */
typedef struct
{
    uint16_t click;     /* 单击次数 */
    uint16_t dblClick;  /* 双击次数 */
    uint16_t longPress; /* 长按次数 */
    uint16_t repeat;    /* 连击(重复)次数 */
} KeyStat_T;

void Key_GetStat(KeyEnum_T key, KeyStat_T *stat);
void Key_ResetStat(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_KEY_H */
