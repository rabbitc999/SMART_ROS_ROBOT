#ifndef _BSP_SOFT_I2C_H
#define _BSP_SOFT_I2C_H

#include "stm32f4xx_hal.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 软件 I2C 引脚：SCL = PB10，SDA = PB11 */
#define SOFT_I2C_SCL_PORT   GPIOB
#define SOFT_I2C_SCL_PIN    GPIO_PIN_10
#define SOFT_I2C_SDA_PORT   GPIOB
#define SOFT_I2C_SDA_PIN    GPIO_PIN_11

/* 超时时间宏定义 */
#define SOFT_I2C_TIMEOUT_MS 10U /* 超时时间：10ms */

/* I2C 操作结果枚举 */
/**
  * @brief  软件 I2C 操作结果枚举
  */
typedef enum __SoftI2cResult_T
{
    SOFT_I2C_RESULT_OK = 0,       /* 操作成功 */
    SOFT_I2C_RESULT_ERROR = -1,   /* 操作失败 */
    SOFT_I2C_RESULT_TIMEOUT = -2, /* 超时错误 */
    SOFT_I2C_RESULT_NACK = -3,    /* NACK 错误 */
    SOFT_I2C_RESULT_BUS_BUSY = -4 /* 总线忙错误 */
} SoftI2cResult_T;

/* I2C 传输方向枚举 */
/**
  * @brief  软件 I2C 读写方向枚举
  */
typedef enum __SoftI2cDirection_T
{
    SOFT_I2C_DIRECTION_WRITE = 0, /* 写操作 */
    SOFT_I2C_DIRECTION_READ = 1   /* 读操作 */
} SoftI2cDirection_T;

/* 底层时序接口 */
/**
  * @brief  初始化软件 I2C 的 SCL/SDA 引脚
  * @return 0=成功，非 0=失败
  */
int8_t SoftI2C_Init(void);
/**
  * @brief  产生 I2C 起始信号
  * @return 无返回值
  */
void SoftI2C_Start(void);
/**
  * @brief  产生 I2C 停止信号
  * @return 无返回值
  */
void SoftI2C_Stop(void);
/**
  * @brief  发送一个字节
  * @param  byte 待发送字节
  * @return 无返回值
  */
void SoftI2C_SendByte(uint8_t byte);
/**
  * @brief  接收一个字节
  * @return 接收到的字节
  */
uint8_t SoftI2C_ReceiveByte(void);
/**
  * @brief  发送一个应答位
  * @param  ackBit 0=应答，1=非应答
  * @return 无返回值
  */
void SoftI2C_SendAck(uint8_t ackBit);
/**
  * @brief  读取从机返回的应答位
  * @return 0=收到应答，1=非应答
  */
uint8_t SoftI2C_ReceiveAck(void);

/* 寄存器读写接口 */
/**
  * @brief  向指定设备寄存器写一个字节
  * @param  devAddr 7 位设备地址
  * @param  regAddr 寄存器地址
  * @param  data 待写入数据
  * @return 0=成功，非 0=失败
  */
int8_t SoftI2C_WriteByte(uint8_t devAddr, uint8_t regAddr, uint8_t data);
/**
  * @brief  从指定设备寄存器读一个字节
  * @param  devAddr 7 位设备地址
  * @param  regAddr 寄存器地址
  * @param  data 输出：读到的数据
  * @return 0=成功，非 0=失败
  */
int8_t SoftI2C_ReadByte(uint8_t devAddr, uint8_t regAddr, uint8_t *data);
/**
  * @brief  从指定设备寄存器读取值并直接返回
  * @param  devAddr 7 位设备地址
  * @param  regAddr 寄存器地址
  * @return 读到的字节，负值=失败
  */
int8_t SoftI2C_ReadReg(uint8_t devAddr, uint8_t regAddr);
/**
  * @brief  向指定设备寄存器连续写多个字节
  * @param  devAddr 7 位设备地址
  * @param  regAddr 起始寄存器地址
  * @param  data 数据缓冲区
  * @param  length 字节数
  * @return 0=成功，非 0=失败
  */
int8_t SoftI2C_WriteMultiBytes(uint8_t devAddr, uint8_t regAddr, const uint8_t *data, uint16_t length);
/**
  * @brief  从指定设备寄存器连续读多个字节
  * @param  devAddr 7 位设备地址
  * @param  regAddr 起始寄存器地址
  * @param  data 输出缓冲区
  * @param  length 字节数
  * @return 0=成功，非 0=失败
  */
int8_t SoftI2C_ReadMultiBytes(uint8_t devAddr, uint8_t regAddr, uint8_t *data, uint16_t length);
/**
  * @brief  探测总线上是否存在指定设备
  * @param  devAddr 7 位设备地址
  * @return 0=存在，非 0=未应答
  */
int8_t SoftI2C_ProbeDevice(uint8_t devAddr);

#ifdef __cplusplus
}
#endif

#endif /* _BSP_SOFT_I2C_H */
