#ifndef __APP_PAD_H
#define __APP_PAD_H

#include "bsp_system.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * 手柄遥控的应用层（APP）
 *
 * 一、分工
 *    Board/Hardware/bsp_gamepad.c   只做接收：拼帧、BCC、发布快照、链路健康。
 *                                   它不知道哪个键该干什么，也不知道底盘存在。
 *    本文件                          把快照翻译成动作：解锁状态机、底盘 v/w、
 *                                   机械臂 x/z、夹爪、爪旋转、前照灯。
 *
 *    所以「按 Y 夹爪夹紧」这类规则改在这里，不要往驱动里塞：驱动里多一行业务
 *    判断，下次换接收方式（PS2、串口遥测、上位机转发）就得跟着改一遍。
 *
 * 二、解锁状态机
 *    上电 NO_LINK -> 收到帧 IDLE -> 单击 SELECT ARMED（3 秒窗口）
 *    -> 窗口内左摇杆前推 ACTIVE -> SELECT / START / 掉线 / 安全闸关闭 回 IDLE
 *
 *    默认不生效是硬要求：上电瞬间摇杆可能停在偏位，直接生效车会自己走。
 *
 * 三、按键映射（完整操作说明见 doc/05-gamepad-control.md）
 *    底盘   左摇杆前后 = 线速度，右摇杆左右 = 角速度
 *           X 刹车、B 油门，优先级 刹车 > 油门 > 摇杆
 *    机械臂 LT / LB = 末端 x 减 / 增，RT / RB = 末端 z 降 / 升
 *           A 松动（夹爪置 0 %）、Y 夹取（置 75 %）
 *           方向键 左 / 右 = 爪旋转 -/+ 3 度
 *    灯光   方向键 上 / 下 = 前照灯亮度 +10 % / -10 %
 *    后照灯（WS2812）不在这里：它由 bsp_rearlight 的 auto 模式按车速与转向自己刷。
 *
 * 四、为什么速度上限与目标值放在应用层
 *    它们是「这辆车怎么开」的参数，不是「手柄怎么收数据」的参数；
 *    换一个接收源时这些值仍然有效，所以跟着映射逻辑一起留在 APP 层。
 */

/* ---------------- 输入标定（应用层语义，驱动层不认识） ---------------- */

#define PAD_AXIS_DEADZONE       25U      /* 摇杆中位死区，约 ±10 % 行程 */
#define PAD_FORWARD_THRESHOLD   105U     /* LY 小于此值视为已前推，用于解锁 */
#define PAD_TRIGGER_THRESHOLD   128U     /* 扳机超过此值视为按下（实际只出 0 与 255） */

#define PAD_UNLOCK_WINDOW_MS    3000U    /* SELECT 之后允许前推解锁的窗口 */

/* 遥控默认速度上限，可在运行时用 pad speed 命令调整 */
#define PAD_DEFAULT_MAX_LINEAR  0.50f    /* m/s */
#define PAD_DEFAULT_MAX_ANGULAR 1.50f    /* rad/s */

/*
 * 机械臂与灯光的步进节奏（20 ms 一拍的普通任务里按时间分频执行）
 *
 *   x / z      每 100 ms 走 1 mm   -> 10 mm/s，是「点动对位」的速度：
 *                                   x 全行程 285 mm 要 29 秒，图的是准不是快
 *   爪旋转     每 100 ms 走 3 度   -> 约 30 度/s，全程 -90~90 走 6 秒
 *   夹爪       A/Y 直接置 0 % / 75 %，一步到位，不做步进
 *   前照灯     每 150 ms 走 10 %   -> 约 66 %/s，全暗到全亮 1.5 秒
 *
 * 步进值调大能让动作更快，但机械臂是 3 个舵机联动，单步超过 10 mm 时
 * 逆解挑选的姿态档位会跳变，看起来是「一动就换个姿势」，不建议放大。
 */
#define PAD_ARM_STEP_MM         5.0f
#define PAD_ARM_STEP_MS         100U
#define PAD_WRIST_STEP_DEG      3.0f
#define PAD_WRIST_STEP_MS       100U
#define PAD_GRIPPER_STEP_MS     100U     /* 夹爪按键的重新下发节拍（值一步到位） */
#define PAD_LIGHT_STEP_PCT      10U
#define PAD_LIGHT_STEP_MS       150U

/**
 * @brief 手柄遥控状态机：无链路 / 空闲 / 已解锁待前推 / 生效
 */
/* 遥控状态，供命令与显示使用 */
typedef enum __AppPadMode_T
{
    APP_PAD_MODE_NO_LINK = 0, /* 没有收到数据（或刚掉线） */
    APP_PAD_MODE_IDLE,        /* 有数据但遥控未解锁 */
    APP_PAD_MODE_ARMED,       /* 已按 SELECT，等待前推解锁 */
    APP_PAD_MODE_ACTIVE       /* 遥控生效 */
} AppPadMode_T;

/**
 * @brief  手柄遥控应用层初始化
 * @param  无
 * @retval 无
 */
void          AppPad_Init(void);
/**
 * @brief  手柄遥控周期任务（普通任务每 20 ms 调用，读快照并翻译动作）
 * @param  无
 * @retval 无
 */
void          AppPad_Step(void);          /* 普通任务每 20 ms 调用 */
/**
 * @brief  读取当前遥控解锁状态
 * @param  无
 * @retval 遥控状态枚举
 */
AppPadMode_T  AppPad_GetMode(void);
/**
 * @brief  遥控是否已生效（ACTIVE 状态）
 * @param  无
 * @retval 1 生效；0 未生效
 */
uint8_t       AppPad_IsEnabled(void);
/**
 * @brief  是否已解锁但要求摇杆先回中位
 * @param  无
 * @retval 1 需要回中；0 否
 */
uint8_t       AppPad_NeedCenter(void);    /* 1 = 已解锁但要求摇杆先回中 */
/**
 * @brief  禁用遥控并回到空闲状态（退出遥控接管）
 * @param  无
 * @retval 无
 */
void          AppPad_Disable(void);
/**
 * @brief  设置遥控的线速度与角速度上限（pad speed 命令调用）
 * @param  linearMps: 线速度上限 m/s
 * @param  angularRps: 角速度上限 rad/s
 * @retval 无
 */
void          AppPad_SetSpeedLimit(float linearMps, float angularRps);
/**
 * @brief  读取遥控线速度上限
 * @retval 线速度上限 m/s
 */
float         AppPad_GetMaxLinear(void);
/**
 * @brief  读取遥控角速度上限
 * @retval 角速度上限 rad/s
 */
float         AppPad_GetMaxAngular(void);
/**
 * @brief  读取当前遥控输出的线速度目标
 * @retval 线速度 m/s
 */
float         AppPad_GetTargetLinear(void);
/**
 * @brief  读取当前遥控输出的角速度目标
 * @retval 角速度 rad/s
 */
float         AppPad_GetTargetAngular(void);

#ifdef __cplusplus
}
#endif

#endif /* __APP_PAD_H */
