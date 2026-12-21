#ifndef __BSP_MOTOR_H
#define __BSP_MOTOR_H

#include "bsp_system.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * C/D 电机宏屏蔽（2026-11-28 用户确认：本项目只用 A/B 两台电机）
 *
 * MOTOR_CD_ENABLE = 0 时：
 *   - C/D 的 8 个 GPIO 不初始化，TIM1 不使能，CCR 一个都不写；
 *   - 整段代码被预处理器删掉，既不占 Flash，也不占引脚；
 *   - 此时对 MOTOR_C / MOTOR_D 的任何调用都变成空操作。
 * MOTOR_CD_ENABLE = 1 时：恢复四轮驱动。
 *
 * 注意：TIM1 只服务 C/D，屏蔽后连 TIM1 时钟都不开。以后若想把 TIM1
 * 挪作他用（比如补 PWM 通道），不要直接改成 1，否则会抢定时器。
 * 用 #ifndef 是为了允许编译命令行 -DMOTOR_CD_ENABLE=1 临时打开。
 */
#ifndef MOTOR_CD_ENABLE
#define MOTOR_CD_ENABLE 0
#endif

/* 电机选择枚举，与 H743 工程保持一致 */
/**
  * @brief  电机选择枚举，对应 A/B/C/D 四路
  */
typedef enum __MotorSelect_T
{
    MOTOR_A,
    MOTOR_B,
    MOTOR_C,
    MOTOR_D,
    MOTOR_COUNT
} MotorSelect_T;

/* 电机控制模式枚举，与 H743 工程保持一致 */
/**
  * @brief  电机驱动模式枚举（单输入 / 双输入）
  */
typedef enum __MotorMode_T
{
    MOTOR_MODE_UNIPOLAR_NO_EN,   /* 单极性，无使能脚（DIR + PWM） */
    MOTOR_MODE_UNIPOLAR_WITH_EN, /* 单极性，带使能脚（DIR + EN + PWM） */
    MOTOR_MODE_DUAL_INPUT,       /* 双输入/TB6612 模式（IN1/DIR + IN2/EN + PWM） */
    MOTOR_MODE_BIPOLAR           /* 双极性控制（EN 使能 + PWM，DIR 无效） */
} MotorMode_T;

extern uint8_t g_MotorEnableFlag;

/**
  * @brief  初始化电机驱动：方向引脚与 PWM 定时器
  * @return 无返回值
  */
void Motor_Init(void);
/**
  * @brief  设置指定电机的 PWM 占空比（经统一安全闸门）
  * @param  index 电机编号
  * @param  pwm 占空比，带符号表示方向
  * @return 无返回值
  */
void Motor_SetPWM(MotorSelect_T index, int16_t pwm);
/**
  * @brief  以百分比形式设置电机输出
  * @param  index 电机编号
  * @param  percent 输出百分比
  * @return 限幅后的实际占空比
  */
int16_t Motor_SetPercent(MotorSelect_T index, float percent);
/**
  * @brief  设置指定电机的方向引脚电平
  * @param  index 电机编号
  * @param  dir 方向：1=正转，-1=反转
  * @return 无返回值
  */
void Motor_SetDirection(MotorSelect_T index, int8_t dir);
/**
  * @brief  读取指定电机当前方向
  * @param  index 电机编号
  * @return 方向值：1=正转，-1=反转
  */
int8_t Motor_GetDirection(MotorSelect_T index);
/**
  * @brief  停止所有电机（两路满占空短路刹车）
  * @return 无返回值
  */
void Motor_Stop(void);
/**
  * @brief  设置电机驱动模式（单/双输入）
  * @param  mode 电机模式
  * @return 无返回值
  */
void Motor_SetMode(MotorMode_T mode);
/**
  * @brief  使能指定电机输出
  * @param  index 电机编号
  * @return 无返回值
  */
void Motor_Enable(MotorSelect_T index);
/**
  * @brief  禁用指定电机输出
  * @param  index 电机编号
  * @return 无返回值
  */
void Motor_Disable(MotorSelect_T index);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_MOTOR_H */
