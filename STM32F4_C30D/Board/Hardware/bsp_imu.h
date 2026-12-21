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
/**
  * @brief  IMU 芯片型号枚举
  */
typedef enum __ImuChip_T
{
    IMU_CHIP_NONE = 0,    /* 总线上没有器件应答 */
    IMU_CHIP_MPU6050,     /* WHO_AM_I = 0x68 */
    IMU_CHIP_MPU9250,     /* WHO_AM_I = 0x71 / 0x73 */
    IMU_CHIP_ICM20948,    /* WHO_AM_I = 0xEA */
    IMU_CHIP_UNKNOWN      /* 有应答但 ID 不认识 */
} ImuChip_T;

/* 一帧换算后的数据 */
/**
  * @brief  IMU 原始数据：三轴加速度与三轴角速度
  */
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
/**
  * @brief  磁力计原始数据：三轴磁场强度
  */
typedef struct __ImuMagData_T
{
    float magX;   /* 微特斯拉 uT */
    float magY;
    float magZ;
    uint8_t valid; /* 1-本帧有效，0-尚未读到 */
} ImuMagData_T;

/* 初始化与读写 */
/**
  * @brief  初始化 IMU（自动识别 MPU6050 / ICM20948）
  * @return 0=成功，负值=失败
  */
int8_t Imu_Init(void);
/**
  * @brief  读取加速度/陀螺并显示更新数据
  * @return 0=成功，负值=失败
  */
int8_t Imu_Update(void);
/**
  * @brief  获取当前识别到的 IMU 芯片型号
  * @return 芯片型号枚举
  */
ImuChip_T Imu_GetChip(void);
/**
  * @brief  获取 IMU 的 I2C 地址
  * @return 7 位 I2C 地址
  */
uint8_t Imu_GetAddress(void);
/**
  * @brief  读取 IMU 的 WHO_AM_I 寄存器
  * @return 器件 ID
  */
uint8_t Imu_GetWhoAmI(void);
/**
  * @brief  初始化磁力计 AK09916 并打开旁路
  * @return 0=成功，负值=失败
  */
int8_t  Imu_MagInit(void);
/**
  * @brief  读取磁力计最新数据（9 字节含 ST2）
  * @return 0=成功，负值=失败
  */
int8_t  Imu_UpdateMag(void);
/**
  * @brief  判断磁力计数据是否有效
  * @return 1=有效，0=无效
  */
uint8_t Imu_IsMagReady(void);
/**
  * @brief  获取最新磁力计数据
  * @return 指向磁力计数据的只读指针
  */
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

/**
  * @brief  磁力计标定结果：三轴零偏与比例
  */
typedef struct __ImuMagCalResult_T
{
    uint8_t  valid;       /* 1-已应用标定 */
    uint8_t  axisOk;      /* bit0=X bit1=Y bit2=Z，跨度足够、参与标定的轴 */
    uint16_t samples;     /* 实际采集帧数 */
    float    span[3];     /* 各轴跨度，uT */
    float    offset[3];   /* 计算出的硬磁偏置，uT */
    float    scale[3];    /* 计算出的软磁比例 */
} ImuMagCalResult_T;

/**
  * @brief  开始磁力计最小/最大值标定采集
  * @return 0=已开始，负值=不可用或采集中
  */
int8_t  Imu_StartMagCal(void);          /* 0 已开始，-1 磁力计不可用，-2 已经在采集中 */
/**
  * @brief  提前结束磁力计标定并结算
  * @return 无返回值
  */
void    Imu_StopMagCal(void);           /* 提前结束并结算（采满自动调用） */
/**
  * @brief  清除磁力计标定结果，恢复原始读数
  * @return 无返回值
  */
void    Imu_ResetMagCal(void);          /* 清除标定，恢复原始读数 */
/**
  * @brief  判断磁力计标定是否正在采集
  * @return 1=采集中，0=否
  */
uint8_t Imu_IsMagCalRunning(void);
/**
  * @brief  获取磁力计标定采集进度
  * @return 进度，0~100
  */
uint8_t Imu_GetMagCalProgress(void);    /* 0~100 */
/**
  * @brief  获取磁力计标定结果
  * @return 指向标定结果的只读指针
  */
const ImuMagCalResult_T *Imu_GetMagCalResult(void);
/**
  * @brief  下发磁力计零偏与比例标定值
  * @param  offset 三轴零偏数组
  * @param  scale 三轴比例数组
  * @param  valid 1=标定有效
  * @return 无返回值
  */
void    Imu_SetMagCal(const float offset[3], const float scale[3], uint8_t valid);
/**
  * @brief  读取当前磁力计零偏与比例
  * @param  offset 输出：三轴零偏
  * @param  scale 输出：三轴比例
  * @return 1=已有有效标定，0=无
  */
uint8_t Imu_GetMagCal(float offset[3], float scale[3]);
/**
  * @brief  获取 IMU 芯片型号的中文名称
  * @return 芯片名称字符串
  */
const char *Imu_GetChipName(void);
/**
  * @brief  获取最新 IMU 数据（加速度/陀螺）
  * @return 指向 IMU 数据的只读指针
  */
const ImuData_T *Imu_GetData(void);
/**
  * @brief  获取 IMU 通信累计错误次数
  * @return 累计错误次数
  */
uint32_t Imu_GetErrorCount(void);

/* 总线扫描（联调用，结果同时留一份给 SWD 读） */
/**
  * @brief  扫描 I2C 总线上存在的设备
  * @return 扫描到的设备数量
  */
uint8_t Imu_ScanBus(void);
/**
  * @brief  获取最近一次总线扫描的设备数
  * @return 设备数量
  */
uint8_t Imu_GetScanCount(void);
/**
  * @brief  获取扫描结果中指定序号的设备地址
  * @param  index 扫描结果序号
  * @return 7 位设备地址
  */
uint8_t Imu_GetScanAddress(uint8_t index);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_IMU_H */
