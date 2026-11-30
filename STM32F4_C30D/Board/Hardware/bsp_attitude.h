#ifndef __BSP_ATTITUDE_H
#define __BSP_ATTITUDE_H

#include "bsp_system.h"

/* 车头方向相对 IMU +x 轴的安装角（度，绕机体 z 轴，逆时针为正）。
   实测本车 IMU 的 +x 指向车尾：车头朝西北时原始 yaw 读 -140.7 度，
   而车体航向应为 +45 度，故取 180 度。余下约 5.7 度是磁偏角
   （固件参考磁北，手机罗盘一般给真北），要按真北对齐可在此基础上微调。 */
#define ATTITUDE_MOUNT_YAW_DEG   180.0f

#ifdef __cplusplus
extern "C" {
#endif

/*
 * 姿态解算：Mahony 互补滤波 + 四元数，支持 6 轴与 9 轴两种模式
 *
 * 一、为什么分两种模式
 *    6 轴 = 加速度 + 陀螺。重力只能约束 roll 与 pitch，yaw 没有绝对参考，
 *    只能靠陀螺积分，会随零偏缓慢漂移。好处是完全不受电机电流与车体铁件影响。
 *    9 轴 = 再加磁力计。yaw 有绝对方位，但小车电机一开，磁场就被污染，
 *    读数会跳。所以默认用 6 轴，9 轴作为可切换项，车停着时才有意义。
 *
 * 二、坐标系与角度
 *    初始姿态取上电时刻的车体水平状态，之后 roll/pitch 以重力为基准，
 *    yaw 以初始朝向为 0。单位统一为度，范围 roll/pitch 为 -180~180，
 *    yaw 归一化到 -180~180。
 *
 * 三、陀螺零偏
 *    上电后先静止采样约 2 秒求陀螺零偏，校准期间不输出姿态。
 *    采样中若检测到明显角速度（车被推动），本次校准作废重新开始，
 *    避免把运动当成零偏。
 */

/* 解算模式 */
typedef enum __AttitudeMode_T
{
    ATTITUDE_MODE_6AXIS = 0, /* 加速度 + 陀螺，默认 */
    ATTITUDE_MODE_9AXIS      /* 加速度 + 陀螺 + 磁力计 */
} AttitudeMode_T;

/* 运行状态 */
typedef enum __AttitudeStatus_T
{
    ATTITUDE_STATUS_NO_IMU = 0,   /* IMU 不可用 */
    ATTITUDE_STATUS_CALIBRATING,  /* 静止校准陀螺零偏中 */
    ATTITUDE_STATUS_RUNNING       /* 正常输出姿态 */
} AttitudeStatus_T;

/* 欧拉角，单位度 */
typedef struct __AttitudeAngle_T
{
    float roll;   /* 绕 X 轴，右倾为正 */
    float pitch;  /* 绕 Y 轴，抬头为正 */
    float yaw;    /* 绕 Z 轴，逆时针为正 */
} AttitudeAngle_T;

/* 采样与滤波参数 */
#define ATTITUDE_TASK_PERIOD_MS     20U    /* 与底盘同频，50 Hz */
#define ATTITUDE_CALIB_SAMPLES      80U    /* 80 拍约 1.6 秒静止采样 */
#define ATTITUDE_CALIB_MAX_DPS      25.0f  /* 超过此角速度视为在动，校准重来 */
#define ATTITUDE_MAG_DIV            4U     /* 磁力计降频读取，每 4 拍一次 */
#define ATTITUDE_MAG_FIELD_UT       45.0f  /* 地磁总场参考值，用于剔除异常读数 */

void   Attitude_Init(void);
void   Attitude_Step(void);
void   Attitude_Reset(void);
void   Attitude_SetMode(AttitudeMode_T mode);
AttitudeMode_T Attitude_GetMode(void);
uint8_t Attitude_SetModeByName(const char *name);
int8_t  Attitude_ProbeMag(void);

const AttitudeAngle_T *Attitude_GetAngle(void);
AttitudeStatus_T Attitude_GetStatus(void);
uint8_t Attitude_IsMagUsable(void);
float   Attitude_GetCalibProgress(void);
float   Attitude_GetGyroBias(uint8_t axis);
uint16_t Attitude_GetSeedCount(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_ATTITUDE_H */
