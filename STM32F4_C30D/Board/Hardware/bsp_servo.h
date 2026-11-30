#ifndef __BSP_SERVO_H
#define __BSP_SERVO_H

#include "bsp_system.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 总线舵机广播 ID（所有舵机同时执行） */
#define SERVO_BROADCAST_ID       255U

/* 脉宽范围与零点（单位 us，与 Jibot1 参考工程一致） */
#define SERVO_INIT               1500U
#define SERVO_PULSE_MIN          500U
#define SERVO_PULSE_MAX          2500U
#define SERVO_PULSE_RANGE        2000U

/* 270 度总线舵机的理论全行程（仅作换算基准，不再作为限幅使用；
   实际限幅见下方 SERVO_BASE_ANGLE_MIN/MAX 与 SERVO_GRIPPER_PERCENT_*） */
#define SERVO_ANGLE_MIN          (-135.0f)
#define SERVO_ANGLE_MAX          135.0f

/*
 * 限幅总表（2026-11-28 用户实测标定）
 *
 * | 关节            | 有效范围            | 在哪实现                     |
 * |-----------------|---------------------|------------------------------|
 * | 1 底座          | 0 ~ 90 度           | Servo_ClampAngle() 底座分支  |
 * | 2/3/4 肩肘腕    | 不限幅              | Servo_ClampAngle() 直通      |
 * | 5 爪子          | 0 ~ 75 %            | Servo_SetGripper()           |
 *
 * 另外两处只做「不要超出帧格式」的保护，不是机械保护：
 *   - Servo_AngleToPulse()  / Servo_SendCommand() 脉宽上限 9999us（%04d 只有 4 位）
 *
 * 注意角度是逻辑角度（方向表之前），底座 `arm 1 90` 是上限、`arm 1 0` 是下限，
 * 换算成脉宽分别是 833us / 1500us（因为 1~4 关节方向已取反）。
 */
#define SERVO_BASE_ANGLE_MIN     0.0f
#define SERVO_BASE_ANGLE_MAX     90.0f

/*
 * 爪子开合百分比的有效范围（2026-11-28 用户实测标定）
 *
 * `arm 5 75` 是全开、`arm 5 0` 是全合，超过 75% 就顶到机械限位了（再大不会更开，只会堵转）。
 * 百分比与脉宽的换算保持 500 + 2000*percent/100 不变（0% = 500us，75% = 2000us），
 * 只是把可用区间收窄到 0~75，超出的输入在 Servo_SetGripper() 里被夹住。
 */
#define SERVO_GRIPPER_PERCENT_MIN    0U
#define SERVO_GRIPPER_PERCENT_MAX    75U

/* 机械臂自由度：4 关节 + 1 爪子（无转向自由度） */
typedef enum __ServoJoint_T
{
    SERVO_JOINT_BASE,     /* 底座关节  */
    SERVO_JOINT_SHOULDER, /* 肩关节    */
    SERVO_JOINT_ELBOW,    /* 肘关节    */
    SERVO_JOINT_WRIST,    /* 腕关节    */
    SERVO_GRIPPER,        /* 爪子      */
    SERVO_JOINT_COUNT
} ServoJoint_T;

void Servo_Init(void);
uint8_t Servo_GetId(ServoJoint_T joint);
float Servo_ClampAngle(ServoJoint_T joint, float angle);
float Servo_ApplyDirection(ServoJoint_T joint, float angle);
uint16_t Servo_AngleToPulse(float angle);
uint16_t Servo_JointAngleToPulse(ServoJoint_T joint, float angle);
void Servo_SetPulse(uint8_t servoId, uint16_t pulseUs, uint16_t timeMs);
void Servo_SetAngle(ServoJoint_T joint, float angle, uint16_t timeMs);
void Servo_SetGripper(uint8_t percent, uint16_t timeMs);
void Servo_SetAllAngle(float *angles, uint16_t timeMs);
void Servo_SendCommand(uint8_t servoId, uint16_t pulseUs, uint16_t timeMs);
void Servo_SendRaw(char *command);
void Servo_StopAll(void);
void Servo_Reset(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_SERVO_H */
