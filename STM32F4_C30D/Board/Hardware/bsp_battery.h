#ifndef __BSP_BATTERY_H
#define __BSP_BATTERY_H

#include "bsp_system.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ADC1 通道定义（与官方参考源码引脚一致，不可更改） */
#define BATTERY_ADC_VOLTAGE_CH        ADC_CHANNEL_8  /* PB0 电池电压，分压比 11:1 */
#define BATTERY_ADC_POTENTIOMETER_CH  ADC_CHANNEL_9  /* PB1 车型选择电位器 */
#define BATTERY_ADC_SENSOR_LEFT_CH    ADC_CHANNEL_14 /* PC4 电磁/CCD 左 */
#define BATTERY_ADC_SENSOR_RIGHT_CH   ADC_CHANNEL_4  /* PA4 电磁/CCD 右 */
#define BATTERY_ADC_SENSOR_MIDDLE_CH  ADC_CHANNEL_5  /* PA5 电磁/CCD 中 */

/* 电池电压换算参数 */
#define BATTERY_ADC_FULL_SCALE   4096U    /* 12 位 ADC 满量程 */
#define BATTERY_ADC_VREF         3.3f     /* 名义参考电压（V），仅作 VREFINT 不可信时的兜底 */
#define BATTERY_VOLTAGE_RATIO    11.0f    /* 分压电阻比 */
/*
 * 校准系数出厂值。
 *
 * 原来是 0.99，那是"假设 Vref=3.3V"年代用来把读偏的电压拉回来的补偿。
 * 现在 Vref 改成由 VREFINT 实测（本板 3.239V），11:1 分压也核实过，
 * 实测 11.5V 电池时 raw 1323 -> 11506mV，误差 6mV，0.99 反而是多余的下偏 1%。
 * 所以定成 1.00，让 bat cal 只在真的有偏差时才动它。
 */
#define BATTERY_VOLTAGE_REVISE   1.00f    /* 校准系数出厂值，运行值由参数区下发 */

/*
 * 修正系数的合法区间。参数区是外部可写的 Flash，被写坏（或换板子带过来一份
 * 别人的参数）时不能让它把电压算成天文数字，Battery_SetRevise() 会拒绝区间外的值。
 * bat cal <实测mV> 换算出来的系数一定落在这里面：11:1 分压 ±20% 也就 0.8~1.2。
 */
#define BATTERY_REVISE_MIN       0.50f
#define BATTERY_REVISE_MAX       2.00f

/*
 * 每次读电压的平均次数。
 *
 * 单次采样抖 ±2 LSB，1 LSB 折到电池端就是 8.7 mV（3.24V/4096 x 11）。
 * 而主界面百分比 1% = 27 mV，4 次平均的噪声正好跨过一个百分点，数字会来回跳。
 * 16 次把噪声压到一半以内，代价 16 x 26us ≈ 0.42ms，100ms 刷一帧占 0.4% CPU。
 */
#define BATTERY_ADC_AVG_TIMES    16U

/*
 * 内部基准与 VDDA 自测
 *
 * 原来按 VREF 恒等于 3.3V 换算，但 3V3 的实际值随负载和批次在 3.25~3.35 之间飘，
 * 经 11:1 分压折算到电池端就是 100~200mV 的系统误差，换块板子还要重新标。
 * STM32F4 内部有 VREFINT（ADC1_IN17，典型 1.21V），出厂时在 30 度、VDDA=3.3V 下
 * 测过一个 12 位值存在系统存储区 0x1FFF7A2A，拿它就能反算真实 VDDA：
 *
 *     VDDA = 3300mV * VREFINT_CAL / raw(IN17)
 *
 * 这个式子和 LL 库 __LL_ADC_CALC_VREFANALOG_VOLTAGE 一致，连芯片之间 VREFINT
 * 本身的散布一起消掉了，比"假设 3.3V"准一个量级。
 */
#define BATTERY_VREFINT_CH          ADC_CHANNEL_VREFINT
#define BATTERY_VREFINT_CAL_ADDR    ((const uint16_t *)0x1FFF7A2AU)
#define BATTERY_VREFINT_CAL_VREF    3300U   /* 出厂校准时的 VDDA，单位 mV */
#define BATTERY_VDDA_MIN_MV         2800U   /* 反算结果超出这个区间就认为不可信 */
#define BATTERY_VDDA_MAX_MV         3600U

/**
  * @brief  初始化电池电压 ADC，自校准并通过 VREFINT 反算 VDDA
  * @return 无返回值
  */
void Battery_Init(void);
/**
  * @brief  读取指定 ADC 通道的原始采样值
  * @param  channel ADC 通道号
  * @return 12 位原始采样值
  */
uint16_t Battery_GetAdc(uint32_t channel);
/**
  * @brief  获取电池电压（伏），内部做多次平均与修正系数换算
  * @return 电池电压，单位 V
  */
float Battery_GetVoltage(void);
/**
  * @brief  读取车型选择电位器的采样值
  * @return 电位器 ADC 采样值
  */
uint16_t Battery_GetPotentiometer(void);

/* 读一次 VREFINT 重算 VDDA 并缓存，返回 VDDA(mV)；读数不合理时退回 3300。
   开机时 Battery_Init() 会调一次，之后换算电压直接用缓存值，
   不在刷新循环里多做一次转换 */
/**
  * @brief  读一次 VREFINT 重算并缓存 VDDA
  * @return 反算得到的 VDDA，单位 mV
  */
uint16_t Battery_UpdateVdda(void);
/**
  * @brief  获取缓存的 VDDA 电压
  * @return VDDA 电压，单位 mV
  */
uint16_t Battery_GetVddaMv(void);

/* 修正系数：由 Param_Apply() 在参数载入/恢复默认后下发，
   bat cal 命令换算出的新值也走这里；区间外的输入直接忽略 */
/**
  * @brief  设置电压修正系数（区间外输入被忽略）
  * @param  revise 修正系数
  * @return 无返回值
  */
void Battery_SetRevise(float revise);
/**
  * @brief  获取当前电压修正系数
  * @return 当前修正系数
  */
float Battery_GetRevise(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_BATTERY_H */
