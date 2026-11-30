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
typedef enum __MotorSelect_T
{
    MOTOR_A,
    MOTOR_B,
    MOTOR_C,
    MOTOR_D,
    MOTOR_COUNT
} MotorSelect_T;

/* 电机控制模式枚举，与 H743 工程保持一致 */
typedef enum __MotorMode_T
{
    MOTOR_MODE_UNIPOLAR_NO_EN,   /* 单极性，无使能脚（DIR + PWM） */
    MOTOR_MODE_UNIPOLAR_WITH_EN, /* 单极性，带使能脚（DIR + EN + PWM） */
    MOTOR_MODE_DUAL_INPUT,       /* 双输入/TB6612 模式（IN1/DIR + IN2/EN + PWM） */
    MOTOR_MODE_BIPOLAR           /* 双极性控制（EN 使能 + PWM，DIR 无效） */
} MotorMode_T;

extern uint8_t g_MotorEnableFlag;

void Motor_Init(void);
void Motor_SetPWM(MotorSelect_T index, int16_t pwm);
int16_t Motor_SetPercent(MotorSelect_T index, float percent);
void Motor_SetDirection(MotorSelect_T index, int8_t dir);
int8_t Motor_GetDirection(MotorSelect_T index);
void Motor_Stop(void);
void Motor_SetMode(MotorMode_T mode);
void Motor_Enable(MotorSelect_T index);
void Motor_Disable(MotorSelect_T index);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_MOTOR_H */
