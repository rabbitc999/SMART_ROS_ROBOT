#include "bsp_imu.h"

/* MPU6050 / MPU9250 寄存器 */
#define MPU_REG_SMPLRT_DIV    0x19U
#define MPU_REG_CONFIG        0x1AU
#define MPU_REG_GYRO_CONFIG   0x1BU
#define MPU_REG_ACCEL_CONFIG  0x1CU
#define MPU_REG_ACCEL_XOUT_H  0x3BU
#define MPU_REG_PWR_MGMT_1    0x6BU
#define MPU_REG_WHO_AM_I      0x75U

/* ICM20948 寄存器（带 Bank 切换） */
#define ICM_REG_BANK_SEL      0x7FU
#define ICM_REG_WHO_AM_I      0x00U
#define ICM_REG_PWR_MGMT_1    0x06U
#define ICM_REG_PWR_MGMT_2    0x07U
#define ICM_REG_ACCEL_XOUT_H  0x2DU
#define ICM_REG_ACCEL_CONFIG  0x14U
#define ICM_REG_GYRO_CONFIG_1 0x01U

/* ICM20948 旁路控制与 AK09916 磁力计寄存器 */
#define ICM_REG_USER_CTRL     0x03U
#define ICM_REG_INT_PIN_CFG   0x0FU

#define AK_REG_WIA2           0x01U
#define AK_REG_ST1            0x10U
#define AK_REG_TMPS           0x17U   /* 温度，读 8 字节时会顺带读到 */
#define AK_REG_ST2            0x18U   /* 必须读走，否则 AK09916 不更新下一次测量 */
#define AK_REG_CNTL2          0x31U
#define AK_REG_CNTL3          0x32U

#define AK09916_WIA2_VALUE    0x09U   /* 读到该值说明 AK09916 在位 */
#define AK09916_UT_PER_LSB    0.15f   /* 灵敏度 0.15 uT/LSB */

/* 量程 ±2g / ±250dps 对应的换算系数 */
#define IMU_ACCEL_LSB_PER_G   16384.0f
#define IMU_GYRO_LSB_PER_DPS  131.0f
/* 片内温度换算：MPU 家族 raw/340+36.53，ICM20948 raw/333.87+21 */
#define MPU_TEMP_SCALE        (1.0f / 340.0f)
#define MPU_TEMP_OFFSET       36.53f
#define ICM_TEMP_SCALE        (1.0f / 333.87f)
#define ICM_TEMP_OFFSET       21.0f

/* 当前识别到的器件 */
static uint8_t   s_ImuAddr = 0U;
static ImuChip_T s_ImuChip = IMU_CHIP_NONE;
static uint8_t   s_ImuWhoAmI = 0U;
static uint32_t  s_ImuErrorCount = 0U;

/* 最近一帧数据 */
static ImuData_T s_ImuData = { 0 };

/* 磁力计数据与就绪标志 */
static ImuMagData_T s_MagData = { 0.0f, 0.0f, 0.0f, 0U };
static uint8_t      s_MagReady = 0U;

/* 磁力计标定结果，默认不标定（偏置 0、比例 1） */
static float   s_MagCalOffset[3] = { 0.0f, 0.0f, 0.0f };
static float   s_MagCalScale[3]  = { 1.0f, 1.0f, 1.0f };
static uint8_t s_MagCalValid = 0U;

/* 标定采集状态 */
static uint8_t          s_MagCalRunning = 0U;
static uint16_t         s_MagCalSamples = 0U;
static float            s_MagCalMin[3];
static float            s_MagCalMax[3];
static ImuMagCalResult_T s_MagCalResult = { 0 };

/* 总线扫描结果（保留给 SWD 读，方便串口不在手上时核对） */
static uint8_t s_ScanList[16] = { 0 };
static uint8_t s_ScanCount = 0U;

/**
  * @brief  把两个大端字节拼成有符号 16 位
  * @param  high 高字节
  * @param  low 低字节
  * @retval 拼接后的有符号值
  */
static void Imu_MagCalFeed(float x, float y, float z);

/**
  * @brief  把两个字节组装成有符号 16 位数
  * @param  high 高字节
  * @param  low 低字节
  * @return 组合后的有符号值
  */
static int16_t Imu_MakeInt16(uint8_t high, uint8_t low)
{
    return (int16_t)(((uint16_t)high << 8) | (uint16_t)low);
}

/**
  * @brief  在指定地址上识别芯片型号
  * @param  addr 7 位 I2C 地址
  * @retval 识别结果
  * @note   先按 MPU 家族读 WHO_AM_I(0x75)；对 ICM20948 而言 0x75 是无意义寄存器，
  *         读到脏值会落到后面按 Bank0 的 0x00 再判一次。
  */
static ImuChip_T Imu_DetectAt(uint8_t addr)
{
    uint8_t id = 0U;

    if (SoftI2C_ReadByte(addr, MPU_REG_WHO_AM_I, &id) == SOFT_I2C_RESULT_OK)
    {
        s_ImuWhoAmI = id;
        if (id == 0x68U) { return IMU_CHIP_MPU6050; }
        if ((id == 0x71U) || (id == 0x73U)) { return IMU_CHIP_MPU9250; }
    }

    /* 切到 ICM20948 的 Bank0 再读一次 */
    if (SoftI2C_WriteByte(addr, ICM_REG_BANK_SEL, 0x00U) == SOFT_I2C_RESULT_OK)
    {
        if (SoftI2C_ReadByte(addr, ICM_REG_WHO_AM_I, &id) == SOFT_I2C_RESULT_OK)
        {
            s_ImuWhoAmI = id;
            if (id == 0xEAU) { return IMU_CHIP_ICM20948; }
        }
    }

    if (s_ImuWhoAmI != 0U) { return IMU_CHIP_UNKNOWN; }

    return IMU_CHIP_NONE;
}

/**
  * @brief  按 MPU6050/MPU9250 的量程与滤波配置初始化
  * @param  addr 7 位 I2C 地址
  * @retval 0-成功，-1-有写操作失败
  */
static int8_t Imu_InitMpu(uint8_t addr)
{
    /* 软复位后延时等内部起振 */
    if (SoftI2C_WriteByte(addr, MPU_REG_PWR_MGMT_1, 0x80U) != SOFT_I2C_RESULT_OK) { return -1; }
    HAL_Delay(100U);

    if (SoftI2C_WriteByte(addr, MPU_REG_PWR_MGMT_1, 0x01U) != SOFT_I2C_RESULT_OK) { return -1; }
    if (SoftI2C_WriteByte(addr, MPU_REG_SMPLRT_DIV, 0x04U) != SOFT_I2C_RESULT_OK) { return -1; }
    if (SoftI2C_WriteByte(addr, MPU_REG_CONFIG, 0x03U) != SOFT_I2C_RESULT_OK) { return -1; }
    if (SoftI2C_WriteByte(addr, MPU_REG_GYRO_CONFIG, 0x00U) != SOFT_I2C_RESULT_OK) { return -1; }
    if (SoftI2C_WriteByte(addr, MPU_REG_ACCEL_CONFIG, 0x00U) != SOFT_I2C_RESULT_OK) { return -1; }

    return 0;
}

/**
  * @brief  按 ICM20948 的 Bank 结构初始化（±2g / ±250dps，DLPF 打开）
  * @param  addr 7 位 I2C 地址
  * @retval 0-成功，-1-有写操作失败
  */
static int8_t Imu_InitIcm(uint8_t addr)
{
    /* Bank0：复位 + 自动选时钟 + 陀螺/加速度全开 */
    if (SoftI2C_WriteByte(addr, ICM_REG_BANK_SEL, 0x00U) != SOFT_I2C_RESULT_OK) { return -1; }
    if (SoftI2C_WriteByte(addr, ICM_REG_PWR_MGMT_1, 0x80U) != SOFT_I2C_RESULT_OK) { return -1; }
    HAL_Delay(100U);
    if (SoftI2C_WriteByte(addr, ICM_REG_PWR_MGMT_1, 0x01U) != SOFT_I2C_RESULT_OK) { return -1; }
    if (SoftI2C_WriteByte(addr, ICM_REG_PWR_MGMT_2, 0x00U) != SOFT_I2C_RESULT_OK) { return -1; }

    /* Bank2：加速度和陀螺都打开 DLPF（bit0），量程保持 ±2g / ±250dps */
    if (SoftI2C_WriteByte(addr, ICM_REG_BANK_SEL, 0x20U) != SOFT_I2C_RESULT_OK) { return -1; }
    if (SoftI2C_WriteByte(addr, ICM_REG_ACCEL_CONFIG, 0x01U) != SOFT_I2C_RESULT_OK) { return -1; }
    if (SoftI2C_WriteByte(addr, ICM_REG_GYRO_CONFIG_1, 0x01U) != SOFT_I2C_RESULT_OK) { return -1; }

    /* 必须显式切回 Bank0。USER_CTRL(0x03) 和 INT_PIN_CFG(0x0F) 这两张表只在 Bank0 里是
       这两个寄存器，在 Bank2 下同样的地址是陀螺零偏寄存器——之前就是在 Bank2 里写它们，
       旁路一个字都没写进去，AK09916 自然永远不会在 0x0C 上应答。
       旁路本体交给 Imu_MagBypass 做，那边带写后回读。 */
    if (SoftI2C_WriteByte(addr, ICM_REG_BANK_SEL, 0x00U) != SOFT_I2C_RESULT_OK) { return -1; }

    return 0;
}

/**
  * @brief  初始化 IMU：扫描地址、识别芯片、按型号配置
  * @param  无
  * @retval 0-成功，-1-未找到或配置失败
  * @note   AD0 接地用 0x68，接高用 0x69，两个都试一遍。
  */
int8_t Imu_Init(void)
{
    ImuChip_T chip;

    s_ImuAddr = 0U;
    s_ImuChip = IMU_CHIP_NONE;
    s_ImuWhoAmI = 0U;
    s_ImuErrorCount = 0U;

    /* 先试 0x68，无应答再试 0x69 */
    if (SoftI2C_ProbeDevice(IMU_I2C_ADDR_PRIMARY) == SOFT_I2C_RESULT_OK)
    {
        s_ImuAddr = IMU_I2C_ADDR_PRIMARY;
    }
    else if (SoftI2C_ProbeDevice(IMU_I2C_ADDR_SECONDARY) == SOFT_I2C_RESULT_OK)
    {
        s_ImuAddr = IMU_I2C_ADDR_SECONDARY;
    }
    else
    {
        s_ImuChip = IMU_CHIP_NONE;
        return -1;
    }

    chip = Imu_DetectAt(s_ImuAddr);
    if ((chip == IMU_CHIP_NONE) || (chip == IMU_CHIP_UNKNOWN))
    {
        s_ImuChip = chip;
        return -1;
    }

    s_ImuChip = chip;

    if (chip == IMU_CHIP_ICM20948)
    {
        return Imu_InitIcm(s_ImuAddr);
    }

    return Imu_InitMpu(s_ImuAddr);
}

/**
  * @brief  读一帧原始数据并换算成 g / dps / 摄氏度
  * @param  无
  * @retval 0-成功，-1-未初始化或 I2C 失败
  * @note   MPU 家族从 0x3B 连读 14 字节（加速度 + 温度 + 陀螺）；
  *         ICM20948 从 0x2D 连读 14 字节（加速度 + 陀螺 + 温度），顺序不同。
  */
int8_t Imu_Update(void)
{
    uint8_t buf[14];
    uint8_t reg;
    int16_t rawAccel[3];
    int16_t rawGyro[3];
    int16_t rawTemp;

    if (s_ImuAddr == 0U)
    {
        return -1;
    }

    reg = (s_ImuChip == IMU_CHIP_ICM20948) ? ICM_REG_ACCEL_XOUT_H : MPU_REG_ACCEL_XOUT_H;
    if (SoftI2C_ReadMultiBytes(s_ImuAddr, reg, buf, 14U) != SOFT_I2C_RESULT_OK)
    {
        s_ImuErrorCount++;
        s_ImuData.valid = 0U;
        return -1;
    }

    if (s_ImuChip == IMU_CHIP_ICM20948)
    {
        rawAccel[0] = Imu_MakeInt16(buf[0], buf[1]);
        rawAccel[1] = Imu_MakeInt16(buf[2], buf[3]);
        rawAccel[2] = Imu_MakeInt16(buf[4], buf[5]);
        rawGyro[0]  = Imu_MakeInt16(buf[6], buf[7]);
        rawGyro[1]  = Imu_MakeInt16(buf[8], buf[9]);
        rawGyro[2]  = Imu_MakeInt16(buf[10], buf[11]);
        rawTemp     = Imu_MakeInt16(buf[12], buf[13]);
        s_ImuData.tempC = ((float)rawTemp * ICM_TEMP_SCALE) + ICM_TEMP_OFFSET;
    }
    else
    {
        rawAccel[0] = Imu_MakeInt16(buf[0], buf[1]);
        rawAccel[1] = Imu_MakeInt16(buf[2], buf[3]);
        rawAccel[2] = Imu_MakeInt16(buf[4], buf[5]);
        rawTemp     = Imu_MakeInt16(buf[6], buf[7]);
        rawGyro[0]  = Imu_MakeInt16(buf[8], buf[9]);
        rawGyro[1]  = Imu_MakeInt16(buf[10], buf[11]);
        rawGyro[2]  = Imu_MakeInt16(buf[12], buf[13]);
        s_ImuData.tempC = ((float)rawTemp * MPU_TEMP_SCALE) + MPU_TEMP_OFFSET;
    }

    s_ImuData.accelX = (float)rawAccel[0] / IMU_ACCEL_LSB_PER_G;
    s_ImuData.accelY = (float)rawAccel[1] / IMU_ACCEL_LSB_PER_G;
    s_ImuData.accelZ = (float)rawAccel[2] / IMU_ACCEL_LSB_PER_G;
    s_ImuData.gyroX  = (float)rawGyro[0] / IMU_GYRO_LSB_PER_DPS;
    s_ImuData.gyroY  = (float)rawGyro[1] / IMU_GYRO_LSB_PER_DPS;
    s_ImuData.gyroZ  = (float)rawGyro[2] / IMU_GYRO_LSB_PER_DPS;
    s_ImuData.valid  = 1U;

    return 0;
}

/**
  * @brief  取识别到的芯片型号
  * @param  无
  * @retval 型号枚举
  */
ImuChip_T Imu_GetChip(void)
{
    return s_ImuChip;
}

/**
  * @brief  取实际使用的 I2C 地址
  * @param  无
  * @retval 7 位地址，未识别时为 0
  */
uint8_t Imu_GetAddress(void)
{
    return s_ImuAddr;
}

/**
  * @brief  取识别时读到的 WHO_AM_I 原始值
  * @param  无
  * @retval WHO_AM_I，未读到为 0
  * @note   型号判成 UNKNOWN 时靠这个值查手册比型号名更有用。
  */
uint8_t Imu_GetWhoAmI(void)
{
    return s_ImuWhoAmI;
}

/**
  * @brief  取芯片型号的可读名字
  * @param  无
  * @retval 常量字符串
  */
const char *Imu_GetChipName(void)
{
    switch (s_ImuChip)
    {
    case IMU_CHIP_MPU6050:  return "MPU6050";
    case IMU_CHIP_MPU9250:  return "MPU9250";
    case IMU_CHIP_ICM20948: return "ICM20948";
    case IMU_CHIP_UNKNOWN:  return "UNKNOWN";
    default:                return "NONE";
    }
}

/**
  * @brief  取最近一帧数据
  * @param  无
  * @retval 数据结构体指针（只读）
  */
const ImuData_T *Imu_GetData(void)
{
    return &s_ImuData;
}

/**
  * @brief  取累计读失败次数
  * @param  无
  * @retval 失败次数
  */
uint32_t Imu_GetErrorCount(void)
{
    return s_ImuErrorCount;
}

/**
  * @brief  扫描 7 位地址 0x08~0x77，记录所有应答的地址
  * @param  无
  * @retval 找到的器件数量（最多记 16 个）
  * @note   用于确认 IMU 到底在总线上、地址是 0x68 还是 0x69、有没有别的从机。
  */
uint8_t Imu_ScanBus(void)
{
    uint8_t addr;

    s_ScanCount = 0U;
    for (addr = 0x08U; addr <= 0x77U; addr++)
    {
        if (SoftI2C_ProbeDevice(addr) == SOFT_I2C_RESULT_OK)
        {
            if (s_ScanCount < (uint8_t)sizeof(s_ScanList))
            {
                s_ScanList[s_ScanCount] = addr;
            }
            s_ScanCount++;
        }
    }

    if (s_ScanCount > (uint8_t)sizeof(s_ScanList))
    {
        s_ScanCount = (uint8_t)sizeof(s_ScanList);
    }

    return s_ScanCount;
}

/**
  * @brief  取上次扫描到的器件数量
  * @param  无
  * @retval 数量（最多 16）
  */
uint8_t Imu_GetScanCount(void)
{
    return s_ScanCount;
}

/**
  * @brief  取上次扫描结果中第 index 个地址
  * @param  index 下标，0 起
  * @retval 7 位地址，越界返回 0
  */
uint8_t Imu_GetScanAddress(uint8_t index)
{
    if (index >= s_ScanCount)
    {
        return 0U;
    }

    return s_ScanList[index];
}


/**
  * @brief  打开 ICM20948 的 I2C 旁路，把片内 AK09916 暴露到主总线 0x0C 上
  * @param  无
  * @retval 0-成功，-1-读写失败，-4-写完回读没生效
  * @note  两个前提缺一不可：必须在 Bank0 下写；I2C_MST_EN 必须为 0，否则主控占用旁路。
  *        INT_PIN_CFG 的 bit1 是 BYPASS_EN，写完一定要回读确认，否则后面探测 0x0C
  *        只会得到一个不带任何线索的 NACK，分不清是旁路没开还是芯片没有磁力计。
  */
static int8_t Imu_MagBypass(void)
{
    uint8_t ctrl = 0U;
    uint8_t pinCfg = 0U;

    if (SoftI2C_WriteByte(s_ImuAddr, ICM_REG_BANK_SEL, 0x00U) != SOFT_I2C_RESULT_OK) { return -1; }

    if (SoftI2C_ReadByte(s_ImuAddr, ICM_REG_USER_CTRL, &ctrl) != SOFT_I2C_RESULT_OK) { return -1; }
    ctrl = (uint8_t)(ctrl & (uint8_t)(~0x20U));            /* I2C_MST_EN = 0 */
    if (SoftI2C_WriteByte(s_ImuAddr, ICM_REG_USER_CTRL, ctrl) != SOFT_I2C_RESULT_OK) { return -1; }

    if (SoftI2C_ReadByte(s_ImuAddr, ICM_REG_INT_PIN_CFG, &pinCfg) != SOFT_I2C_RESULT_OK) { return -1; }
    pinCfg = (uint8_t)(pinCfg | 0x02U);                    /* BYPASS_EN = 1 */
    if (SoftI2C_WriteByte(s_ImuAddr, ICM_REG_INT_PIN_CFG, pinCfg) != SOFT_I2C_RESULT_OK) { return -1; }

    if (SoftI2C_ReadByte(s_ImuAddr, ICM_REG_INT_PIN_CFG, &pinCfg) != SOFT_I2C_RESULT_OK) { return -1; }
    if ((pinCfg & 0x02U) == 0U) { return -4; }

    return 0;
}

/**
  * @brief  初始化磁力计 AK09916（仅 ICM20948 支持）
  * @param  无
  * @retval 0-成功，-1-通信失败，-2-芯片型号不符，-3-不是 ICM20948，-4-旁路没打开
  * @note  每次调用都会重新建立旁路，因为热复位或别处的 Bank 操作都可能把它清掉。
  *        AK09916 进连续测量模式 2（100 Hz），给 20 ms 的姿态任务用绰绰有余。
  */
int8_t Imu_MagInit(void)
{
    uint8_t id = 0U;
    int8_t  rc;

    if (s_ImuChip != IMU_CHIP_ICM20948)
    {
        return -3;
    }

    rc = Imu_MagBypass();
    if (rc != 0)
    {
        return rc;
    }

    if (SoftI2C_ReadByte(IMU_MAG_ADDR, AK_REG_WIA2, &id) != SOFT_I2C_RESULT_OK)
    {
        return -1;
    }

    if (id != AK09916_WIA2_VALUE)
    {
        return -2;
    }

    /* 软复位清掉上电残留状态，再进连续测量 */
    (void)SoftI2C_WriteByte(IMU_MAG_ADDR, AK_REG_CNTL3, 0x01U);
    HAL_Delay(10U);

    if (SoftI2C_WriteByte(IMU_MAG_ADDR, AK_REG_CNTL2, 0x08U) != SOFT_I2C_RESULT_OK)
    {
        return -1;
    }

    HAL_Delay(10U);
    s_MagReady = 1U;

    return 0;
}

/**
  * @brief  读一帧磁力计数据
  * @param  无
  * @retval 0-更新成功，-1-未初始化/通信失败/数据未就绪
  * @note   一次读 ST1 + HXL..HZH + TMPS + ST2 共 9 字节。ST2 必须读走，
  *         否则 AK09916 不释放下一次测量。数据未就绪时保持上次值不变。
  */
int8_t Imu_UpdateMag(void)
{
    uint8_t buf[9];
    float   rawX;
    float   rawY;
    float   rawZ;

    if (s_MagReady == 0U)
    {
        return -1;
    }

    /* 一次读 ST1(0x10) + HXL..HZH(0x11~0x16) + TMPS(0x17) + ST2(0x18) 共 9 字节。
       ST2 必须读走：AK09916 只有看到 ST2 被读才释放本次测量，否则 DRDY 不再
       置位，表现是上电后只拿到一帧磁场、之后读数永远不变。
       注意 ST2 在 0x18，0x17 是温度 TMPS，读 8 字节正好漏掉 ST2。 */
    if (SoftI2C_ReadMultiBytes(IMU_MAG_ADDR, AK_REG_ST1, buf, 9U) != SOFT_I2C_RESULT_OK)
    {
        s_MagData.valid = 0U;
        return -1;
    }

    /* ST1 bit0 是数据就绪标志 */
    if ((buf[0] & 0x01U) == 0U)
    {
        return -1;
    }

    /* ST2 bit3 HOFL：磁场溢出，这一帧数据不可信，丢掉等下一帧 */
    if ((buf[8] & 0x08U) != 0U)
    {
        return -1;
    }

    rawX = (float)(int16_t)((uint16_t)buf[1] | ((uint16_t)buf[2] << 8)) * AK09916_UT_PER_LSB;
    rawY = (float)(int16_t)((uint16_t)buf[3] | ((uint16_t)buf[4] << 8)) * AK09916_UT_PER_LSB;
    rawZ = (float)(int16_t)((uint16_t)buf[5] | ((uint16_t)buf[6] << 8)) * AK09916_UT_PER_LSB;

    /* 采集用的是原始值：重新标定时不能被上一版标定值污染 */
    if (s_MagCalRunning != 0U)
    {
        Imu_MagCalFeed(rawX, rawY, rawZ);
    }

    if (s_MagCalValid != 0U)
    {
        s_MagData.magX = (rawX - s_MagCalOffset[0]) * s_MagCalScale[0];
        s_MagData.magY = (rawY - s_MagCalOffset[1]) * s_MagCalScale[1];
        s_MagData.magZ = (rawZ - s_MagCalOffset[2]) * s_MagCalScale[2];
    }
    else
    {
        s_MagData.magX = rawX;
        s_MagData.magY = rawY;
        s_MagData.magZ = rawZ;
    }

    s_MagData.valid = 1U;

    return 0;
}

/**
  * @brief  查询磁力计是否可用
  * @param  无
  * @retval 1-已初始化，0-不可用
  */
uint8_t Imu_IsMagReady(void)
{
    return s_MagReady;
}

/**
  * @brief  取最近一帧磁力计数据
  * @param  无
  * @retval 数据指针，永不为空
  */
const ImuMagData_T *Imu_GetMag(void)
{
    return &s_MagData;
}

/**
  * @brief  把一帧原始磁场喂给标定采集
  * @param  x 原始 X，单位 uT
  * @param  y 原始 Y
  * @param  z 原始 Z
  * @retval 无
  * @note  只记最小值和最大值，够用且不占内存。采满 IMU_MAGCAL_MAX_SAMPLES
  *        就直接结算，免得用户忘了发 stop 一直采下去。
  */
static void Imu_MagCalFeed(float x, float y, float z)
{
    if (s_MagCalSamples == 0U)
    {
        s_MagCalMin[0] = x;
        s_MagCalMin[1] = y;
        s_MagCalMin[2] = z;
        s_MagCalMax[0] = x;
        s_MagCalMax[1] = y;
        s_MagCalMax[2] = z;
    }
    else
    {
        if (x < s_MagCalMin[0]) { s_MagCalMin[0] = x; }
        if (y < s_MagCalMin[1]) { s_MagCalMin[1] = y; }
        if (z < s_MagCalMin[2]) { s_MagCalMin[2] = z; }
        if (x > s_MagCalMax[0]) { s_MagCalMax[0] = x; }
        if (y > s_MagCalMax[1]) { s_MagCalMax[1] = y; }
        if (z > s_MagCalMax[2]) { s_MagCalMax[2] = z; }
    }

    if (s_MagCalSamples < 0xFFFFU)
    {
        s_MagCalSamples++;
    }

    if (s_MagCalSamples >= IMU_MAGCAL_MAX_SAMPLES)
    {
        Imu_StopMagCal();
    }
}

/**
  * @brief  开始磁力计标定采集
  * @param  无
  * @retval 0-已开始，-1-磁力计不可用，-2-已经在采集中
  * @note  采集期间 Imu_UpdateMag() 会记录三轴原始极值，
  *        调用方应把磁力计读到的数据从姿态解算里摘出去，否则车在转会把姿态带乱。
  */
int8_t Imu_StartMagCal(void)
{
    if (s_MagReady == 0U)
    {
        return -1;
    }

    if (s_MagCalRunning != 0U)
    {
        return -2;
    }

    s_MagCalSamples = 0U;
    s_MagCalMin[0]  = 0.0f;
    s_MagCalMin[1]  = 0.0f;
    s_MagCalMin[2]  = 0.0f;
    s_MagCalMax[0]  = 0.0f;
    s_MagCalMax[1]  = 0.0f;
    s_MagCalMax[2]  = 0.0f;

    Memory_Set(&s_MagCalResult, 0, sizeof(s_MagCalResult));

    s_MagCalRunning = 1U;
    return 0;
}

/**
  * @brief  结束采集并结算标定值
  * @param  无
  * @retval 无
  * @note  硬磁偏置取每轴 (min + max) / 2；
  *        软磁只做水平两轴：把椭圆拉回圆，比例 = 平均半径 / 本轴半径；
  *        Z 轴通常转不到（车翻不过来），跨度不够就跳过，不写偏置也不缩放，
  *        免得把本来合理的垂直分量清零。
  *        结果同时写进 s_MagCalResult 供命令层打印。
  */
void Imu_StopMagCal(void)
{
    uint8_t i;
    uint8_t axisOk = 0U;
    float   radius[3];
    float   radiusXY;

    if (s_MagCalRunning == 0U)
    {
        return;
    }

    s_MagCalRunning = 0U;

    s_MagCalResult.samples = s_MagCalSamples;
    s_MagCalResult.axisOk  = 0U;

    for (i = 0U; i < 3U; i++)
    {
        s_MagCalResult.span[i]   = s_MagCalMax[i] - s_MagCalMin[i];
        s_MagCalResult.offset[i] = 0.0f;
        s_MagCalResult.scale[i]  = 1.0f;
        radius[i]                = s_MagCalResult.span[i] * 0.5f;

        if (s_MagCalResult.span[i] >= IMU_MAGCAL_MIN_SPAN_UT)
        {
            axisOk |= (uint8_t)(1U << i);
        }
    }

    s_MagCalResult.axisOk = axisOk;

    /* 只认“水平两轴都转够了”的结果。单轴合格说明车只在一个方向上晃过，
       拿它算出来的偏置是错的；这种情况一律判无效，并保持上一次的标定不动。 */
    radiusXY = (radius[0] + radius[1]) * 0.5f;

    if (((axisOk & 0x03U) != 0x03U) || (radiusXY < IMU_MAGCAL_MIN_RADIUS_UT))
    {
        s_MagCalResult.valid = 0U;
        return;
    }

    /* 硬磁：取每轴 (min + max) / 2，即圆的圆心；软磁：把椭圆拉回圆 */
    for (i = 0U; i < 2U; i++)
    {
        float scale;

        s_MagCalResult.offset[i] = (s_MagCalMin[i] + s_MagCalMax[i]) * 0.5f;
        scale = radiusXY / radius[i];

        /* 比例离谱说明采集过程中被铁件临时干扰过，宁可给 1 也不要用 */
        if ((scale >= 0.5f) && (scale <= 2.0f))
        {
            s_MagCalResult.scale[i] = scale;
        }
    }

    /* Z 轴只修偏置，不缩放（车翻不过来，采不到 Z 的完整圆） */
    if ((axisOk & 0x04U) != 0U)
    {
        s_MagCalResult.offset[2] = (s_MagCalMin[2] + s_MagCalMax[2]) * 0.5f;
    }

    for (i = 0U; i < 3U; i++)
    {
        s_MagCalOffset[i] = s_MagCalResult.offset[i];
        s_MagCalScale[i]  = s_MagCalResult.scale[i];
    }

    s_MagCalValid         = 1U;
    s_MagCalResult.valid  = 1U;
}

/**
  * @brief  清除标定，恢复原始读数
  * @param  无
  * @retval 无
  */
void Imu_ResetMagCal(void)
{
    uint8_t i;

    s_MagCalRunning = 0U;
    s_MagCalValid   = 0U;

    for (i = 0U; i < 3U; i++)
    {
        s_MagCalOffset[i] = 0.0f;
        s_MagCalScale[i]  = 1.0f;
    }

    Memory_Set(&s_MagCalResult, 0, sizeof(s_MagCalResult));
}

/**
  * @brief  查询是否正在采集
  * @param  无
  * @retval 1-采集中，0-空闲
  */
uint8_t Imu_IsMagCalRunning(void)
{
    return s_MagCalRunning;
}

/**
  * @brief  查询采集进度
  * @param  无
  * @retval 0~100
  */
uint8_t Imu_GetMagCalProgress(void)
{
    uint32_t percent;

    if (s_MagCalRunning == 0U)
    {
        return (s_MagCalValid != 0U) ? 100U : 0U;
    }

    percent = ((uint32_t)s_MagCalSamples * 100U) / (uint32_t)IMU_MAGCAL_MAX_SAMPLES;
    if (percent > 100U)
    {
        percent = 100U;
    }

    return (uint8_t)percent;
}

/**
  * @brief  取上一次结算的结果
  * @param  无
  * @retval 结果结构体指针（只读）
  */
const ImuMagCalResult_T *Imu_GetMagCalResult(void)
{
    return &s_MagCalResult;
}

/**
  * @brief  从参数区装载标定值
  * @param  offset 硬磁偏置，3 个元素，单位 uT
  * @param  scale  软磁比例，3 个元素
  * @param  valid  1 表示上面两组值有效
  * @retval 无
  * @note  只在 Param_Apply() 里调用。参数区的东西不做范围校验就往下发，
  *        这里兜一层：偏置超过 200 uT 或比例不在 0.5~2.0 之间一律当作没标定。
  */
void Imu_SetMagCal(const float offset[3], const float scale[3], uint8_t valid)
{
    uint8_t i;

    if ((offset == NULL) || (scale == NULL) || (valid == 0U))
    {
        Imu_ResetMagCal();
        return;
    }

    for (i = 0U; i < 3U; i++)
    {
        if ((offset[i] > 200.0f) || (offset[i] < -200.0f) ||
            (scale[i] < 0.5f) || (scale[i] > 2.0f))
        {
            Imu_ResetMagCal();
            return;
        }
    }

    for (i = 0U; i < 3U; i++)
    {
        s_MagCalOffset[i] = offset[i];
        s_MagCalScale[i]  = scale[i];
    }

    s_MagCalValid = 1U;
}

/**
  * @brief  取当前标定值（用于写回参数区）
  * @param  offset 输出硬磁偏置
  * @param  scale  输出软磁比例
  * @retval 1-当前有有效标定，0-没有
  */
uint8_t Imu_GetMagCal(float offset[3], float scale[3])
{
    uint8_t i;

    if ((offset == NULL) || (scale == NULL))
    {
        return 0U;
    }

    for (i = 0U; i < 3U; i++)
    {
        offset[i] = s_MagCalOffset[i];
        scale[i]  = s_MagCalScale[i];
    }

    return s_MagCalValid;
}
