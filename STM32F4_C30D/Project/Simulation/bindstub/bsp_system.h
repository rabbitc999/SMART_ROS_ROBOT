/**
  * @file    bsp_system.h（宿主机桩）
  * @brief   替代真实 bsp_system.h，让 script_bind.c 能在 PC 上编译
  * @note    只声明绑定层用到的类型与函数原型，不实现；实现在 test_bind.c 的桩里。
  */
#ifndef __BSP_SYSTEM_STUB_H
#define __BSP_SYSTEM_STUB_H

#include <stdint.h>

/**
 * @brief 超声波探头编号：前 / 后
 */
typedef enum { ULTRASONIC_FRONT = 0, ULTRASONIC_BACK = 1 } UltrasonicId_T;
/**
 * @brief 底盘车轮编号：左 / 右
 */
typedef enum { CHASSIS_LEFT = 0, CHASSIS_RIGHT = 1 } ChassisWheel_T;

/**
 * @brief 机械臂逆解状态码：成功及各类不可达原因
 */
typedef enum {
    ARM_OK = 0,
    ARM_ERR_FAR = 1,
    ARM_ERR_XMIN = 2,
    ARM_ERR_UPPER = 3,
    ARM_ERR_ELBOW = 4,
    ARM_ERR_WRIST = 5
} ArmStatus_T;

/**
 * @brief 底盘状态快照：轮速、速度、里程、计时间隔等
 */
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

/**
 * @brief 姿态角：横滚 / 俯仰 / 航向（度）
 */
typedef struct { float roll, pitch, yaw; } AttitudeAngle_T;

extern uint8_t g_MotorEnableFlag;

/**
 * @brief  读取指定超声波探头距离
 * @param  id: 探头编号
 * @retval 距离厘米
 */
float Ultrasonic_GetDistanceCm(UltrasonicId_T id);
/**
 * @brief  读取电池电压
 * @retval 电压伏特
 */
float Battery_GetVoltage(void);
/**
 * @brief  读取底盘状态快照
 * @retval 状态指针
 */
const ChassisState_T *Chassis_GetState(void);
/**
 * @brief  读取姿态角
 * @retval 姿态指针
 */
const AttitudeAngle_T *Attitude_GetAngle(void);
/**
 * @brief  查询电机安全使能
 * @retval 1 使能；0 禁止
 */
uint8_t Safety_IsMotorEnabled(void);
/**
 * @brief  查询急停状态
 * @retval 1 急停；0 正常
 */
uint8_t Safety_IsEstopped(void);
/**
 * @brief  设置底盘目标速度
 * @param  lineMps: 线速度 m/s
 * @param  angularRps: 角速度 rad/s
 * @retval 无
 */
void Chassis_SetVelocity(float lineMps, float angularRps);
/**
 * @brief  底盘停车
 * @param  无
 * @retval 无
 */
void Chassis_Stop(void);
/**
 * @brief  机械臂末端移动到指定坐标
 * @param  xMm: 末端 x（mm）
 * @param  zMm: 末端 z（mm）
 * @retval 逆解状态码
 */
ArmStatus_T Arm_MoveTo(float xMm, float zMm);
/**
 * @brief  读取机械臂当前末端位姿
 * @param  xMm: 输出 x
 * @param  zMm: 输出 z
 * @param  alphaDeg: 输出夹爪姿态角
 * @retval 无
 */
void Arm_GetPose(float *xMm, float *zMm, float *alphaDeg);
/**
 * @brief  设置夹爪开合百分比
 * @param  percent: 开合度 0~100
 * @retval 无
 */
void Arm_SetGripper(uint8_t percent);
/**
 * @brief  机械臂回中位
 * @param  无
 * @retval 无
 */
void Arm_Home(void);
/**
 * @brief  设置前照灯亮度
 * @param  percent: 亮度 0~100
 * @retval 无
 */
void Headlight_AllSetBrightness(uint8_t percent);
/**
 * @brief  按节奏鸣叫蜂鸣器
 * @param  onMs: 响时长
 * @param  offMs: 停时长
 * @param  cycles: 次数
 * @retval 无
 */
void Beep_Play(uint32_t onMs, uint32_t offMs, uint32_t cycles);
/**
 * @brief  停止蜂鸣器
 * @param  无
 * @retval 无
 */
void Beep_Stop(void);

#endif