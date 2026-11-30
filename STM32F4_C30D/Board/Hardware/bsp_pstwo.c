#include "bsp_pstwo.h"
#include "bsp_dwt.h"
#include "bsp_periph.h"

/* 手柄 9 字节数据缓冲区与 16 位按键状态 */
uint8_t g_Ps2Data[9] = { 0U };
uint16_t g_Ps2Handkey = 0U;

#if BSP_PS2_ENABLE

/* 按键索引与键值的映射表，与参考工程 MASK[] 一致 */
static const uint8_t s_Ps2Mask[16] = {
    PSB_SELECT, PSB_L3, PSB_R3, PSB_START,
    PSB_PAD_UP, PSB_PAD_RIGHT, PSB_PAD_DOWN, PSB_PAD_LEFT,
    PSB_L2, PSB_R2, PSB_L1, PSB_R1,
    PSB_GREEN, PSB_RED, PSB_BLUE, PSB_PINK
};

#endif /* BSP_PS2_ENABLE */

#if BSP_PS2_ENABLE

/**
  * @brief  向手柄发送一个命令字节并同时接收返回字节
  * @param  cmd 要发送的命令字节
  * @retval 无
  * @note   返回字节写入 g_Ps2Data[1]，软件模拟 SPI，高位先发。
  */
static void PS2_Cmd(uint8_t cmd)
{
    uint16_t ref;

    g_Ps2Data[1] = 0U;
    for (ref = 0x01U; ref < 0x0100U; ref <<= 1)
    {
        BSP_GPIO_WritePin(PS2_DO_PORT, PS2_DO_PIN, (cmd & ref) ? 1 : 0);

        BSP_GPIO_WritePin(PS2_CLK_PORT, PS2_CLK_PIN, 1);
        DWT_DelayUs(5);
        BSP_GPIO_WritePin(PS2_CLK_PORT, PS2_CLK_PIN, 0);
        DWT_DelayUs(5);
        BSP_GPIO_WritePin(PS2_CLK_PORT, PS2_CLK_PIN, 1);

        if (BSP_GPIO_ReadPin(PS2_DI_PORT, PS2_DI_PIN) != 0)
        {
            g_Ps2Data[1] = (uint8_t)(ref | g_Ps2Data[1]);
        }
    }
    DWT_DelayUs(16);
}

/**
  * @brief  向手柄发送一组配置命令
  * @param  cmd 主命令字
  * @param  params 参数数组指针
  * @param  length 参数个数
  * @retval 无
  */
static void PS2_SendCommand(uint8_t cmd, const uint8_t *params, uint8_t length)
{
    uint8_t i;

    if (params == NULL)
    {
        return;
    }

    BSP_GPIO_WritePin(PS2_CS_PORT, PS2_CS_PIN, 0);
    DWT_DelayUs(16);

    PS2_Cmd(0x01U); /* 开始命令 */
    PS2_Cmd(cmd);
    for (i = 0; i < length; i++)
    {
        PS2_Cmd(params[i]);
    }

    BSP_GPIO_WritePin(PS2_CS_PORT, PS2_CS_PIN, 1);
    DWT_DelayUs(16);
}

#endif /* BSP_PS2_ENABLE */

/**
  * @brief  初始化 PS2 手柄软件 SPI 引脚
  * @param  无
  * @retval 无
  * @note   BSP_PS2_ENABLE=0 时本函数为空，避免 PE8(CLK) 与 LED 冲突。
  */
void PS2_Init(void)
{
#if BSP_PS2_ENABLE
    /* DI 下拉输入；DO/CS/CLK 推挽输出 */
    BSP_GPIO_Init(PS2_DI_PORT, PS2_DI_PIN, IN_D);
    BSP_GPIO_Init(PS2_DO_PORT, PS2_DO_PIN, OUT_PP);
    BSP_GPIO_Init(PS2_CS_PORT, PS2_CS_PIN, OUT_PP);
    BSP_GPIO_Init(PS2_CLK_PORT, PS2_CLK_PIN, OUT_PP);

    /* 空闲状态：CS 拉高，CLK 与 DO 拉高 */
    BSP_GPIO_WritePin(PS2_CS_PORT, PS2_CS_PIN, 1);
    BSP_GPIO_WritePin(PS2_CLK_PORT, PS2_CLK_PIN, 1);
    BSP_GPIO_WritePin(PS2_DO_PORT, PS2_DO_PIN, 1);
#endif
}

/**
  * @brief  清空手柄数据缓冲区
  * @param  无
  * @retval 无
  */
void PS2_ClearData(void)
{
#if BSP_PS2_ENABLE
    uint8_t i;

    for (i = 0; i < 9U; i++)
    {
        g_Ps2Data[i] = 0U;
    }
    g_Ps2Handkey = 0U;
#endif
}

/**
  * @brief  读取手柄完整 9 字节数据
  * @param  无
  * @retval 无
  * @note   0x01 开始命令 + 0x42 请求数据，随后接收 7 个数据字节。
  */
void PS2_ReadData(void)
{
#if BSP_PS2_ENABLE
    uint8_t byte;
    uint16_t ref;

    PS2_ClearData();

    BSP_GPIO_WritePin(PS2_CS_PORT, PS2_CS_PIN, 0);
    DWT_DelayUs(16);

    PS2_Cmd(0x01U); /* 开始命令 */
    PS2_Cmd(0x42U); /* 请求数据 */

    /* 接收 7 个数据字节，高位先存 */
    for (byte = 2U; byte < 9U; byte++)
    {
        for (ref = 0x01U; ref < 0x100U; ref <<= 1)
        {
            BSP_GPIO_WritePin(PS2_CLK_PORT, PS2_CLK_PIN, 1);
            DWT_DelayUs(5);
            BSP_GPIO_WritePin(PS2_CLK_PORT, PS2_CLK_PIN, 0);
            DWT_DelayUs(5);
            BSP_GPIO_WritePin(PS2_CLK_PORT, PS2_CLK_PIN, 1);

            if (BSP_GPIO_ReadPin(PS2_DI_PORT, PS2_DI_PIN) != 0)
            {
                g_Ps2Data[byte] = (uint8_t)(ref | g_Ps2Data[byte]);
            }
        }
        DWT_DelayUs(16);
    }

    BSP_GPIO_WritePin(PS2_CS_PORT, PS2_CS_PIN, 1);
    DWT_DelayUs(16);
#endif
}

/**
  * @brief  解析当前按下的按键
  * @param  无
  * @retval 按键编号（1~16），0 表示无按键按下
  */
uint8_t PS2_DataKey(void)
{
#if BSP_PS2_ENABLE
    uint8_t index;

    PS2_ReadData();

    /* 16 个按键状态：按下为 0，未按下为 1 */
    g_Ps2Handkey = (uint16_t)(((uint16_t)g_Ps2Data[4] << 8) | g_Ps2Data[3]);

    for (index = 0; index < 16U; index++)
    {
        if ((g_Ps2Handkey & (1U << (s_Ps2Mask[index] - 1U))) == 0U)
        {
            return (uint8_t)(index + 1U);
        }
    }

    return 0U;
#else
    return 0U;
#endif
}

/**
  * @brief  获取摇杆模拟量
  * @param  channel 摇杆通道，取 PSS_RX / PSS_RY / PSS_LX / PSS_LY
  * @retval 摇杆模拟值（0~255），禁用或非法通道返回 128
  */
uint8_t PS2_AnalogData(uint8_t channel)
{
#if BSP_PS2_ENABLE
    if (channel >= 9U)
    {
        return 128U;
    }
    return g_Ps2Data[channel];
#else
    (void)channel;
    return 128U;
#endif
}

/**
  * @brief  判断手柄是否处于红灯（模拟）模式
  * @param  无
  * @retval 0-红灯模式，1-其他模式（含禁用状态）
  */
uint8_t PS2_RedLight(void)
{
#if BSP_PS2_ENABLE
    static const uint8_t s_Command[2] = { 0x01U, 0x42U };

    BSP_GPIO_WritePin(PS2_CS_PORT, PS2_CS_PIN, 0);
    PS2_Cmd(s_Command[0]);
    PS2_Cmd(s_Command[1]);
    BSP_GPIO_WritePin(PS2_CS_PORT, PS2_CS_PIN, 1);

    return (g_Ps2Data[1] == 0x73U) ? 0U : 1U;
#else
    return 1U;
#endif
}

/**
  * @brief  配置手柄为模拟模式并保存设置
  * @param  无
  * @retval 无
  * @note   连续 3 次短轮询后进入配置模式，开启模拟量并退出保存。
  */
void PS2_SetInit(void)
{
#if BSP_PS2_ENABLE
    static const uint8_t s_ShortPollParams[3] = { 0x00U, 0x00U, 0x00U };
    static const uint8_t s_EnterConfigParams[7] = { 0x00U, 0x01U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U };
    static const uint8_t s_AnalogModeParams[7] = { 0x00U, 0x01U, 0x03U, 0x00U, 0x00U, 0x00U, 0x00U };
    static const uint8_t s_ExitConfigParams[7] = { 0x00U, 0x00U, 0x5AU, 0x5AU, 0x5AU, 0x5AU, 0x5AU };
    uint8_t i;

    for (i = 0; i < 3U; i++)
    {
        PS2_SendCommand(0x42U, s_ShortPollParams, 3U);
    }

    PS2_SendCommand(0x43U, s_EnterConfigParams, 7U); /* 进入配置模式 */
    PS2_SendCommand(0x44U, s_AnalogModeParams, 7U);  /* 开启模拟量并锁存 */
    PS2_SendCommand(0x43U, s_ExitConfigParams, 7U);  /* 退出并保存配置 */
#endif
}

/**
  * @brief  设置手柄震动电机强度
  * @param  motor1 右侧小震动电机，0x00 关闭，其他值开启
  * @param  motor2 左侧大震动电机，0x40~0xFF 开启，值越大震动越强
  * @retval 无
  */
void PS2_Vibration(uint8_t motor1, uint8_t motor2)
{
#if BSP_PS2_ENABLE
    static const uint8_t s_VibrationParams[7] = { 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U };
    uint8_t params[7];

    params[0] = s_VibrationParams[0];
    params[1] = motor1;
    params[2] = motor2;
    params[3] = s_VibrationParams[3];
    params[4] = s_VibrationParams[4];
    params[5] = s_VibrationParams[5];
    params[6] = s_VibrationParams[6];

    PS2_SendCommand(0x42U, params, 7U);
#else
    (void)motor1;
    (void)motor2;
#endif
}
