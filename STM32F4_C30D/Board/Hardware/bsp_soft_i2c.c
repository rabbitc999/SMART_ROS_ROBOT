/*
 * 注意：本文件所有带 devAddr 的接口都按 7 位地址传参（如 MPU6050 的 0x68），
 * 函数内部统一左移一位再或上读写位，总线上发的字节是 (devAddr << 1) | R/W。
 * 2026-11-28 踩过：原实现漏了左移，0x68 被当成 0xD0 之外的 0x68 发出去，
 * 导致 IMU 永远 NACK、总线扫描 0 个器件。
 */

#include "bsp_soft_i2c.h"
#include "bsp_dwt.h"
#include "bsp_periph.h"
#include "bsp_system.h"

/**
  * @brief  I2C 位时序延时
  * @param  无
  * @retval 无
  */
static void I2C_Delay(void)
{
    DWT_DelayUs(10);
}

/**
  * @brief  设置 SCL 电平
  * @param  pinState SCL 引脚电平状态（0 或 1）
  * @retval 无
  */
static void SoftI2C_WR_SCL(uint8_t pinState)
{
    BSP_GPIO_WritePin(SOFT_I2C_SCL_PORT, SOFT_I2C_SCL_PIN, pinState);
    I2C_Delay();
}

/**
  * @brief  设置 SDA 电平
  * @param  pinState SDA 引脚电平状态（0 或 1）
  * @retval 无
  */
static void SoftI2C_WR_SDA(uint8_t pinState)
{
    BSP_GPIO_WritePin(SOFT_I2C_SDA_PORT, SOFT_I2C_SDA_PIN, pinState);
    I2C_Delay();
}

/**
  * @brief  读取 SDA 引脚状态
  * @param  无
  * @retval SDA 引脚状态（0 或 1）
  * @note   SDA 配置为开漏上拉，写 1 即释放总线，可直接读取引脚电平。
  */
static uint8_t SoftI2C_RD_SDA(void)
{
    uint8_t pinState;

    /* 释放总线后读取引脚实际电平 */
    BSP_GPIO_WritePin(SOFT_I2C_SDA_PORT, SOFT_I2C_SDA_PIN, 1);
    pinState = BSP_GPIO_ReadPin(SOFT_I2C_SDA_PORT, SOFT_I2C_SDA_PIN);
    I2C_Delay();

    return pinState;
}

/**
  * @brief  发送起始信号
  * @param  无
  * @retval 无
  */
void SoftI2C_Start(void)
{
    SoftI2C_WR_SDA(1);
    SoftI2C_WR_SCL(1);
    SoftI2C_WR_SDA(0);
// 拉低时钟线：起始/停止/收发位都以此建立时序，延时由 I2C_Delay 保证
    SoftI2C_WR_SCL(0);
}

/**
  * @brief  发送停止信号
  * @param  无
  * @retval 无
  */
void SoftI2C_Stop(void)
{
    SoftI2C_WR_SDA(0);
    SoftI2C_WR_SCL(1);
    SoftI2C_WR_SDA(1);
}

/**
  * @brief  发送一个字节（高位在前）
  * @param  byte 要发送的字节
  * @retval 无
  */
void SoftI2C_SendByte(uint8_t byte)
{
    uint8_t i;

    for (i = 0; i < 8; i++)
    {
// I2C 先传最高位：0x80 右移 i 逐位取出 MSB
        SoftI2C_WR_SDA((byte & (0x80U >> i)) ? 1 : 0);
        SoftI2C_WR_SCL(1);
        SoftI2C_WR_SCL(0);
    }
}

/**
  * @brief  接收一个字节（高位在前）
  * @param  无
  * @retval 接收到的字节
  */
uint8_t SoftI2C_ReceiveByte(void)
{
    uint8_t i;
    uint8_t byte = 0x00U;

    /* 释放 SDA，由从机控制 */
    SoftI2C_WR_SDA(1);
    for (i = 0; i < 8; i++)
    {
        SoftI2C_WR_SCL(1);
        if (SoftI2C_RD_SDA() != 0)
        {
// 逐位接收时按 MSB 优先拼回字节
            byte |= (0x80U >> i);
        }
        SoftI2C_WR_SCL(0);
    }

    return byte;
}

/**
  * @brief  发送应答信号
  * @param  ackBit 应答位（0-应答 ACK，1-非应答 NACK）
  * @retval 无
  */
void SoftI2C_SendAck(uint8_t ackBit)
{
    SoftI2C_WR_SDA(ackBit ? 1 : 0);
    SoftI2C_WR_SCL(1);
    SoftI2C_WR_SCL(0);
}

/**
  * @brief  接收应答信号
  * @param  无
  * @retval 0-收到应答，1-收到非应答
  */
uint8_t SoftI2C_ReceiveAck(void)
{
    uint8_t ackBit;

    /* 释放 SDA 并采样第 9 个时钟 */
    SoftI2C_WR_SDA(1);
    SoftI2C_WR_SCL(1);
    ackBit = SoftI2C_RD_SDA();
    SoftI2C_WR_SCL(0);

    return ackBit;
}

/**
  * @brief  初始化软件 I2C 设备
  * @param  无
  * @retval 操作结果，SOFT_I2C_RESULT_OK 表示成功
  * @note   SCL/SDA 使用开漏上拉模式，空闲时均为高电平。
  */
int8_t SoftI2C_Init(void)
{
    /* 开漏上拉，符合 I2C 总线电气特性 */
    BSP_GPIO_Init(SOFT_I2C_SCL_PORT, SOFT_I2C_SCL_PIN, OUT_OD_U);
    BSP_GPIO_Init(SOFT_I2C_SDA_PORT, SOFT_I2C_SDA_PIN, OUT_OD_U);

    /* 初始状态：SCL 和 SDA 均置高 */
    BSP_GPIO_WritePin(SOFT_I2C_SCL_PORT, SOFT_I2C_SCL_PIN, 1);
    BSP_GPIO_WritePin(SOFT_I2C_SDA_PORT, SOFT_I2C_SDA_PIN, 1);

    return SOFT_I2C_RESULT_OK;
}

/**
  * @brief  开启互斥锁（预留接口）
  * @param  无
  * @retval 无
  */
static void SoftI2C_Lock(void)
{
}

/**
  * @brief  释放互斥锁（预留接口）
  * @param  无
  * @retval 无
  */
static void SoftI2C_UnLock(void)
{
}

/**
  * @brief  写入单个字节到 I2C 设备寄存器
  * @param  devAddr 设备地址（7 位）
  * @param  regAddr 寄存器地址
  * @param  data 要写入的数据
  * @retval 操作结果
  */
int8_t SoftI2C_WriteByte(uint8_t devAddr, uint8_t regAddr, uint8_t data)
{
    SoftI2C_Lock();
    SoftI2C_Start();

    /* 发送设备地址（写模式） */
    SoftI2C_SendByte((uint8_t)((uint8_t)(devAddr << 1) | SOFT_I2C_DIRECTION_WRITE));
    if (SoftI2C_ReceiveAck() != 0)
    {
        SoftI2C_Stop();
        SoftI2C_UnLock();
        return SOFT_I2C_RESULT_NACK;
    }

    /* 发送寄存器地址 */
    SoftI2C_SendByte(regAddr);
    if (SoftI2C_ReceiveAck() != 0)
    {
        SoftI2C_Stop();
        SoftI2C_UnLock();
        return SOFT_I2C_RESULT_NACK;
    }

    /* 发送数据 */
    SoftI2C_SendByte(data);
    if (SoftI2C_ReceiveAck() != 0)
    {
        SoftI2C_Stop();
        SoftI2C_UnLock();
        return SOFT_I2C_RESULT_NACK;
    }

    SoftI2C_Stop();
    SoftI2C_UnLock();

    return SOFT_I2C_RESULT_OK;
}

/**
  * @brief  从 I2C 设备寄存器读取单个字节
  * @param  devAddr 设备地址（7 位）
  * @param  regAddr 寄存器地址
  * @param  data 读取数据的缓冲区指针
  * @retval 操作结果
  */
int8_t SoftI2C_ReadByte(uint8_t devAddr, uint8_t regAddr, uint8_t *data)
{
    if (data == NULL)
    {
        return SOFT_I2C_RESULT_ERROR;
    }

    SoftI2C_Lock();
    SoftI2C_Start();

    /* 发送设备地址（写模式） */
    SoftI2C_SendByte((uint8_t)((uint8_t)(devAddr << 1) | SOFT_I2C_DIRECTION_WRITE));
    if (SoftI2C_ReceiveAck() != 0)
    {
        SoftI2C_Stop();
        SoftI2C_UnLock();
        return SOFT_I2C_RESULT_NACK;
    }

    /* 发送寄存器地址 */
    SoftI2C_SendByte(regAddr);
    if (SoftI2C_ReceiveAck() != 0)
    {
        SoftI2C_Stop();
        SoftI2C_UnLock();
        return SOFT_I2C_RESULT_NACK;
    }

    /* 重复起始信号，切换为读模式 */
    SoftI2C_Start();
    SoftI2C_SendByte((uint8_t)((uint8_t)(devAddr << 1) | SOFT_I2C_DIRECTION_READ));
    if (SoftI2C_ReceiveAck() != 0)
    {
        SoftI2C_Stop();
        SoftI2C_UnLock();
        return SOFT_I2C_RESULT_NACK;
    }

    /* 读取数据并发送非应答 */
    *data = SoftI2C_ReceiveByte();
    SoftI2C_SendAck(1);

    SoftI2C_Stop();
    SoftI2C_UnLock();

    return SOFT_I2C_RESULT_OK;
}

/**
  * @brief  从 I2C 设备读取单个寄存器并返回其数值
  * @param  devAddr 设备地址（7 位）
  * @param  regAddr 寄存器地址
  * @retval 读取的数据，失败返回 0
  */
int8_t SoftI2C_ReadReg(uint8_t devAddr, uint8_t regAddr)
{
    uint8_t data = 0x00U;

    if (SoftI2C_ReadByte(devAddr, regAddr, &data) != SOFT_I2C_RESULT_OK)
    {
        return 0;
    }

    return (int8_t)data;
}

/**
  * @brief  写入多个字节到 I2C 设备
  * @param  devAddr 设备地址（7 位）
  * @param  regAddr 寄存器地址
  * @param  data 要写入的数据缓冲区指针
  * @param  length 数据长度
  * @retval 操作结果
  */
int8_t SoftI2C_WriteMultiBytes(uint8_t devAddr, uint8_t regAddr, const uint8_t *data, uint16_t length)
{
    uint16_t i;

    if ((data == NULL) || (length == 0U))
    {
        return SOFT_I2C_RESULT_ERROR;
    }

    SoftI2C_Lock();
    SoftI2C_Start();

    /* 发送设备地址（写模式） */
    SoftI2C_SendByte((uint8_t)((uint8_t)(devAddr << 1) | SOFT_I2C_DIRECTION_WRITE));
    if (SoftI2C_ReceiveAck() != 0)
    {
        SoftI2C_Stop();
        SoftI2C_UnLock();
        return SOFT_I2C_RESULT_NACK;
    }

    /* 发送寄存器地址 */
    SoftI2C_SendByte(regAddr);
    if (SoftI2C_ReceiveAck() != 0)
    {
        SoftI2C_Stop();
        SoftI2C_UnLock();
        return SOFT_I2C_RESULT_NACK;
    }

    /* 连续写入数据 */
    for (i = 0; i < length; i++)
    {
        SoftI2C_SendByte(data[i]);
        if (SoftI2C_ReceiveAck() != 0)
        {
            SoftI2C_Stop();
            SoftI2C_UnLock();
            return SOFT_I2C_RESULT_NACK;
        }
    }

    SoftI2C_Stop();
    SoftI2C_UnLock();

    return SOFT_I2C_RESULT_OK;
}

/**
  * @brief  从 I2C 设备读取多个字节
  * @param  devAddr 设备地址（7 位）
  * @param  regAddr 寄存器地址
  * @param  data 读取数据的缓冲区指针
  * @param  length 要读取的数据长度
  * @retval 操作结果
  */
int8_t SoftI2C_ReadMultiBytes(uint8_t devAddr, uint8_t regAddr, uint8_t *data, uint16_t length)
{
    uint16_t i;

    if ((data == NULL) || (length == 0U))
    {
        return SOFT_I2C_RESULT_ERROR;
    }

    SoftI2C_Lock();
    SoftI2C_Start();

    /* 发送设备地址（写模式） */
    SoftI2C_SendByte((uint8_t)((uint8_t)(devAddr << 1) | SOFT_I2C_DIRECTION_WRITE));
    if (SoftI2C_ReceiveAck() != 0)
    {
        SoftI2C_Stop();
        SoftI2C_UnLock();
        return SOFT_I2C_RESULT_NACK;
    }

    /* 发送寄存器地址 */
    SoftI2C_SendByte(regAddr);
    if (SoftI2C_ReceiveAck() != 0)
    {
        SoftI2C_Stop();
        SoftI2C_UnLock();
        return SOFT_I2C_RESULT_NACK;
    }

    /* 重复起始信号，切换为读模式 */
    SoftI2C_Start();
    SoftI2C_SendByte((uint8_t)((uint8_t)(devAddr << 1) | SOFT_I2C_DIRECTION_READ));
    if (SoftI2C_ReceiveAck() != 0)
    {
        SoftI2C_Stop();
        SoftI2C_UnLock();
        return SOFT_I2C_RESULT_NACK;
    }

    /* 连续读取数据，最后一个字节发送 NACK */
    for (i = 0; i < length; i++)
    {
        data[i] = SoftI2C_ReceiveByte();
        SoftI2C_SendAck((uint8_t)(i == (uint16_t)(length - 1U)));
    }

    SoftI2C_Stop();
    SoftI2C_UnLock();

    return SOFT_I2C_RESULT_OK;
}

/**
  * @brief  探测 I2C 设备是否存在
  * @param  devAddr 设备地址（7 位）
  * @retval SOFT_I2C_RESULT_OK-设备存在，SOFT_I2C_RESULT_NACK-设备无应答
  */
int8_t SoftI2C_ProbeDevice(uint8_t devAddr)
{
    SoftI2C_Lock();
    SoftI2C_Start();

    /* 发送设备地址（写模式） */
    SoftI2C_SendByte((uint8_t)((uint8_t)(devAddr << 1) | SOFT_I2C_DIRECTION_WRITE));
    if (SoftI2C_ReceiveAck() != 0)
    {
        SoftI2C_Stop();
        SoftI2C_UnLock();
        return SOFT_I2C_RESULT_NACK;
    }

    SoftI2C_Stop();
    SoftI2C_UnLock();

    return SOFT_I2C_RESULT_OK;
}
