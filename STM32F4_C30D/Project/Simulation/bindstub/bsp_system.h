/**
  * @file    bsp_system.h（宿主机桩）
  * @brief   替代真实 bsp_system.h，让 script_bind.c 能在 PC 上编译
  * @note    只声明绑定层用到的类型与函数原型，不实现；实现在 test_bind.c 的桩里。
  */
#ifndef __BSP_SYSTEM_STUB_H
#define __BSP_SYSTEM_STUB_H

#include <stdint.h>

typedef enum { ULTRASONIC_FRONT = 0, ULTRASONIC_BACK = 1 } UltrasonicId_T;
typedef enum { CHASSIS_LEFT = 0, CHASSIS_RIGHT = 1 } ChassisWheel_T;

typedef enum {
    ARM_OK = 0,
    ARM_ERR_FAR = 1,
    ARM_ERR_XMIN = 2,
    ARM_ERR_UPPER = 3,
    ARM_ERR_ELBOW = 4,
    ARM_ERR_WRIST = 5
} ArmStatus_T;

typedef struct {
    float    wheelMps[2];
    float    linearMps;
    float    angularRps;
    float    odomX;
    float    odomY;
    float    odomYaw;
    float    distanceM;
    uint32_t dtUs;
    uint32_t tickCount;
    int16_t  lastCounts[2];
    float    countsPerMeter;
} ChassisState_T;

typedef struct { float roll, pitch, yaw; } AttitudeAngle_T;

extern uint8_t g_MotorEnableFlag;

float Ultrasonic_GetDistanceCm(UltrasonicId_T id);
float Battery_GetVoltage(void);
const ChassisState_T *Chassis_GetState(void);
const AttitudeAngle_T *Attitude_GetAngle(void);
uint8_t Safety_IsMotorEnabled(void);
uint8_t Safety_IsEstopped(void);
void Chassis_SetVelocity(float lineMps, float angularRps);
void Chassis_Stop(void);
ArmStatus_T Arm_MoveTo(float xMm, float zMm);
void Arm_GetPose(float *xMm, float *zMm, float *alphaDeg);
void Arm_SetGripper(uint8_t percent);
void Arm_Home(void);
void Headlight_AllSetBrightness(uint8_t percent);
void Beep_Play(uint32_t onMs, uint32_t offMs, uint32_t cycles);
void Beep_Stop(void);

#endif