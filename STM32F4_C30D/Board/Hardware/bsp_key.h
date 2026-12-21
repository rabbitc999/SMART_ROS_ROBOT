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
/**
  * @brief  按键 ADC 电压档位枚举，用于区分不同按键
  */
typedef enum __KeyVolatge_T KeyVolatge_T;
/**
  * @brief  按键事件类型枚举
  */
typedef enum __KeyEvent_T KeyEvent_T;
/**
  * @brief  按键状态枚举
  */
typedef enum __KeyState_T KeyState_T;
/**
  * @brief  按键状态机前向声明
  */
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
/**
  * @brief  四路用户按键编号枚举（MODE/ENTER/UP/DOWN）
  */
typedef enum
{
    KEY_MODE = 0, /* PC3：模式键，默认开双击 */
    KEY_ENTER,    /* PC5：确认键 */
    KEY_UP,       /* PC2：上键，默认开连击 */
    KEY_DOWN,     /* PC1：下键，默认开连击 */
    KEY_NUMBER    /* 按键总数，用于数组边界判断 */
} KeyEnum_T;

/**
  * @brief  初始化按键扫描（GPIO + 状态机）
  * @return 无返回值
  */
void Key_Init(void);
/**
  * @brief  读取按键 ADC 电压以区分不同按键
  * @param  key 按键编号
  * @return 按键对应的电压档位
  */
KeyVolatge_T Key_GetVoltage(KeyEnum_T key);
/**
  * @brief  按键扫描节拍，由定时器周期调用以推进状态机
  * @return 无返回值
  */
void Key_Tick(void);
/**
  * @brief  获取指定按键内部状态机句柄
  * @param  key 按键编号
  * @return 指向按键状态机的指针
  */
KeySM_T *Key_GetSm(KeyEnum_T key);

/**
  * @brief  注册按键抬起回调
  * @param  key 按键编号
  * @param  callback 回调函数指针
  * @return 无返回值
  */
void Key_SetUpCallback(KeyEnum_T key, void (*callback)(void));
/**
  * @brief  注册按键按下回调
  * @param  key 按键编号
  * @param  callback 回调函数指针
  * @return 无返回值
  */
void Key_SetDownCallback(KeyEnum_T key, void (*callback)(void));
/**
  * @brief  注册按键单击回调
  * @param  key 按键编号
  * @param  callback 回调函数指针
  * @return 无返回值
  */
void Key_SetClickCallback(KeyEnum_T key, void (*callback)(void));
/**
  * @brief  注册按键长按回调
  * @param  key 按键编号
  * @param  callback 回调函数指针
  * @return 无返回值
  */
void Key_SetLongCallback(KeyEnum_T key, void (*callback)(void));
/**
  * @brief  注册按键双击回调
  * @param  key 按键编号
  * @param  callback 回调函数指针
  * @return 无返回值
  */
void Key_SetDoubleClickCallback(KeyEnum_T key, void (*callback)(void));
/**
  * @brief  注册按键连击回调
  * @param  key 按键编号
  * @param  callback 回调函数指针
  * @return 无返回值
  */
void Key_SetRepeatCallback(KeyEnum_T key, void (*callback)(void));
/**
  * @brief  注册按键空闲回调
  * @param  key 按键编号
  * @param  callback 回调函数指针
  * @return 无返回值
  */
void Key_SetIdleCallback(KeyEnum_T key, void (*callback)(void));

/**
  * @brief  查询按键是否发生单击（读后自动清零）
  * @param  key 按键编号
  * @return 1=发生单击，0=无
  */
uint8_t Key_IsClicked(KeyEnum_T key);
/**
  * @brief  查询按键是否发生双击（读后自动清零）
  * @param  key 按键编号
  * @return 1=发生双击，0=无
  */
uint8_t Key_IsDoubleClicked(KeyEnum_T key);
/**
  * @brief  查询按键是否发生长按（读后自动清零）
  * @param  key 按键编号
  * @return 1=发生长按，0=无
  */
uint8_t Key_IsLongPressed(KeyEnum_T key);
/**
  * @brief  查询按键是否发生连击（读后自动清零）
  * @param  key 按键编号
  * @return 1=发生连击，0=无
  */
uint8_t Key_IsRepeated(KeyEnum_T key);
/**
  * @brief  查询按键是否发生指定事件（读后自动清零）
  * @param  key 按键编号
  * @param  event 事件类型
  * @return 1=发生该事件，0=无
  */
uint8_t Key_HasEvent(KeyEnum_T key, KeyEvent_T event);
/**
  * @brief  查询按键是否有任意动作事件
  * @param  key 按键编号
  * @return 1=有动作，0=无
  */
uint8_t Key_IsAction(KeyEnum_T key);
/**
  * @brief  查询是否有任意按键被按下
  * @return 1=有按键按下，0=无
  */
uint8_t Key_IsAnyKeyPressed(void);

/**
  * @brief  清除按键的指定事件标志
  * @param  key 按键编号
  * @param  event 事件类型
  * @return 无返回值
  */
void Key_ClearEvent(KeyEnum_T key, KeyEvent_T event);
/**
  * @brief  复位指定按键的状态机
  * @param  key 按键编号
  * @return 无返回值
  */
void Key_ResetState(KeyEnum_T key);
/**
  * @brief  手动置位按键的指定事件标志
  * @param  key 按键编号
  * @param  event 事件类型
  * @return 无返回值
  */
void Key_SetEvent(KeyEnum_T key, KeyEvent_T event);
/**
  * @brief  清除全部按键的所有事件
  * @return 无返回值
  */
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

/**
  * @brief  获取指定按键的统计信息
  * @param  key 按键编号
  * @param  stat 输出：统计结构体
  * @return 无返回值
  */
void Key_GetStat(KeyEnum_T key, KeyStat_T *stat);
/**
  * @brief  复位全部按键统计信息
  * @return 无返回值
  */
void Key_ResetStat(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_KEY_H */
