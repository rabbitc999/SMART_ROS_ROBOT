#ifndef __BSP_IMU_H
#define __BSP_IMU_H

#include "bsp_system.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * 板载 6 轴 IMU（走 PB10/PB11 软件 I2C）
 *
 * 参考工程同时带了 MPU6050 和 ICM20948 两套驱动，实物到底贴的是哪颗不确定，
 * 所以这里做自动识别：先按 MPU 家族读 WHO_AM_I(0x75)，再按 ICM20948
 * 切 Bank0 读 WHO_AM_I(0x00)，都不匹配就报 IMU_CHIP_UNKNOWN 并打印原始 ID。
 *
 * I2C 地址：AD0 接地 = 0x68，接高 = 0x69（7 位地址，SoftI2C_* 内部会左移）。
 */
#define IMU_I2C_ADDR_PRIMARY   0x68U
#define IMU_I2C_ADDR_SECONDARY 0x69U

/* 识别结果 */
typedef enum __ImuChip_T
{
    IMU_CHIP_NONE = 0,    /* 总线上没有器件应答 */
    IMU_CHIP_MPU6050,     /* WHO_AM_I = 0x68 */
    IMU_CHIP_MPU9250,     /* WHO_AM_I = 0x71 / 0x73 */
    IMU_CHIP_ICM20948,    /* WHO_AM_I = 0xEA */
    IMU_CHIP_UNKNOWN      /* 有应答但 ID 不认识 */
} ImuChip_T;

/* 一帧换算后的数据 */
typedef struct __ImuData_T
{
    float accelX;  /* 加速度 X，单位 g */
    float accelY;  /* 加速度 Y，单位 g */
    float accelZ;  /* 加速度 Z，单位 g */
    float gyroX;   /* 角速度 X，单位 度/秒 */
    float gyroY;   /* 角速度 Y，单位 度/秒 */
    float gyroZ;   /* 角速度 Z，单位 度/秒 */
    float tempC;   /* 片内温度，单位 摄氏度 */
    uint8_t valid; /* 1-本帧读取成功，0-读取失败（数据保持上次值） */
} ImuData_T;

/* 磁力计：仅 ICM20948 内置的 AK09916，经旁路模式直连主总线 0x0C */
#define IMU_MAG_ADDR           0x0CU

/* 一帧磁力计数据 */
typedef struct __ImuMagData_T
{
    float magX;   /* 微特斯拉 uT */
    float magY;
    float magZ;
    uint8_t valid; /* 1-本帧有效，0-尚未读到 */
} ImuMagData_T;

/* 初始化与读写 */
int8_t Imu_Init(void);
int8_t Imu_Update(void);
ImuChip_T Imu_GetChip(void);
uint8_t Imu_GetAddress(void);
uint8_t Imu_GetWhoAmI(void);
int8_t  Imu_MagInit(void);
int8_t  Imu_UpdateMag(void);
uint8_t Imu_IsMagReady(void);
const ImuMagData_T *Imu_GetMag(void);

/*
 * 磁力计标定：硬磁偏置（offset，uT）与软磁比例（scale，无量纲）
 *
 * 做法：把车水平转两整圈再前后左右各倾斜一下，采集三轴的最小最小值与最大值。
 *       硬磁 = 每轴 (min + max) / 2；
 *       软磁只对水平两轴做，把椭圆拉回圆（scale = 平均半径 / 本轴半径）。
 *       Z 轴一般转不到（车没法翻过来），跨度不够时只跳过 Z，不影响航向。
 *
 * 标定值存参数区（magOffset / magScale / magCalValid），param save 后掉电保留。
 */
/* 每轴最小跨度。地球水平磁场在国内约 25~40 uT，转满一圈的跨度应接近 2 倍水平场，
   即 50~80 uT；而实测静止噪声跨度只有 5 uT 左右，所以门槛放在 30 uT：
   既能挡住“车没转”的伪标定，也不会误杀水平场偏弱的场地。 */
#define IMU_MAGCAL_MIN_SPAN_UT    30.0f
/* 水平两轴平均半径下限。半径太小说明这一圈没画成圆（只是晃了几下），
   硬套偏置会把磁场读数拉塌。 */
#define IMU_MAGCAL_MIN_RADIUS_UT  15.0f
#define IMU_MAGCAL_MAX_SAMPLES    1000U   /* 约 20 s（标定期间磁力计提到 50 Hz），到点自动结算 */

typedef struct __ImuMagCalResult_T
{
    uint8_t  valid;       /* 1-已应用标定 */
    uint8_t  axisOk;      /* bit0=X bit1=Y bit2=Z，跨度足够、参与标定的轴 */
    uint16_t samples;     /* 实际采集帧数 */
    float    span[3];     /* 各轴跨度，uT */
    float    offset[3];   /* 计算出的硬磁偏置，uT */
    float    scale[3];    /* 计算出的软磁比例 */
} ImuMagCalResult_T;

int8_t  Imu_StartMagCal(void);          /* 0 已开始，-1 磁力计不可用，-2 已经在采集中 */
void    Imu_StopMagCal(void);           /* 提前结束并结算（采满自动调用） */
void    Imu_ResetMagCal(void);          /* 清除标定，恢复原始读数 */
uint8_t Imu_IsMagCalRunning(void);
uint8_t Imu_GetMagCalProgress(void);    /* 0~100 */
const ImuMagCalResult_T *Imu_GetMagCalResult(void);
void    Imu_SetMagCal(const float offset[3], const float scale[3], uint8_t valid);
uint8_t Imu_GetMagCal(float offset[3], float scale[3]);
const char *Imu_GetChipName(void);
const ImuData_T *Imu_GetData(void);
uint32_t Imu_GetErrorCount(void);

/* 总线扫描（联调用，结果同时留一份给 SWD 读） */
uint8_t Imu_ScanBus(void);
uint8_t Imu_GetScanCount(void);
uint8_t Imu_GetScanAddress(uint8_t index);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_IMU_H */
