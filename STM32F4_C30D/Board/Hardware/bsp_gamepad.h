#ifndef __BSP_GAMEPAD_H
#define __BSP_GAMEPAD_H

#include "bsp_system.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * RC500 多模智控手柄 + BT10 主从一体蓝牙模块（手柄接收器）—— 只做接收
 *
 * 一、硬件连接
 *    BT10 插在板载 4P 蓝牙插座上，即 COM2 = USART2，PD5(TX)/PD6(RX)，9600 8N1。
 *    模块出厂为从机模式，单击模块上的小按键触发扫描配对，连上后模块 LED 长亮，
 *    此后手柄的摇杆与按键以 14 字节帧从模块 TX 连续输出，无需主机侧任何指令。
 *
 * 二、帧格式
 *    AA 55 0A | LX LY RX RY | LT_L LT_H | RT_L RT_H | KEY_L KEY_H | BCC
 *    BCC 为前面 13 字节逐字节异或。摇杆 0x00~0xFF，0x80 约中位；
 *    LT/RT 为 16 位小端，实际只出现 0x0000 与 0x00FF（开关量）；
 *    KEY 为 16 位小端位图，位定义见下方 GAMEPAD_KEY_xxx。
 *
 * 三、这一层只回答「手柄现在是什么状态」
 *    拼帧、校验、快照发布、链路超时都在这里；不含任何控制语义。
 *    哪个键管底盘、速度怎么映射、机械臂怎么动，全在 User/app_pad.c（APP 层）。
 *    这样换接收源（PS2、上位机转发、串口遥测）时只换这一层，车辆行为不用重写。
 *
 *    按键映射与操作说明见 doc/05-gamepad-control.md。
 *
 * 四、为什么解析放在中断里、控制放在任务里
 *    解析只做「拼帧 + 校验 + 发布快照」，进中断安全；速度映射与下发涉及底盘、
 *    舵机与灯光，必须放在 20 ms 的普通任务里，避免在中断里调用这些接口。
 */

/* ---------------- 串口帧（协议层） ---------------- */

#define GAMEPAD_FRAME_LENGTH        14U     /* 2 帧头 + 1 长度 + 10 载荷 + 1 校验 */
#define GAMEPAD_FRAME_HEAD1         0xAAU
#define GAMEPAD_FRAME_HEAD2         0x55U
#define GAMEPAD_FRAME_PAYLOAD_LEN   0x0AU

/* ---------------- 按键位掩码（协议层） ---------------- */

#define GAMEPAD_KEY_UP              0x0001U /* 左盘方向键上 */
#define GAMEPAD_KEY_DOWN            0x0002U /* 左盘方向键下 */
#define GAMEPAD_KEY_LEFT            0x0004U /* 左盘方向键左 */
#define GAMEPAD_KEY_RIGHT           0x0008U /* 左盘方向键右 */
#define GAMEPAD_KEY_START           0x0010U /* START */
#define GAMEPAD_KEY_SELECT          0x0020U /* MENU / SELECT */
#define GAMEPAD_KEY_L3              0x0040U /* 按下左摇杆 */
#define GAMEPAD_KEY_R3              0x0080U /* 按下右摇杆 */
#define GAMEPAD_KEY_LB              0x0100U /* 左肩键 */
#define GAMEPAD_KEY_RB              0x0200U /* 右肩键 */
#define GAMEPAD_KEY_HOME            0x0400U /* LOGO，RC500 不上报 */
#define GAMEPAD_KEY_FN              0x0800U /* FN，RC500 不上报 */
#define GAMEPAD_KEY_A               0x1000U /* A */
#define GAMEPAD_KEY_B               0x2000U /* B */
#define GAMEPAD_KEY_X               0x4000U /* X */
#define GAMEPAD_KEY_Y               0x8000U /* Y */

/* ---------------- 数值约定（协议层） ---------------- */

#define GAMEPAD_AXIS_CENTER         128     /* 摇杆中位 */

#define GAMEPAD_LINK_TIMEOUT_MS     100U    /* 超过此时间无有效帧判为掉线 */

/**
  * @brief  手柄状态快照：摇杆、扳机与按键位图
  */
typedef struct __GamepadState_T
{
    uint8_t  lx;    /* 左摇杆 X，0x80 中位 */
    uint8_t  ly;    /* 左摇杆 Y，0x80 中位，前推时减小 */
    uint8_t  rx;    /* 右摇杆 X */
    uint8_t  ry;    /* 右摇杆 Y */
    uint16_t lt;    /* 左扳机，0 或 255 */
    uint16_t rt;    /* 右扳机，0 或 255 */
    uint16_t keys;  /* 按键位图 */
} GamepadState_T;

/**
  * @brief  手柄链路统计信息（帧数、掉线等，诊断用）
  */
typedef struct __GamepadStats_T
{
    uint32_t validFrames; /* 通过校验的帧总数 */
    uint32_t rawBytes;    /* COM2 收到的原始字节数 */
    uint32_t bccErrors;   /* 校验失败次数 */
    uint32_t timeouts;    /* 掉线次数 */
} GamepadStats_T;

/**
  * @brief  初始化手柄接收串口与帧解析状态
  * @return 无返回值
  */
void    Gamepad_Init(void);
/**
  * @brief  轮询手柄：读走串口 FIFO 并判定链路是否超时
  * @return 1=链路正常，0=掉线
  */
uint8_t Gamepad_Poll(void);                       /* 每 20 ms 无条件调一次：读走 FIFO + 判掉线 */
/**
  * @brief  获取手柄按键与摇杆的一份自洽快照
  * @param  state 输出：手柄状态结构体
  * @return 1=有有效数据，0=无
  */
uint8_t Gamepad_GetState(GamepadState_T *state);  /* 取一份自洽快照；0 = 无数据 */
/**
  * @brief  判断手柄链路是否在线
  * @return 1=在线，0=掉线
  */
uint8_t Gamepad_IsLinkAlive(void);
/**
  * @brief  获取手柄帧统计信息（诊断用）
  * @param  stats 输出：统计结构体
  * @return 无返回值
  */
void    Gamepad_GetStats(GamepadStats_T *stats);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_GAMEPAD_H */
