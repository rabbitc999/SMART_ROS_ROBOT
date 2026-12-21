#ifndef __BSP_PARAM_H
#define __BSP_PARAM_H

#include "bsp_system.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * 参数区：占用 Flash 最后一个扇区（Sector 7，128 KB，0x08060000 ~ 0x0807FFFF）
 *
 * 代码区在链接脚本里被限制为 0x00060000（384 KB），扇区 7 被排除在链接范围外，
 * 代码一旦超界会直接链接失败，不会出现"参数被固件覆盖"这类隐性事故。
 *
 * 存储方式为整段重写：先擦除整个扇区再按字编程，不做增量更新。
 * 代价是擦除期间 CPU 取指会被挂起约 1 秒，因此 Param_Save() 只能在前台空闲时调用，
 * 函数内部会先停车再擦写。Sector 7 的擦写寿命为 10k 次，按每次实验存一次估算够用很久。
 */

#define PARAM_FLASH_ADDR            0x08060000U
#define PARAM_FLASH_SECTOR          FLASH_SECTOR_7

#define PARAM_MAGIC                 0x5041524DU  /* 'PARM' */
#define PARAM_VERSION               5U

/*
 * 电机路数写死为 4，不引用 MOTOR_COUNT。
 * bsp_motor.h 在文件开头就 include bsp_system.h，汇总头再回头 include 各 bsp 头时，
 * bsp_motor.h 的枚举尚未定义；此处若用 MOTOR_COUNT 会报 undeclared identifier，
 * 与 bsp_key.h 里那处环形包含是同一个成因。
 */
#define PARAM_MOTOR_COUNT           4U

/*
 * 结构体固定 100 字节，正好 25 个 Flash 字。
 * v4（2026-11-29）加了尾灯 5 个字节，从 92 涨到 96；
 * v5（2026-11-29）加了电池电压校准系数 batteryRevise，涨到 100。
 * 老固件写的参数因版本号不符会整体按默认值处理，升级后需要重新 param save。
 * 字段新增时同步递增 PARAM_VERSION，并在 Param_Load() 里按版本做迁移或回落默认值。
 * CRC 覆盖 crc32 之前的全部字节。
 */
/**
  * @brief  参数区数据结构，存于 Flash Sector 7
  */
typedef struct __Param_T
{
    uint32_t magic;                          /* PARAM_MAGIC */
    uint16_t version;                        /* PARAM_VERSION */
    uint16_t size;                           /* sizeof(Param_T) */

    /* ---- 电机标定 ---- */
    int8_t   motorDir[PARAM_MOTOR_COUNT];        /* 方向表，+1 表示正占空比 = 前进 */
    float    countsPerMeter[PARAM_MOTOR_COUNT];  /* 每米脉冲数，0 表示未标定 */
    uint16_t deadZone[PARAM_MOTOR_COUNT][2];     /* [0] 正向 [1] 反向，单位 0.1%，0 表示未标定 */

    /* ---- 速度环，默认 0 表示未整定 ---- */
    float    speedKp;
    float    speedKi;

    /* ---- 外设默认值 ---- */
    uint8_t  headlightDefault;               /* 上电前照灯亮度 0~100，默认 0 */
    uint8_t  beepEnable;                     /* 1 允许发声 */
    int8_t   encoderSign[PARAM_MOTOR_COUNT]; /* 编码器计数极性，+1/-1 */

    /* ---- 尾灯（PC7 两颗 WS2812）---- */
    uint8_t  rearLightMode;                  /* RearLightMode_T：0 常灭 1 自动 2 自定义 */
    uint8_t  rearLightBright;                /* 亮度 0~100，默认 0（上电不亮） */
    uint8_t  rearLightR;                     /* 自定义颜色，0~255，最亮时的值 */
    uint8_t  rearLightG;
    uint8_t  rearLightB;
    uint8_t  reserve;                        /* 预留，保持 4 字节对齐 */

    /* ---- 磁力计标定（9 轴模式用），由 att magcal 生成 ---- */
    float    magOffset[3];                   /* 硬磁偏置，单位 uT */
    float    magScale[3];                    /* 软磁比例，1.0 表示未缩放 */
    uint8_t  magCalValid;                    /* 1 表示上面两组值有效 */
    uint8_t  pad[3];                         /* 对齐到 4 字节 */

    /* ---- 电池电压（逻辑上属于外设，放这里是为了接在 pad 后面保持 4 字节对齐）---- */
    float    batteryRevise;                  /* 分压换算修正系数，默认 0.99；bat cal 写入 */

    uint32_t crc32;                          /* 前面所有字节的 CRC32 */
} Param_T;

/**
  * @brief  初始化参数区：载入 Flash 参数，无效时填充默认值（不写 Flash）
  * @return 无返回值
  */
void            Param_Init(void);          /* 载入；内容无效则用默认值填 RAM，不写 Flash */
/**
  * @brief  把 RAM 中的参数下发到各硬件模块
  * @return 无返回值
  */
void            Param_Apply(void);         /* 把 RAM 参数下发到各模块 */
/**
  * @brief  获取当前 RAM 参数的只读指针
  * @return 指向参数结构体的只读指针
  */
const Param_T  *Param_Get(void);
/**
  * @brief  把当前 RAM 参数写入 Flash（擦写期间会停车）
  * @return 0=成功，非 0=擦写失败
  */
/**
  * @brief  获取当前 RAM 参数的可写指针
  * @return 指向参数结构体的可写指针
  */
Param_T        *Param_Working(void);       /* 可写指针，改完记得 Param_Save() */

/**
  * @brief  把 RAM 参数恢复为出厂默认值，不写 Flash
  * @return 无返回值
  */
void            Param_ResetDefaults(void); /* 只重置 RAM，不动 Flash */
uint8_t         Param_Save(void);          /* 0 = 成功，非 0 = 擦写失败 */
/**
  * @brief  从 Flash 载入参数到 RAM
  * @return 0=成功，非 0=Flash 内容无效
  */
uint8_t         Param_Load(void);          /* 0 = 成功，非 0 = Flash 内容无效 */
/**
  * @brief  判断 Flash 中是否存在有效参数
  * @return 1=存在有效参数，0=无
  */
uint8_t         Param_IsStored(void);      /* 1 表示 Flash 里有一份有效参数 */
/**
  * @brief  计算参数数据的 CRC32 校验值
  * @param  data 数据缓冲区
  * @param  length 数据长度
  * @return CRC32 校验值
  */
uint32_t        Param_Crc32(const uint8_t *data, uint32_t length);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_PARAM_H */
