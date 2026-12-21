#include <stddef.h>
#include "bsp_param.h"
#include "bsp_rearlight.h"
#include "bsp_chassis.h"

/* RAM 中的工作副本，所有读写都走它，只有 Param_Save() 才落 Flash */
static Param_T s_Param;

/* Flash 中是否存在一份校验通过的参数 */
static uint8_t s_Stored = 0U;

/* 参数结构体校验和覆盖的长度：crc32 字段之前 */
#define PARAM_CRC_LEN   ((uint32_t)offsetof(Param_T, crc32))

/* 结构体尺寸自检：v4 固定 96 字节，等于 24 个 Flash 字（加尾灯 5 字节后涨的） */
typedef char Param_SizeCheck[(sizeof(Param_T) == 100U) ? 1 : -1];

/**
  * @brief  计算参数数据的 CRC32 校验值
  * @param  data 数据缓冲区
  * @param  length 数据长度
  * @return CRC32 校验值
  */
uint32_t Param_Crc32(const uint8_t *data, uint32_t length)
{
    uint32_t crc = 0xFFFFFFFFU;
    uint32_t i;
    uint8_t  bit;

    for (i = 0U; i < length; i++)
    {
        crc ^= (uint32_t)data[i];
        for (bit = 0U; bit < 8U; bit++)
        {
            if ((crc & 1U) != 0U)
            {
                crc = (crc >> 1) ^ 0xEDB88320U;
            }
            else
            {
                crc >>= 1;
            }
        }
    }

    return ~crc;
}

/**
  * @brief  填入默认参数
  * @param  无
  * @retval 无
  * @note   方向表沿用实物标定结论 A=+1、B=-1，C/D 未接轮先给 +1。
  *         每米脉冲数、死区、速度环参数全部给 0，表示"未标定"，
  *         读取方必须先判 0 再决定是否使用，不能直接把 0 当有效值算。
  */
void Param_ResetDefaults(void)
{
    uint8_t i;
    uint8_t j;

    Memory_Set(&s_Param, 0, sizeof(Param_T));

    s_Param.magic   = PARAM_MAGIC;
    s_Param.version = PARAM_VERSION;
    s_Param.size    = (uint16_t)sizeof(Param_T);

    for (i = 0U; i < (uint8_t)PARAM_MOTOR_COUNT; i++)
    {
        s_Param.motorDir[i] = (int8_t)(+1);
        for (j = 0U; j < 2U; j++)
        {
            s_Param.deadZone[i][j] = 0U;
        }
    }
    s_Param.motorDir[1] = (int8_t)(-1);

    /* 每米计数给理论值：4 倍频 x 13 线 x 减速比 30 / (pi x 85mm) = 5841.9，
       实测后可用标定值覆盖（轮胎受压后有效周长略小，标定值会比理论值稍大）；
       速度环增益为一组保守起始值，实车再调 */
    for (i = 0U; i < (uint8_t)PARAM_MOTOR_COUNT; i++)
    {
        s_Param.countsPerMeter[i] = CHASSIS_COUNTS_PER_METER;
    }
    s_Param.speedKp = 100.0f;
    s_Param.speedKi = 400.0f;

    /* 灯默认全灭：前照灯 0%，尾灯 0% 亮度。
       尾灯模式给"自动"，这样把亮度抬起来就会直接有转向/倒车灯，
       不用再单独切模式；自定义颜色先给红色，切到 custom 立刻能看见 */
    s_Param.headlightDefault = 0U;
    s_Param.beepEnable       = 1U;

    s_Param.rearLightMode   = (uint8_t)REAR_LIGHT_MODE_AUTO;
    s_Param.rearLightBright = 0U;
    s_Param.rearLightR      = 255U;
    s_Param.rearLightG      = 0U;
    s_Param.rearLightB      = 0U;

    /* 磁力计默认按未标定处理：偏置 0、比例 1、有效位 0 */
    for (i = 0U; i < 3U; i++)
    {
        s_Param.magOffset[i] = 0.0f;
        s_Param.magScale[i]  = 1.0f;
    }
    s_Param.magCalValid = 0U;

    /* 电池校准系数出厂值跟编译期常量保持一致，bat cal 之后才会变 */
    s_Param.batteryRevise = BATTERY_VOLTAGE_REVISE;

    /* 编码器极性默认取电机方向的相反数。
       依据实测：给 A、B 正向 PWM 时编码器计数为负，而 A 正向 PWM 即前进、
       B 因镜像安装需要取反才是前进，两者合起来正好是 -motorDir。 */
    for (i = 0U; i < (uint8_t)PARAM_MOTOR_COUNT; i++)
    {
        s_Param.encoderSign[i] = (int8_t)(-s_Param.motorDir[i]);
    }
}

/**
  * @brief  校验一段参数是否可用
  * @param  p 待校验参数
  * @retval 1-有效，0-无效
  * @note   除魔数、版本、长度、CRC 外还做范围检查，
  *         防止 Flash 半擦除或写入中断后残留的"看似合法"数据被采纳。
  */
static uint8_t Param_IsValid(const Param_T *p)
{
    uint8_t i;

    if (p->magic != PARAM_MAGIC)  { return 0U; }
    if (p->version != PARAM_VERSION) { return 0U; }
    if (p->size != (uint16_t)sizeof(Param_T)) { return 0U; }
    if (p->crc32 != Param_Crc32((const uint8_t *)p, PARAM_CRC_LEN)) { return 0U; }

    for (i = 0U; i < (uint8_t)PARAM_MOTOR_COUNT; i++)
    {
        if ((p->motorDir[i] != (int8_t)(+1)) && (p->motorDir[i] != (int8_t)(-1)))
        {
            return 0U;
        }
        if ((p->encoderSign[i] != (int8_t)(+1)) && (p->encoderSign[i] != (int8_t)(-1)))
        {
            return 0U;
        }
    }

    if (p->headlightDefault > 100U) { return 0U; }
    if (p->beepEnable > 1U)         { return 0U; }
    if (p->rearLightMode > (uint8_t)REAR_LIGHT_MODE_CUSTOM) { return 0U; }
    if (p->rearLightBright > 100U)  { return 0U; }

    /* 磁力计标定：有效位只能是 0/1；标了就必须在合理范围内，
       否则宁可按未标定处理（置 0 位），也好过把离谱的偏置发给解算 */
    if (p->magCalValid > 1U) { return 0U; }
    if ((p->batteryRevise < BATTERY_REVISE_MIN) ||
        (p->batteryRevise > BATTERY_REVISE_MAX)) { return 0U; }
    if (p->magCalValid == 1U)
    {
        for (i = 0U; i < 3U; i++)
        {
            if ((p->magOffset[i] > 200.0f) || (p->magOffset[i] < -200.0f))
            {
                return 0U;
            }
            if ((p->magScale[i] < 0.5f) || (p->magScale[i] > 2.0f))
            {
                return 0U;
            }
        }
    }

    return 1U;
}

/**
  * @brief  从 Flash 载入参数到 RAM
  * @return 0=成功，非 0=Flash 内容无效
  */
uint8_t Param_Load(void)
{
    const Param_T *pFlash = (const Param_T *)PARAM_FLASH_ADDR;

    if (Param_IsValid(pFlash) == 0U)
    {
        s_Stored = 0U;
        return 1U;
    }

    Memory_Copy(&s_Param, pFlash, sizeof(Param_T));
    s_Stored = 1U;
    return 0U;
}

/**
  * @brief  把当前 RAM 参数写入 Flash（擦写期间会停车）
  * @return 0=成功，非 0=擦写失败
  */
uint8_t Param_Save(void)
{
    FLASH_EraseInitTypeDef eraseInit;
    uint32_t sectorError = 0U;
    uint32_t word;
    uint32_t i;
    uint32_t addr = PARAM_FLASH_ADDR;
    const uint32_t *src;
    uint8_t  result = 1U;
    uint8_t  savedEnable;

    /* CRC 必须在写之前算好，且只覆盖 crc32 之前的字节 */
    s_Param.magic   = PARAM_MAGIC;
    s_Param.version = PARAM_VERSION;
    s_Param.size    = (uint16_t)sizeof(Param_T);
    s_Param.crc32   = Param_Crc32((const uint8_t *)&s_Param, PARAM_CRC_LEN);

    /* 擦除期间 CPU 取指会被挂起约 1 秒，先把车停下，避免这 1 秒里电机继续转。
       软件使能标志先存后清，保存结束后再还回去——是否真正放开仍由 Motor_SetPWM()
       的总闸决定，所以这里恢复不会绕过使能开关和急停。 */
    savedEnable = g_MotorEnableFlag;
    Motor_Stop();
    g_MotorEnableFlag = 0U;

    if (HAL_FLASH_Unlock() != HAL_OK)
    {
        return 2U;
    }

    eraseInit.TypeErase    = FLASH_TYPEERASE_SECTORS;
    eraseInit.Sector       = PARAM_FLASH_SECTOR;
    eraseInit.NbSectors    = 1U;
    eraseInit.VoltageRange = FLASH_VOLTAGE_RANGE_3;

    /* 擦 Sector 7 期间 CPU 取指挂起约 1 秒，IDLE 钩子不会被调用，
       看门狗 3 秒窗口会被吃掉三分之一。这里在擦除前后各喂一次，
       把窗口重新拉满；**不要**在擦除过程中反复喂，那会把这段变成盲区。 */
    Watchdog_Feed();

    if (HAL_FLASHEx_Erase(&eraseInit, &sectorError) != HAL_OK)
    {
        (void)HAL_FLASH_Lock();
        return 3U;
    }

    /* 按字编程，16 个字 */
    src = (const uint32_t *)&s_Param;
    for (i = 0U; i < (sizeof(Param_T) / 4U); i++)
    {
        word = src[i];
        if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_WORD, addr, word) != HAL_OK)
        {
            result = 4U;
            break;
        }

    /* 擦除结束，立刻把窗口拉回满值 */
    Watchdog_Feed();
        addr += 4U;
    }

    (void)HAL_FLASH_Lock();

    g_MotorEnableFlag = savedEnable;

    if (result != 1U)
    {
        s_Stored = 0U;
        return result;
    }

    /* 回读校验，确认写进去的和 RAM 里的一致 */
    if (Param_IsValid((const Param_T *)PARAM_FLASH_ADDR) == 0U)
    {
        s_Stored = 0U;
        return 5U;
    }

    s_Stored = 1U;
    return 0U;
}

/**
  * @brief  初始化参数区：载入 Flash 参数，无效时填充默认值（不写 Flash）
  * @return 无返回值
  */
void Param_Init(void)
{
    Param_ResetDefaults();

    /* 只读取，不自动写。上电第一次没有有效参数是正常状态，
       由调用方决定何时 Param_Save()，避免每次开机都擦一遍扇区 */
    (void)Param_Load();
}

/**
  * @brief  把 RAM 中的参数下发到各硬件模块
  * @return 无返回值
  */
void Param_Apply(void)
{
    uint8_t i;

    for (i = 0U; i < (uint8_t)PARAM_MOTOR_COUNT; i++)
    {
        Motor_SetDirection((MotorSelect_T)i, s_Param.motorDir[i]);
    }

    if (s_Param.beepEnable != 0U)
    {
        Beep_Enable();
    }
    else
    {
        Beep_Disable();
    }

    /* 灯光：亮度与尾灯模式/颜色都可能被 param load/default 改过，统一在这里下发，
       保证命令、菜单、参数区三者不会各说各话 */
    Headlight_AllSetBrightness(s_Param.headlightDefault);
    RearLight_SetMode((RearLightMode_T)s_Param.rearLightMode);
    RearLight_SetBrightness(s_Param.rearLightBright);
    RearLight_SetColor(s_Param.rearLightR, s_Param.rearLightG, s_Param.rearLightB);

    /* 电池校准系数：param load / default 之后必须重新下发，否则命令改过的
       系数会留在驱动里，和参数区显示的值对不上 */
    Battery_SetRevise(s_Param.batteryRevise);

    /* 磁力计标定值交给 IMU 驱动，9 轴模式下读磁场时会自动套用 */
    Imu_SetMagCal(s_Param.magOffset, s_Param.magScale, s_Param.magCalValid);

    /* 每米计数可能被 param load / default 改过，底盘要跟着换换算常数 */
    Chassis_ReloadCalibration();
}

/**
  * @brief  获取当前 RAM 参数的只读指针
  * @return 指向参数结构体的只读指针
  */
const Param_T *Param_Get(void)
{
    return &s_Param;
}

/**
  * @brief  获取当前 RAM 参数的可写指针
  * @return 指向参数结构体的可写指针
  */
Param_T *Param_Working(void)
{
    return &s_Param;
}

/**
  * @brief  判断 Flash 中是否存在有效参数
  * @return 1=存在有效参数，0=无
  */
uint8_t Param_IsStored(void)
{
    return s_Stored;
}
