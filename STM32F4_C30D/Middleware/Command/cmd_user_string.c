#include <math.h>
#include "cmd_string.h"
#include "cmd_config.h"
#include "cmd_port.h"
#include "bsp_system.h"
#include "bsp_version.h"
#include "net_link.h"
#include "app_pad.h"
#include "bsp_key_sm.h"   /* 按键事件/电平枚举（bsp_key.h 只做前置声明） */

/*
 * 移植说明（2026-11-28）：
 * 原 H743 版 cmd_user_string.c 有 1371 行，依赖 car.h / imu.h / arm_control.h /
 * file.h / storage.h / logger.h / expression.h / condition_task.h / simple_task.h，
 * 这些应用层模块在 F4 工程中都不存在，因此按现有 BSP 重写为精简命令集。
 *
 * 框架自带 list / help / test 三个基础命令（CMD_StrBaseInit），此处追加：
 *   ping                  连通性测试
 *   ver                   查看固件与时钟信息
 *   led <0|1|2>           0=灭 1=亮 2=翻转
 *   beep <0|1>            0=停 1=响 100ms
 *   light <0|1>           前照灯全开/全关（只改运行时）
 *   light front <0~100>   前照灯 PWM 亮度（写参数区 RAM，param save 后断电保持）
 *   light rear ...        尾灯 WS2812：mode off|auto|custom、bright <0~100>、rgb <r> <g> <b>
 *   bright <0~100>        前照灯亮度百分比（PWM 调光）
 *   home                  机械臂回中（广播 1500us，4 关节 0 度、爪子 50%）
 *   arm                   查看机械臂当前 x/z 与三个关节角
 *   arm <x> <z>           末端移动到指定坐标（mm），夹爪姿态自动选
 *   us                    读取前后超声波距离
 *   bat                   读取电池电压
 *   adc [scan|<ch>|ratio <mV>]  ADC 寄存器/VREFINT 体检，反查电压读数偏差
 *   stat                  读取系统运行状态
 *   strict <0|1>          HEX CRC 严格/宽松校验开关
 *   bcast <间隔ms|0>      0x04 状态帧周期广播开关
 *   motor <百分比>        4 路电机统一 PWM 百分比（-100~100）
 *   motor <A~D|all> <百分比>  指定电机 PWM 百分比
 *   mstop                 立即停全部电机
 *   mdir [<A~D|all> <-1|1>]  查看/设置电机方向系数
 *   enc [窗口ms]          读 4 路编码器计数（读后清零）
 */

/**
 * @brief 连通性测试命令
 * @param comX 串口号
 * @param packet 变量数据包（未使用）
 * @retval CMD_NO_ERROR
 */
static uint16_t CMD_StrPing(uint8_t comX, CmdStringDataPacket_T *packet)
{
    (void)packet;
    CMD_Printf(comX, "pong\r\n");
    return CMD_NO_ERROR;
}

/**
 * @brief 查看固件版本与系统时钟
 * @param comX 串口号
 * @param packet 变量数据包（未使用）
 * @retval CMD_NO_ERROR
 */
static uint16_t CMD_StrVersion(uint8_t comX, CmdStringDataPacket_T *packet)
{
    (void)packet;
    CMD_Printf(comX, "L150Pro_C30D BSP %s (STM32F407VET6), clock %lu MHz\r\n",
               BSP_VERSION_STR, (unsigned long)(SystemCoreClock / 1000000UL));
    return CMD_NO_ERROR;
}

/**
 * @brief 上位机链路信息：IP 与 WiFi 信号强度
 * @param comX 串口号
 * @param packet 变量数据包，参数 0 = ip / rssi
 * @retval CMD_NO_ERROR 或错误码
 * @note   板子还没有 WiFi 模块，这两个值先由本命令填写，OLED 主界面直接显示。
 *         以后接上 ESP8266 或上位机开始回传状态，只要改 NetLink_ 内部实现，
 *         主界面一行都不用动。
 */
static uint16_t CMD_StrNet(uint8_t comX, CmdStringDataPacket_T *packet)
{
    int16_t dbm;

    if (packet->count < 1U)
    {
        CMD_Printf(comX, "IP %s  WiFi %d dBm (%d%%)\r\n",
                   NetLink_GetIp(), (int)NetLink_GetRssi(),
                   (int)NetLink_GetRssiPercent());
        return CMD_NO_ERROR;
    }

    if (String_CompareWithoutCase(packet->varList[0].string, "ip", 2U) == 0)
    {
        if (packet->count < 2U)
        {
            CMD_PrintErr(comX, "用法: net ip <a.b.c.d>\r\n");
            return CMD_ERROR_PARAMENER_COUNT;
        }

        if (NetLink_SetIp(packet->varList[1].string) == 0U)
        {
            CMD_PrintErr(comX, "IP 格式不对，要 a.b.c.d，每段 0~255\r\n");
            return CMD_ERROR_PARAMENER_FORMAT;
        }

        CMD_Printf(comX, "IP 已设为 %s\r\n", NetLink_GetIp());
        return CMD_NO_ERROR;
    }

    if (String_CompareWithoutCase(packet->varList[0].string, "rssi", 4U) == 0)
    {
        if (packet->count < 2U)
        {
            CMD_PrintErr(comX, "用法: net rssi <-120~-1>，发 0 表示无数据\r\n");
            return CMD_ERROR_PARAMENER_COUNT;
        }

        dbm = (int16_t)packet->varList[1].intNumber;
        NetLink_SetRssi(dbm);

        if (NetLink_HasRssi() != 0U)
        {
            CMD_Printf(comX, "WiFi %d dBm (%d%%)\r\n",
                       (int)NetLink_GetRssi(), (int)NetLink_GetRssiPercent());
        }
        else
        {
            CMD_Printf(comX, "WiFi 读数已清除\r\n");
        }
        return CMD_NO_ERROR;
    }

    CMD_PrintErr(comX, "用法: net [ip <a.b.c.d>|rssi <-120~-1>]\r\n");
    return CMD_ERROR_PARAMENER_FORMAT;
}

/**
 * @brief LED 控制命令
 * @param comX 串口号
 * @param packet 变量数据包，参数 0=灭 1=亮 2=翻转
 * @retval CMD_NO_ERROR 或错误码
 */
static uint16_t CMD_StrLed(uint8_t comX, CmdStringDataPacket_T *packet)
{
    uint32_t action;

    if (packet->count < 1U)
    {
        CMD_PrintErr(comX, "用法: led <0|1|2>\r\n");
        return CMD_ERROR_PARAMENER_COUNT;
    }

    action = packet->varList[0].unsignedNumber;

    if (action == 0U)
    {
        LED_OFF();
        CMD_Printf(comX, "LED 已关闭\r\n");
    }
    else if (action == 1U)
    {
        LED_ON();
        CMD_Printf(comX, "LED 已点亮\r\n");
    }
    else if (action == 2U)
    {
        LED_Turn();
        CMD_Printf(comX, "LED 已翻转\r\n");
    }
    else
    {
        CMD_PrintErr(comX, "错误: 参数只能是 0/1/2\r\n");
        return CMD_ERROR_PARAMENER_FORMAT;
    }

    return CMD_NO_ERROR;
}

/**
 * @brief 蜂鸣器控制命令
 * @param comX 串口号
 * @param packet 变量数据包，参数 0=停止 1=响 100ms
 * @retval CMD_NO_ERROR 或错误码
 */
static uint16_t CMD_StrBeep(uint8_t comX, CmdStringDataPacket_T *packet)
{
    uint32_t count;

    if (packet->count < 1U)
    {
        CMD_PrintErr(comX, "用法: beep <0|N>   0=停 / N=响 N 声（每声 100ms，间隔 100ms）\r\n");
        return CMD_ERROR_PARAMENER_COUNT;
    }

    count = packet->varList[0].unsignedNumber;

    if (count == 0U)
    {
        Beep_Stop();
        CMD_Printf(comX, "蜂鸣器已停止\r\n");
    }
    else
    {
        /* 上限 20 声，避免误输入一个巨大的数让蜂鸣器响半天 */
        if (count > 20U)
        {
            count = 20U;
        }

        Beep_Enable(); /* Beep_On() 只有在 enable=1 时才真正输出高电平 */
        Beep_Play(100U, 100U, count);
        CMD_Printf(comX, "蜂鸣器: %lu 声（每声 100ms，间隔 100ms）\r\n",
                   (unsigned long)count);
    }

    return CMD_NO_ERROR;
}

/* 尾灯模式的中文说明，只用于回显；顺序必须与 RearLightMode_T 一致 */
static const char *const s_RearModeText[3] = { "常灭", "自动(转向/倒车)", "自定义" };

/**
 * @brief  回显尾灯当前状态（模式/亮度/颜色），light 与 light rear 共用
 * @param  comX: 串口号
 * @retval 无
 */
static void CMD_PrintRearState(uint8_t comX)
{
    const Param_T *p = Param_Get();
    uint8_t r;
    uint8_t g;
    uint8_t b;

    RearLight_GetColor(&r, &g, &b);

    CMD_Printf(comX, "尾灯 mode=%s %s  亮度 %u%%  自定义色 R%u G%u B%u\r\n",
               RearLight_ModeName(RearLight_GetMode()),
               s_RearModeText[(uint8_t)RearLight_GetMode()],
               (unsigned)RearLight_GetBrightness(),
               (unsigned)r, (unsigned)g, (unsigned)b);
    CMD_Printf(comX, "     参数区: mode=%u 亮度 %u%% 色 R%u G%u B%u\r\n",
               (unsigned)p->rearLightMode, (unsigned)p->rearLightBright,
               (unsigned)p->rearLightR, (unsigned)p->rearLightG, (unsigned)p->rearLightB);
}

/**
 * @brief 灯光控制命令：前照灯 PWM 与尾灯模式/颜色/亮度
 * @param comX 串口号
 * @param packet 变量数据包
 *        0 个参数           打印当前状态
 *        1 个数字           兼容老接口 light <0|1>，前照灯全灭/全亮，只改运行时
 *        front <0~100>      前照灯 PWM 亮度，写入参数区 RAM 并立即下发
 *        rear               打印尾灯状态
 *        rear mode <名>     切模式：off / auto / custom，不区分大小写
 *        rear bright <0~100> 尾灯亮度，两种模式都受它控制
 *        rear rgb <r> <g> <b> 自定义颜色 0~255，顺带切到 custom 模式
 * @retval CMD_NO_ERROR 或错误码
 * @note   写进 RAM 的项要断电保持还得 param save；
 *         尾灯自动模式的判定门限与闪灯节奏见 bsp_rearlight.c。
 *         颜色是"最亮时的值"，实际亮度再乘百分比，所以亮度 0 时给了颜色也看不见。
 */
static uint16_t CMD_StrLight(uint8_t comX, CmdStringDataPacket_T *packet)
{
    Param_T *p = Param_Working();
    const char *sub;
    RearLightMode_T mode;
    uint32_t n;
    uint32_t rv;
    uint32_t gv;
    uint32_t bv;

    /* ---- 不带参数：打印状态 ---- */
    if (packet->count < 1U)
    {
        CMD_Printf(comX, "前照灯 %u%%（左 %u%% 右 %u%%）\r\n",
                   (unsigned)p->headlightDefault,
                   (unsigned)Headlight_GetBrightness(HEADLIGHT_LEFT),
                   (unsigned)Headlight_GetBrightness(HEADLIGHT_RIGHT));
        CMD_PrintRearState(comX);
        CMD_Printf(comX, "用法: light <0|1> | light front <0~100> | "
                         "light rear [mode off|auto|custom|bright <0~100>|rgb <r> <g> <b>]\r\n");
        return CMD_NO_ERROR;
    }

    /* ---- 兼容老接口 light <0|1> ---- */
    if (packet->varList[0].type == CMD_STR_VAR_NUMBER)
    {
        if (packet->varList[0].unsignedNumber == 0U)
        {
            Headlight_AllOff();
            CMD_Printf(comX, "前照灯已关闭（仅运行时，参数区仍是 %u%%）\r\n",
                       (unsigned)p->headlightDefault);
        }
        else
        {
            Headlight_AllOn();
            CMD_Printf(comX, "前照灯已打开（仅运行时，参数区仍是 %u%%）\r\n",
                       (unsigned)p->headlightDefault);
        }
        return CMD_NO_ERROR;
    }

    sub = packet->varList[0].string;

    /* ---- light front <0~100> ---- */
    if (String_CompareWithoutCase(sub, "front", 6U) == 0)
    {
        if (packet->count < 2U)
        {
            CMD_PrintErr(comX, "用法: light front <0~100>\r\n");
            return CMD_ERROR_PARAMENER_COUNT;
        }

        n = packet->varList[1].unsignedNumber;
        if (n > 100U)
        {
            CMD_PrintErr(comX, "亮度只能是 0~100\r\n");
            return CMD_ERROR_PARAMENER_FORMAT;
        }

        p->headlightDefault = (uint8_t)n;
        Param_Apply(); /* 内部会 Headlight_AllSetBrightness() */
        CMD_Printf(comX, "前照灯 %u%%（已下发，param save 后断电保持）\r\n", (unsigned)n);
        return CMD_NO_ERROR;
    }

    if (String_CompareWithoutCase(sub, "rear", 5U) != 0)
    {
        CMD_PrintErr(comX, "未知子命令，可用 front / rear\r\n");
        return CMD_ERROR_PARAMENER_FORMAT;
    }

    /* ---- light rear ---- */
    if (packet->count < 2U)
    {
        CMD_PrintRearState(comX);
        return CMD_NO_ERROR;
    }

    sub = packet->varList[1].string;

    if (String_CompareWithoutCase(sub, "mode", 5U) == 0)
    {
        if (packet->count < 3U)
        {
            CMD_PrintErr(comX, "用法: light rear mode <off|auto|custom>\r\n");
            return CMD_ERROR_PARAMENER_COUNT;
        }

        if (RearLight_ParseMode(packet->varList[2].string, &mode) == 0U)
        {
            CMD_PrintErr(comX, "模式只能是 off / auto / custom\r\n");
            return CMD_ERROR_PARAMENER_FORMAT;
        }

        p->rearLightMode = (uint8_t)mode;
        Param_Apply();
        CMD_Printf(comX, "尾灯模式 %s %s（已下发，param save 后断电保持）\r\n",
                   RearLight_ModeName(mode), s_RearModeText[(uint8_t)mode]);
        return CMD_NO_ERROR;
    }

    if (String_CompareWithoutCase(sub, "bright", 7U) == 0)
    {
        if (packet->count < 3U)
        {
            CMD_PrintErr(comX, "用法: light rear bright <0~100>\r\n");
            return CMD_ERROR_PARAMENER_COUNT;
        }

        n = packet->varList[2].unsignedNumber;
        if (n > 100U)
        {
            CMD_PrintErr(comX, "亮度只能是 0~100\r\n");
            return CMD_ERROR_PARAMENER_FORMAT;
        }

        p->rearLightBright = (uint8_t)n;
        Param_Apply();
        CMD_Printf(comX, "尾灯亮度 %u%%（已下发，param save 后断电保持）\r\n", (unsigned)n);
        return CMD_NO_ERROR;
    }

    if (String_CompareWithoutCase(sub, "rgb", 4U) == 0)
    {
        if (packet->count < 5U)
        {
            CMD_PrintErr(comX, "用法: light rear rgb <r> <g> <b>，三个分量 0~255\r\n");
            return CMD_ERROR_PARAMENER_COUNT;
        }

        rv = packet->varList[2].unsignedNumber;
        gv = packet->varList[3].unsignedNumber;
        bv = packet->varList[4].unsignedNumber;
        if ((packet->varList[2].intNumber < 0) || (packet->varList[3].intNumber < 0) ||
            (packet->varList[4].intNumber < 0) || (rv > 255U) || (gv > 255U) || (bv > 255U))
        {
            CMD_PrintErr(comX, "三个分量都要是 0~255\r\n");
            return CMD_ERROR_PARAMENER_FORMAT;
        }

        p->rearLightR = (uint8_t)rv;
        p->rearLightG = (uint8_t)gv;
        p->rearLightB = (uint8_t)bv;

        /* 给出颜色即为需要点灯，随之一并切到自定义模式，免去单独下发模式命令 */
        p->rearLightMode = (uint8_t)REAR_LIGHT_MODE_CUSTOM;
        Param_Apply();

        CMD_Printf(comX, "尾灯自定义色 R%u G%u B%u，已切到 custom 模式\r\n",
                   (unsigned)rv, (unsigned)gv, (unsigned)bv);
        if (p->rearLightBright == 0U)
        {
            CMD_Printf(comX, "提示：当前亮度 0%%，还看不见，先发 light rear bright 50\r\n");
        }
        return CMD_NO_ERROR;
    }

    CMD_PrintErr(comX, "未知子命令，可用 mode / bright / rgb\r\n");
    return CMD_ERROR_PARAMENER_FORMAT;
}

/**
 * @brief 读取前后超声波距离
 * @param comX 串口号
 * @param packet 变量数据包（未使用）
 * @retval CMD_NO_ERROR
 * @note   距离为 3 次中值滤波后的结果，0 表示无回波（显示 FAR）
 */
static uint16_t CMD_StrUltrasonic(uint8_t comX, CmdStringDataPacket_T *packet)
{
    float frontCm;
    float backCm;

    (void)packet;

    frontCm = Ultrasonic_GetDistanceCm(ULTRASONIC_FRONT);
    backCm = Ultrasonic_GetDistanceCm(ULTRASONIC_BACK);

    if (frontCm <= 0.0f)
    {
        CMD_Printf(comX, "front: FAR\r\n");
    }
    else
    {
        CMD_Printf(comX, "front: %d cm\r\n", (int)(frontCm + 0.5f));
    }

    if (backCm <= 0.0f)
    {
        CMD_Printf(comX, "back : FAR\r\n");
    }
    else
    {
        CMD_Printf(comX, "back : %d cm\r\n", (int)(backCm + 0.5f));
    }

    return CMD_NO_ERROR;
}

/**
 * @brief 读取电池电压
 * @param comX 串口号
 * @param packet 变量数据包（未使用）
 * @retval CMD_NO_ERROR
 */
static uint16_t CMD_StrBattery(uint8_t comX, CmdStringDataPacket_T *packet)
{
    Param_T *p = Param_Working();
    float    mvNow;
    float    mvTrue;
    int      pct;

    /* bat cal <实测mV>：拿万用表读数和当前读数反算修正系数。
       11:1 分压或 3.3V 参考只要有 5% 偏差，读出来就差 0.6V，
       没有这条命令在整机上就永远纠正不了。 */
    if ((packet->count >= 1U) &&
        (packet->varList[0].type == CMD_STR_VAR_STRING) &&
        (strcmp(packet->varList[0].string, "cal") == 0))
    {
        if (packet->count < 2U)
        {
            CMD_Printf(comX, "用法: bat cal <万用表实测mV>   例: bat cal 12350\r\n");
            CMD_Printf(comX, "      先量电池两端电压，再把数字发进来\r\n");
            return CMD_NO_ERROR;
        }
        if (packet->varList[1].type != CMD_STR_VAR_NUMBER)
        {
            CMD_PrintErr(comX, "实测电压必须是数字，单位 mV，例如 bat cal 12350\r\n");
            return CMD_ERROR_PARAMENER_FORMAT;
        }

        mvTrue = packet->varList[1].floatNumber;
        if ((mvTrue < 5000.0f) || (mvTrue > 30000.0f))
        {
            CMD_PrintErr(comX, "实测电压应在 5000~30000 mV（5~30V）之间\r\n");
            return CMD_ERROR_PARAMENER_FORMAT;
        }

        mvNow = Battery_GetVoltage() * 1000.0f;
        if (mvNow < 1000.0f)
        {
            CMD_Printf(comX, "当前读数只有 %d mV，先确认电池接好再校准\r\n",
                       (int)mvNow);
            return CMD_NO_ERROR;
        }

        CMD_Printf(comX, "校准: 原读数 %d mV，实测 %d mV\r\n", (int)mvNow, (int)mvTrue);
        CMD_Printf(comX, "  系数 %.4f -> %.4f\r\n", p->batteryRevise,
                   p->batteryRevise * (mvTrue / mvNow));

        p->batteryRevise = p->batteryRevise * (mvTrue / mvNow);
        Param_Apply();

        CMD_Printf(comX, "  现在读数 %d mV  (系数 %.4f)\r\n",
                   (int)(Battery_GetVoltage() * 1000.0f), Battery_GetRevise());
        CMD_Printf(comX, "  要断电保持请执行 param save\r\n");
        return CMD_NO_ERROR;
    }

    mvNow = Battery_GetVoltage() * 1000.0f;

    CMD_Printf(comX, "battery: %d mV\r\n", (int)mvNow);
    CMD_Printf(comX, "  ADC %u / %u,  VDDA %u mV(VREFINT 实测),  分压 %.1f:1,  系数 %.4f\r\n",
               (unsigned)Battery_GetAdc(BATTERY_ADC_VOLTAGE_CH),
               (unsigned)BATTERY_ADC_FULL_SCALE,
               (unsigned)Battery_GetVddaMv(), (double)BATTERY_VOLTAGE_RATIO,
               Battery_GetRevise());

    /* 和主界面电池图标同一个折算：3S 锂电满 12.6V、空 9.9V */
    pct = (int)((mvNow - 9900.0f) * 100.0f / (12600.0f - 9900.0f));
    if (pct < 0)
    {
        pct = 0;
    }
    if (pct > 100)
    {
        pct = 100;
    }
    CMD_Printf(comX, "  %d%%（按 3S: 12.6V 满 / 9.9V 空）\r\n", pct);

    return CMD_NO_ERROR;
}

/* ADC 采样时间编码（SMPRx 每通道 3 位）-> 周期数 */
static const uint16_t s_AdcSmpCycles[8] = { 3U, 15U, 28U, 56U, 84U, 112U, 144U, 480U };

/* ADC 分辨率编码（CR1.RES）-> 位数文字 */
static const char * const s_AdcResText[4] = { "12bit", "10bit", "8bit", "6bit" };

/**
 * @brief 连续采样一个通道并统计
 * @param channel 通道号
 * @param min 输出最小值
 * @param max 输出最大值
 * @param avg 输出平均值
 * @retval 无
 */
static void CMD_AdcStat(uint32_t channel, uint16_t *min, uint16_t *max, uint16_t *avg)
{
    uint32_t sum = 0UL;
    uint16_t value;
    uint8_t  i;

    *min = 0xFFFFU;
    *max = 0U;
    for (i = 0U; i < BATTERY_ADC_AVG_TIMES; i++)
    {
        value = Battery_GetAdc(channel);
        sum += value;
        if (value < *min)
        {
            *min = value;
        }
        if (value > *max)
        {
            *max = value;
        }
    }
    *avg = (uint16_t)(sum / BATTERY_ADC_AVG_TIMES);
}

/**
 * @brief ADC 体检命令
 * @param comX 串口号
 * @param packet 变量数据包
 * @retval CMD_NO_ERROR
 * @note  现场没有示波器，判断"电压读得不对"到底是通道配错、基准不准还是分压比
 *        不对，只能把配置寄存器和原始值直接打出来看。三条自查主线：
 *          1. CR2.ADON / SQR3.SQ1    —— 到底在转哪个通道
 *          2. VREFINT 反算 VDDA      —— 换算用的参考电压对不对
 *          3. adc ratio <实测mV>     —— 11:1 这个常数对不对
 */
static uint16_t CMD_StrAdc(uint8_t comX, CmdStringDataPacket_T *packet)
{
    static const uint32_t chAll[] = {
        BATTERY_ADC_VOLTAGE_CH, BATTERY_ADC_POTENTIOMETER_CH,
        BATTERY_ADC_SENSOR_LEFT_CH, BATTERY_ADC_SENSOR_RIGHT_CH,
        BATTERY_ADC_SENSOR_MIDDLE_CH, BATTERY_VREFINT_CH
    };
    static const char * const chName[] = {
        "IN8  PB0 电池", "IN9  PB1 电位器", "IN14 PC4 左",
        "IN4  PA4 右", "IN5  PA5 中", "IN17 VREFINT"
    };

    uint16_t vMin;
    uint16_t vMax;
    uint16_t vAvg;
    uint16_t rMin;
    uint16_t rMax;
    uint16_t rAvg;
    uint32_t ccr;
    uint32_t cr1;
    uint32_t cr2;
    uint32_t smpr1;
    uint32_t smpr2;
    uint32_t sqr1;
    uint32_t sqr3;
    uint32_t sq1;
    uint32_t smp;
    uint32_t adcpre;
    uint32_t divClk;
    uint32_t hundredths;
    uint32_t cal;
    uint32_t vddaMv;
    uint32_t ch;
    uint32_t mvPin;
    uint32_t mvBat;
    uint32_t mvTrue;
    float    ratio;
    uint8_t  i;

    /* ---------------- 带子命令的分支 ---------------- */
    if (packet->count >= 1U)
    {
        if (packet->varList[0].type == CMD_STR_VAR_STRING)
        {
            if (strcmp(packet->varList[0].string, "scan") == 0)
            {
                vddaMv = Battery_GetVddaMv();
                CMD_Printf(comX, "通道扫描（各 %u 次平均，VDDA 按 %u mV 折算）\r\n",
                           (unsigned)BATTERY_ADC_AVG_TIMES, (unsigned)vddaMv);
                for (i = 0U; i < (uint8_t)(sizeof(chAll) / sizeof(chAll[0])); i++)
                {
                    CMD_AdcStat(chAll[i], &vMin, &vMax, &vAvg);
                    mvPin = (uint32_t)vAvg * vddaMv / BATTERY_ADC_FULL_SCALE;
                    CMD_Printf(comX, "  %s  raw %4u~%4u avg %4u -> %4u mV\r\n",
                               chName[i], (unsigned)vMin, (unsigned)vMax,
                               (unsigned)vAvg, (unsigned)mvPin);
                }
                return CMD_NO_ERROR;
            }

            if (strcmp(packet->varList[0].string, "ratio") == 0)
            {
                if ((packet->count < 2U) ||
                    (packet->varList[1].type != CMD_STR_VAR_NUMBER))
                {
                    CMD_PrintErr(comX, "用法: adc ratio <万用表实测电池mV>  例: adc ratio 12400\r\n");
                    return CMD_ERROR_PARAMENER_FORMAT;
                }

                mvTrue = (uint32_t)packet->varList[1].floatNumber;
                if ((mvTrue < 3000U) || (mvTrue > 40000U))
                {
                    CMD_PrintErr(comX, "实测电压应在 3000~40000 mV 之间\r\n");
                    return CMD_ERROR_PARAMENER_FORMAT;
                }

                vddaMv = Battery_GetVddaMv();
                CMD_AdcStat(BATTERY_ADC_VOLTAGE_CH, &vMin, &vMax, &vAvg);
                mvPin = (uint32_t)vAvg * vddaMv / BATTERY_ADC_FULL_SCALE;
                if (mvPin < 50U)
                {
                    CMD_Printf(comX, "引脚只有 %u mV，先确认电池接好、PB0 真接到分压点\r\n",
                               (unsigned)mvPin);
                    return CMD_NO_ERROR;
                }

                ratio = (float)mvTrue / (float)mvPin;
                CMD_Printf(comX, "实测 %u mV，引脚 %u mV\r\n",
                           (unsigned)mvTrue, (unsigned)mvPin);
                CMD_Printf(comX, "  实际分压比 %.3f : 1，代码里写的是 %.3f : 1\r\n",
                           (double)ratio, (double)BATTERY_VOLTAGE_RATIO);
                if (ratio > 0.001f)
                {
                    CMD_Printf(comX, "  按现有系数换算会偏 %d%%\r\n",
                               (int)(((double)BATTERY_VOLTAGE_RATIO / (double)ratio - 1.0) * 100.0));
                }
                CMD_Printf(comX, "  改 bsp_battery.h 的 BATTERY_VOLTAGE_RATIO 是正路；\r\n");
                CMD_Printf(comX, "  只是想就地纠偏就发 bat cal %u\r\n", (unsigned)mvTrue);
                return CMD_NO_ERROR;
            }

            CMD_PrintErr(comX, "未知子命令，只有 scan / ratio <实测mV>\r\n");
            return CMD_ERROR_PARAMENER_FORMAT;
        }

        if (packet->varList[0].type == CMD_STR_VAR_NUMBER)
        {
            ch = (uint32_t)packet->varList[0].floatNumber;
            if (ch > 18U)
            {
                CMD_PrintErr(comX, "通道号 0~18（ADC1 只有 0~18，内部通道 16=温度 17=VREFINT 18=VBAT）\r\n");
                return CMD_ERROR_PARAMENER_FORMAT;
            }
            vddaMv = Battery_GetVddaMv();
            CMD_AdcStat(ch, &vMin, &vMax, &vAvg);
            mvPin = (uint32_t)vAvg * vddaMv / BATTERY_ADC_FULL_SCALE;
            CMD_Printf(comX, "IN%u  raw %u~%u avg %u -> %u mV\r\n",
                       (unsigned)ch, (unsigned)vMin, (unsigned)vMax,
                       (unsigned)vAvg, (unsigned)mvPin);
            return CMD_NO_ERROR;
        }
    }

    /* ---------------- 不带参数：完整体检 ---------------- */
    /* 先采电池通道，让 SMPR/SQR 处于"刚配好 IN8"的状态，再看寄存器 */
    CMD_AdcStat(BATTERY_ADC_VOLTAGE_CH, &vMin, &vMax, &vAvg);

    ccr   = ADC->CCR;
    cr1   = ADC1->CR1;
    cr2   = ADC1->CR2;
    smpr1 = ADC1->SMPR1;
    smpr2 = ADC1->SMPR2;
    sqr1  = ADC1->SQR1;
    sqr3  = ADC1->SQR3;

    sq1 = sqr3 & 0x1FU;

    /* F4 的两个采样时间寄存器是反的：SMPR2 管 IN0~IN9，SMPR1 管 IN10~IN18
       （和 F1 相反，很容易记错。现场 SMPR2=0x07000000 即 bit27:29=7 就是
       IN8 的 480 周期） */
    if (sq1 < 10U)
    {
        smp = (smpr2 >> (3U * sq1)) & 0x7U;
    }
    else
    {
        smp = (smpr1 >> (3U * (sq1 - 10U))) & 0x7U;
    }
    adcpre = (ccr & ADC_CCR_ADCPRE) >> 16U;
    divClk = 2U * (adcpre + 1U);
    hundredths = (s_AdcSmpCycles[smp] + 12U) * 100U / (84U / divClk);

    CMD_Printf(comX, "ADC1 寄存器体检\r\n");
    CMD_Printf(comX, "  CCR   0x%08X  ADCPRE=div%u(%uMHz) TSVREFE=%u\r\n",
               (unsigned)ccr, (unsigned)divClk, (unsigned)(84U / divClk),
               (unsigned)((ccr & ADC_CCR_TSVREFE) != 0UL ? 1U : 0U));
    CMD_Printf(comX, "  CR1   0x%08X  SCAN=%u RES=%s\r\n",
               (unsigned)cr1, (unsigned)((cr1 & ADC_CR1_SCAN) != 0UL ? 1U : 0U),
               s_AdcResText[(cr1 & ADC_CR1_RES) >> 24U]);
    CMD_Printf(comX, "  CR2   0x%08X  ADON=%u CONT=%u ALIGN=%s EOCS=%u EXTEN=%u\r\n",
               (unsigned)cr2, (unsigned)((cr2 & ADC_CR2_ADON) != 0UL ? 1U : 0U),
               (unsigned)((cr2 & ADC_CR2_CONT) != 0UL ? 1U : 0U),
               ((cr2 & ADC_CR2_ALIGN) != 0UL ? "左" : "右"),
               (unsigned)((cr2 & ADC_CR2_EOCS) != 0UL ? 1U : 0U),
               (unsigned)((cr2 & ADC_CR2_EXTEN) >> 28U));
    CMD_Printf(comX, "  SMPR1 0x%08X  SMPR2 0x%08X  -> IN%u 采样 %u 周期\r\n",
               (unsigned)smpr1, (unsigned)smpr2,
               (unsigned)sq1, (unsigned)s_AdcSmpCycles[smp]);
    CMD_Printf(comX, "  SQR1  0x%08X  L=%u  SQR3 0x%08X  SQ1=IN%u\r\n",
               (unsigned)sqr1, (unsigned)(((sqr1 & ADC_SQR1_L) >> 20U) + 1U),
               (unsigned)sqr3, (unsigned)sq1);
    CMD_Printf(comX, "  转换时间 %u.%02u us（%u+12 周期 @%uMHz）\r\n",
               (unsigned)(hundredths / 100U), (unsigned)(hundredths % 100U),
               (unsigned)s_AdcSmpCycles[smp], (unsigned)(84U / divClk));

    CMD_Printf(comX, "内部基准 VREFINT（IN17）\r\n");
    vddaMv = Battery_UpdateVdda();
    CMD_AdcStat(BATTERY_VREFINT_CH, &rMin, &rMax, &rAvg);
    cal = (uint32_t)(*BATTERY_VREFINT_CAL_ADDR) & 0x0FFFU;
    CMD_Printf(comX, "  raw %u~%u avg %u，出厂校准 %u @3300mV\r\n",
               (unsigned)rMin, (unsigned)rMax, (unsigned)rAvg, (unsigned)cal);
    CMD_Printf(comX, "  反算 VDDA = %u mV（电压换算用它，不再写死 3300）\r\n",
               (unsigned)vddaMv);

    mvPin = (uint32_t)vAvg * vddaMv / BATTERY_ADC_FULL_SCALE;
    mvBat = (uint32_t)(Battery_GetVoltage() * 1000.0f);
    CMD_Printf(comX, "电池通道 IN8（PB0，%.1f:1 分压）\r\n", (double)BATTERY_VOLTAGE_RATIO);
    CMD_Printf(comX, "  raw %u~%u avg %u -> 引脚 %u mV\r\n",
               (unsigned)vMin, (unsigned)vMax, (unsigned)vAvg, (unsigned)mvPin);
    CMD_Printf(comX, "  按系数 %.4f -> 电池 %u mV（%u%% 3S）\r\n",
               (double)Battery_GetRevise(), (unsigned)mvBat,
               (unsigned)((mvBat > 9900U) ? ((mvBat - 9900U) * 100U / 2700U) : 0U));
    CMD_Printf(comX, "  和万用表对照：偏差大就 bat cal <实测mV>；怀疑分压比不对发 adc ratio <实测mV>\r\n");

    return CMD_NO_ERROR;
}

/**
 * @brief 读取系统运行状态
 * @param comX 串口号
 * @param packet 变量数据包（未使用）
 * @retval CMD_NO_ERROR
 * @note   统计值取自 bsp_uart 的双中断控制块，便于观察 FIFO 是否丢数据
 */
static uint16_t CMD_StrStatus(uint8_t comX, CmdStringDataPacket_T *packet)
{
    UartBlock_T *block;

    (void)packet;

    CMD_Printf(comX, "tick: %lu ms\r\n", (unsigned long)HAL_GetTick());

    block = UART_FindBlockByPort((UartPort_T)comX);
    if (block != NULL)
    {
        CMD_Printf(comX, "rx: %lu B, drop: %lu B, err: %lu\r\n",
                   (unsigned long)block->RxBytes,
                   (unsigned long)block->RxDroppedBytes,
                   (unsigned long)block->RxErrors);
        CMD_Printf(comX, "tx: %lu B, drop: %lu B, err: %lu\r\n",
                   (unsigned long)block->TxBytes,
                   (unsigned long)block->TxDroppedBytes,
                   (unsigned long)block->TxErrors);
    }

    return CMD_NO_ERROR;
}

/**
 * @brief HEX 严格校验模式开关命令
 * @param comX 串口号
 * @param packet 变量数据包，参数 0=宽松（CRC 错也执行）1=严格（CRC 错回错误帧）
 * @retval CMD_NO_ERROR 或错误码
 * @note   宽松模式是移植自 H743 的默认行为（仅 0x12 文件传输命令强制校验），
 *         上位机联调时可以用 strict 1 打开严格校验来验证 CRC 链路
 */
static uint16_t CMD_StrStrict(uint8_t comX, CmdStringDataPacket_T *packet)
{
    if (packet->count < 1U)
    {
        CMD_PrintErr(comX, "用法: strict <0|1>\r\n");
        return CMD_ERROR_PARAMENER_COUNT;
    }

    if (packet->varList[0].unsignedNumber == 0U)
    {
        g_CMD.hexStrictMode &= (uint8_t)~(0x01U << comX);
        CMD_Printf(comX, "COM%d HEX 校验: 宽松（CRC 错仍执行）\r\n", (int)comX + 1);
    }
    else
    {
        g_CMD.hexStrictMode |= (uint8_t)(0x01U << comX);
        CMD_Printf(comX, "COM%d HEX 校验: 严格（CRC 错回错误帧）\r\n", (int)comX + 1);
    }

    return CMD_NO_ERROR;
}

/**
 * @brief 0x04 状态帧周期广播开关命令
 * @param comX 串口号
 * @param packet 变量数据包，参数为广播间隔（ms），0 表示关闭
 * @retval CMD_NO_ERROR 或错误码
 * @note   开启后 CMD_Task() 会按间隔主动推送 12 字节状态帧（HEX 命令 0x04），
 *         上位机/ROS 桥接因此不必轮询；间隔按 uint16 存储，0 视为关闭
 */
static uint16_t CMD_StrBroadcast(uint8_t comX, CmdStringDataPacket_T *packet)
{
    uint32_t interval;

    if (packet->count < 1U)
    {
        CMD_PrintErr(comX, "用法: bcast <间隔ms|0>\r\n");
        return CMD_ERROR_PARAMENER_COUNT;
    }

    interval = packet->varList[0].unsignedNumber;

    if (interval == 0U)
    {
        g_CMD.comBoardCast &= (uint8_t)~(0x01U << comX);
        CMD_Printf(comX, "COM%d 状态帧广播已关闭\r\n", (int)comX + 1);
    }
    else
    {
        g_CMD.comBoardCastDeltaTime[comX] = (uint16_t)interval;
        g_CMD.comBoardCast |= (uint8_t)(0x01U << comX);
        CMD_Printf(comX, "COM%d 状态帧广播已开启，间隔 %d ms\r\n",
                   (int)comX + 1, (int)(uint16_t)interval);
    }

    return CMD_NO_ERROR;
}

/**
 * @brief 前照灯亮度设置命令
 * @param comX 串口号
 * @param packet 变量数据包，参数为亮度百分比 0~100
 * @retval CMD_NO_ERROR 或错误码
 * @note   PC8/PC9 已改为 TIM8_CH3/CH4 PWM 调光（1kHz），0=熄灭 100=全亮；
 *         与 light <0|1>（全关/全开，只改运行时）的区别是本命令会写进参数区 RAM，
 *         因此断电保持需要再 param save；等价于 light front <0~100>
 */
static uint16_t CMD_StrBright(uint8_t comX, CmdStringDataPacket_T *packet)
{
    uint32_t percent;

    if (packet->count < 1U)
    {
        CMD_PrintErr(comX, "用法: bright <0~100>\r\n");
        return CMD_ERROR_PARAMENER_COUNT;
    }

    percent = packet->varList[0].unsignedNumber;
    if (percent > 100U)
    {
        CMD_PrintErr(comX, "亮度只能是 0~100\r\n");
        return CMD_ERROR_PARAMENER_FORMAT;
    }

    /* 与 light front 等价：写进参数区 RAM 再统一下发，保证读回来的值就是亮着的值 */
    Param_Working()->headlightDefault = (uint8_t)percent;
    Param_Apply();
    CMD_Printf(comX, "前照灯亮度: %d%%（已下发，param save 后断电保持）\r\n", (int)percent);

    return CMD_NO_ERROR;
}

/**
 * @brief 机械臂坐标命令
 * @param comX 串口号
 * @param packet 变量数据包
 *        0 个参数：打印当前 x/z、夹爪姿态与三个关节角
 *        2 个参数：arm <x> <z>，末端移动到该坐标，单位 mm
 * @retval CMD_NO_ERROR 或错误码
 * @note   模型是竖直平面两连杆（无偏航自由度），x 为底座轴线正前方的水平距离、
 *         z 为离地高度，原点在底座舵机轴线与地面的交点。夹爪朝向不开放，
 *         由 bsp_arm.c 按"优先朝下 45 度、够不到再逐级换姿态"自动挑选。
 *         逆解失败时不动舵机，只回报原因。
 */
static uint16_t CMD_StrArm(uint8_t comX, CmdStringDataPacket_T *packet)
{
    float xMm;
    float zMm;
    float alpha;
    float s2;
    float s3;
    float s4;
    float value;
    const char *sub;
    ArmStatus_T status;

    if (packet->count < 1U)
    {
        Arm_GetPose(&xMm, &zMm, &alpha);
        Arm_GetAngles(&s2, &s3, &s4);

        CMD_Printf(comX, "机械臂 X=%.0f mm  Z=%.0f mm  夹爪姿态 %.0f 度\r\n",
                   xMm, zMm, alpha);
        CMD_Printf(comX, "  关节 肩=%.1f 肘=%.1f 腕=%.1f 度\r\n", s2, s3, s4);
        CMD_Printf(comX, "  可编辑范围 X %.0f~%.0f  Z %.0f~%.0f mm\r\n",
                   ARM_X_MIN_MM, ARM_X_MAX_MM, ARM_Z_MIN_MM, ARM_Z_MAX_MM);
        CMD_Printf(comX, "  爪子 开合 %u%%（0~%u）  旋转 %.0f 度（-90~90）\r\n",
                   (unsigned)Arm_GetGripper(), (unsigned)ARM_GRIPPER_MAX, s4);
        return CMD_NO_ERROR;
    }

    /* 第一个参数是文字 = 子命令。放在「缺参」判断之前，
       否则只发 `arm grip` 会被当成"参数数量不正确"。 */
    if (packet->varList[0].type == CMD_STR_VAR_STRING)
    {
        sub = packet->varList[0].string;

        if (strcmp(sub, "grip") == 0)
        {
            if (packet->count < 2U)
            {
                CMD_Printf(comX, "用法: arm grip <0~%u>   例: arm grip 60\r\n",
                           (unsigned)ARM_GRIPPER_MAX);
                return CMD_NO_ERROR;
            }
            if (packet->varList[1].type != CMD_STR_VAR_NUMBER)
            {
                CMD_PrintErr(comX, "开合百分比必须是数字，例如 arm grip 60\r\n");
                return CMD_ERROR_PARAMENER_FORMAT;
            }

            value = packet->varList[1].floatNumber;
            if ((value < (float)ARM_GRIPPER_MIN) || (value > (float)ARM_GRIPPER_MAX))
            {
                CMD_Printf(comX, "开合范围 0~%u%%，超过就顶到机械限位了\r\n",
                           (unsigned)ARM_GRIPPER_MAX);
                return CMD_NO_ERROR;
            }

            Arm_SetGripper((uint8_t)value);
            CMD_Printf(comX, "爪子开合 %u%%\r\n", (unsigned)Arm_GetGripper());
            return CMD_NO_ERROR;
        }

        if (strcmp(sub, "spin") == 0)
        {
            if (packet->count < 2U)
            {
                CMD_Printf(comX, "用法: arm spin <-90~90>   例: arm spin 30\r\n");
                return CMD_NO_ERROR;
            }
            if (packet->varList[1].type != CMD_STR_VAR_NUMBER)
            {
                CMD_PrintErr(comX, "旋转角度必须是数字，例如 arm spin 30\r\n");
                return CMD_ERROR_PARAMENER_FORMAT;
            }

            value  = packet->varList[1].floatNumber;
            status = Arm_SetWrist(value);
            if (status != ARM_OK)
            {
                CMD_PrintErr(comX, "夹爪旋转超出 -90~90 度（与逆解的腕限位一致）\r\n");
                return CMD_NO_ERROR;
            }

            Arm_GetPose(&xMm, &zMm, &alpha);
            Arm_GetAngles(&s2, &s3, &s4);
            CMD_Printf(comX, "夹爪旋转 %.0f 度，姿态 %.0f 度\r\n", s4, alpha);
            CMD_Printf(comX, "  爪尖随之移到 X=%.0f Z=%.0f mm（肩肘没动，是爪尖在画弧）\r\n",
                       xMm, zMm);
            return CMD_NO_ERROR;
        }

        CMD_PrintErr(comX, "不认识子命令 '%s'\r\n", sub);
        CMD_PrintErr(comX, "用法: arm <x> <z> | arm grip <0~%u> | arm spin <-90~90>\r\n",
                   (unsigned)ARM_GRIPPER_MAX);
        return CMD_ERROR_PARAMENER_FORMAT;
    }

    if (packet->count < 2U)
    {
        CMD_PrintErr(comX, "用法: arm <x> <z>   单位 mm，例如 arm 200 0\r\n");
        CMD_PrintErr(comX, "      x 底座正前方水平距离；z 以肩上舵机轴为 0，地面 z=-220\r\n");
        CMD_PrintErr(comX, "      arm grip <0~%u> 爪子开合；arm spin <-90~90> 爪子旋转\r\n",
                   (unsigned)ARM_GRIPPER_MAX);
        return CMD_ERROR_PARAMENER_COUNT;
    }

    /* 参数解析器对认不出的词会退回字符串类型、把 floatNumber 留成 0。
       不在这里挡一下的话，`arm abc 1` 会被当成 `arm 0 1` 真去求解，
       回一句「够不到」，用户只会以为自己那两个数有问题。 */
    if ((packet->varList[0].type != CMD_STR_VAR_NUMBER) ||
        (packet->varList[1].type != CMD_STR_VAR_NUMBER))
    {
        CMD_PrintErr(comX, "x 和 z 必须是数字，例如 arm 200 0\r\n");
        return CMD_ERROR_PARAMENER_FORMAT;
    }

    xMm = packet->varList[0].floatNumber;
    zMm = packet->varList[1].floatNumber;

    status = Arm_MoveTo(xMm, zMm);
    if (status != ARM_OK)
    {
        CMD_PrintErr(comX, "移动失败: %s（x=%.0f z=%.0f）\r\n",
                   Arm_StatusText(status), xMm, zMm);
        CMD_Printf(comX, "  单轴范围 X %.0f~%.0f  Z %.0f~%.0f mm，但两眼"
                         "都合规也可能伸不到，换个靠近底座的坐标\r\n",
                   ARM_X_MIN_MM, ARM_X_MAX_MM, ARM_Z_MIN_MM, ARM_Z_MAX_MM);
        /* 语法本身没错，只是目标点超出工作空间：不能返回 PARAMENER_FORMAT，
           否则 CMD_StrProcess() 会再补一行『错误: 参数格式错误』，误导用户。 */
        return CMD_NO_ERROR;
    }

    Arm_GetPose(&xMm, &zMm, &alpha);
    Arm_GetAngles(&s2, &s3, &s4);
    CMD_Printf(comX, "已移动 X=%.0f Z=%.0f mm，夹爪 %.0f 度\r\n", xMm, zMm, alpha);
    CMD_Printf(comX, "  关节 肩=%.1f 肘=%.1f 腕=%.1f 度\r\n", s2, s3, s4);

    return CMD_NO_ERROR;
}

/**
 * @brief 机械臂回中命令
 * @param comX 串口号
 * @param packet 变量数据包（未使用）
 * @retval CMD_NO_ERROR
 * @note   广播 ID 255 一帧下发 1500us 中位：4 关节回 0 度、爪子回 50% 半开
 */
static uint16_t CMD_StrHome(uint8_t comX, CmdStringDataPacket_T *packet)
{
    float xMm;
    float zMm;

    (void)packet;
    /* 走 Arm_Home() 而不是直接发广播：它顺带把 x/z 记录复位到竖直位，
       否则 arm 查询会报一个和实际姿态对不上的旧坐标。
       坐标读回来打印，不要写死数字 —— z 的原点改过一次，写死的
       "Z=580" 就是那时候漏改的。 */
    Servo_SendCommand(SERVO_BROADCAST_ID, SERVO_INIT, 1000U);
    Arm_Init();
    Arm_GetPose(&xMm, &zMm, NULL);
    CMD_Printf(comX, "机械臂回中: 4 关节 0 度, 爪子 50%%, 坐标复位为 X=%.0f Z=%.0f\r\n",
               xMm, zMm);
    return CMD_NO_ERROR;
}

/**
 * @brief 按总线 ID 直接下发脉宽命令
 * @param comX 串口号
 * @param packet 变量数据包（2 个参数：ID、脉宽 us）
 * @retval CMD_NO_ERROR 或错误码
 * @note   绕开"关节 -> ID"映射表和角度换算，直接发 #<ID>P<us>T0800!，
 *         用来反查物理 ID：不确定哪个 ID 是哪个关节时，逐个 pulse 试即可。
 *         也支持 255 广播（所有舵机同时走到同一脉宽）。
 */
static uint16_t CMD_StrPulse(uint8_t comX, CmdStringDataPacket_T *packet)
{
    uint32_t servoId;
    float pulseUs;

    if (packet->count != 2U)
    {
        CMD_PrintErr(comX, "用法: pulse <ID> <脉宽us>   例: pulse 1 1500\r\n");
        return CMD_ERROR_PARAMENER_COUNT;
    }
    if ((packet->varList[0].type != CMD_STR_VAR_NUMBER) ||
        (packet->varList[1].type != CMD_STR_VAR_NUMBER))
    {
        CMD_PrintErr(comX, "ID 与脉宽都必须是数字\r\n");
        return CMD_ERROR_PARAMENER_FORMAT;
    }

    servoId = (uint32_t)packet->varList[0].intNumber;
    if ((servoId > 253U) && (servoId != 255U))
    {
        CMD_PrintErr(comX, "ID 只能是 0~253，或 255 广播\r\n");
        return CMD_ERROR_PARAMENER_FORMAT;
    }

    pulseUs = packet->varList[1].floatNumber;
    if (pulseUs < 0.0f)
    {
        pulseUs = 0.0f;
    }
    if (pulseUs > 9999.0f)
    {
        pulseUs = 9999.0f;
    }

    Servo_SetPulse((uint8_t)servoId, (uint16_t)pulseUs, 800U);
    CMD_Printf(comX, "ID%lu <- 脉宽 %d us (帧: #%03dP%04dT0800!)\r\n",
               (unsigned long)servoId, (int)pulseUs,
               (int)servoId, (int)pulseUs);
    return CMD_NO_ERROR;
}

/**
 * @brief 机械臂停止 / 解除过载保护命令
 * @param comX 串口号
 * @param packet 变量数据包（未使用）
 * @retval CMD_NO_ERROR
 * @note   下发广播停止帧 #255PDST!。总线舵机一旦因为顶限位堵转而触发过载保护，
 *         该舵机会关闭输出，之后所有位置命令都不再响应（表现为「没有反应」），
 *         直到掉电重上电、或收到 PDST 停止帧才会解除。调试时先发一次 stop 再动。
 */
static uint16_t CMD_StrStop(uint8_t comX, CmdStringDataPacket_T *packet)
{
    (void)packet;
    Servo_StopAll();
    CMD_Printf(comX, "已下发停止帧 #255PDST! （若舵机处于过载保护，发完可恢复响应）\r\n");
    return CMD_NO_ERROR;
}

/* ==================== 电机 / 编码器联调命令 ==================== */

/**
 * @brief 把浮点格式化为带三位小数的字符串
 * @param buf 输出缓冲
 * @param size 缓冲长度
 * @param value 数值
 * @retval 传入的 buf
 * @note  命令层的 printf 走 vsnprintf，浮点支持不确定，统一按整数拆分，
 *        避免依赖 %f。负数单独处理整数部分，否则会出现 "0.-100" 这种输出。
 */
static const char *CMD_Fmt3(char *buf, uint32_t size, float value)
{
    int32_t milli = (int32_t)(value * 1000.0f);
    int32_t absMilli = (milli < 0) ? -milli : milli;

    (void)snprintf(buf, (size_t)size, "%s%ld.%03ld",
                   (milli < 0) ? "-" : "",
                   (long)(absMilli / 1000), (long)(absMilli % 1000));
    return buf;
}

/**
 * @brief 差速底盘速度指令
 * @param comX 串口号
 * @param packet 变量数据包：<线速度 m/s> <角速度 rad/s>
 * @retval CMD_NO_ERROR 或错误码
 * @note   motor 0.1 0.2   前进 0.1 m/s，同时自转 0.2 rad/s
 *         motor 0.1 0     直行
 *         motor 0 0.5     原地自转
 *         motor 0 0       停车
 *         motor           查看目标值与编码器实测值
 *         速度由编码器闭环，正逆解与换算依据见 bsp_chassis.h。
 */
static uint16_t CMD_StrMotor(uint8_t comX, CmdStringDataPacket_T *packet)
{
    char bufV[12];
    char bufW[12];
    char bufL[12];
    char bufR[12];
    char bufD[14];
    const ChassisState_T *st;
    float lineMps;
    float angularRps;
    float halfBase = CHASSIS_WHEEL_BASE_M * 0.5f;

    if (packet->count == 0U)
    {
        st = Chassis_GetState();
        CMD_Printf(comX, "目标  v=%s m/s  w=%s rad/s  %s\r\n",
                   CMD_Fmt3(bufV, sizeof(bufV), Chassis_GetTargetLinear()),
                   CMD_Fmt3(bufW, sizeof(bufW), Chassis_GetTargetAngular()),
                   (Chassis_IsActive() != 0U) ? "运行" : "停止");
        CMD_Printf(comX, "实测  v=%s m/s  w=%s rad/s\r\n",
                   CMD_Fmt3(bufV, sizeof(bufV), st->linearMps),
                   CMD_Fmt3(bufW, sizeof(bufW), st->angularRps));
        CMD_Printf(comX, "轮速  左=%s  右=%s m/s\r\n",
                   CMD_Fmt3(bufL, sizeof(bufL), st->wheelMps[CHASSIS_LEFT]),
                   CMD_Fmt3(bufR, sizeof(bufR), st->wheelMps[CHASSIS_RIGHT]));
        CMD_Printf(comX, "计数  A=%d  B=%d  每米=%ld\r\n",
                   (int)st->lastCounts[CHASSIS_LEFT],
                   (int)st->lastCounts[CHASSIS_RIGHT],
                   (long)(st->countsPerMeter + 0.5f));
        CMD_Printf(comX, "里程  %s m  航向 %s rad  周期 %lu us\r\n",
                   CMD_Fmt3(bufD, sizeof(bufD), st->distanceM),
                   CMD_Fmt3(bufW, sizeof(bufW), st->odomYaw),
                   (unsigned long)st->dtUs);
        CMD_Printf(comX, "安全  使能=%s  急停=%s  触发 %lu 次  软件=%s\r\n",
                   (Safety_IsMotorEnabled() != 0U) ? "ON" : "OFF",
                   (Safety_IsEstopped() != 0U) ? "已锁定" : "正常",
                   (unsigned long)Safety_GetEstopTripCount(),
                   (g_MotorEnableFlag != 0U) ? "ON" : "OFF(motor enable)");
        /* 使能开关的采样与切换次数：现场判断"开关是不是接触不良在抖"、
           以及确认 100ms 检测确实在跑，全靠这一行。 */
        CMD_Printf(comX, "使能开关 切换 %lu 次  采样周期 %u ms  当前电平 %s\r\n",
                   (unsigned long)Safety_GetEnableSwitchCount(),
                   (unsigned)SAFETY_EN_PERIOD_MS,
                   (Safety_GetEnableLevel() != 0U) ? "使能" : "失能");
        /* 控制源与看门狗：接 ROS 之后现场排"车不走 / 自己停"的第一个地方 ——
           到底是本地还占着控制权，还是上位机断线被看门狗切回去了。 */
        CMD_Printf(comX, "控制源 %s  看门狗 %lu 次  阈值 %lu ms  静默 %lu ms\r\n",
                   (Chassis_GetSource() == CHASSIS_SRC_HOST) ? "HOST(上位机)" : "LOCAL(本地)",
                   (unsigned long)Chassis_GetHostTimeoutCount(),
                   (unsigned long)Chassis_GetHostGuardMs(),
                   (unsigned long)Chassis_GetHostSilenceMs());
        return CMD_NO_ERROR;
    }

    /* 字符串子命令：软件使能开关与里程清零。
       放在数值参数判断之前，否则 "motor enable" 会被当成"参数个数错"，
       现场看到的是干巴巴的用法提示，不知道有这条命令。 */
    if ((packet->count == 1U) && (packet->varList[0].type == CMD_STR_VAR_STRING))
    {
        if (strcmp(packet->varList[0].string, "enable") == 0)
        {
            Motor_Enable(MOTOR_A);
            CMD_Printf(comX, "软件使能已打开（硬件仍取决于 PD3 开关与急停）\r\n");
            CMD_Printf(comX, "  安全闸=%s\r\n",
                       (Safety_IsMotorEnabled() != 0U) ? "开放" : "关闭，检查 PD3 开关或解除急停");
            return CMD_NO_ERROR;
        }
        if (strcmp(packet->varList[0].string, "disable") == 0)
        {
            Chassis_Stop();
            Motor_Disable(MOTOR_A);
            CMD_Printf(comX, "软件使能已关闭，输出恒为 0（用 motor enable 恢复）\r\n");
            return CMD_NO_ERROR;
        }
        if (strcmp(packet->varList[0].string, "clear") == 0)
        {
            Chassis_ResetOdometry();
            CMD_Printf(comX, "里程与航向已清零（odomX/odomY/odomYaw/distance）\r\n");
            return CMD_NO_ERROR;
        }

        CMD_PrintErr(comX, "未知子命令，目前有 enable / disable / clear\r\n");
        return CMD_ERROR_PARAMENER_FORMAT;
    }

    if (packet->count != 2U)
    {
        CMD_Printf(comX, "用法: motor <线速度 m/s> <角速度 rad/s>\r\n");
        CMD_Printf(comX, "      motor 0.1 0.2   前进 0.1 m/s，自转 0.2 rad/s\r\n");
        CMD_Printf(comX, "      motor 0.1 0     直行\r\n");
        CMD_Printf(comX, "      motor 0 0.5     原地自转\r\n");
        CMD_PrintErr(comX, "      motor 0 0       停车\r\n");
        CMD_PrintErr(comX, "      motor           查看实测速度\r\n");
        CMD_PrintErr(comX, "      motor enable|disable   软件输出使能（enable 恢复, disable 锁死）\r\n");
        CMD_PrintErr(comX, "      motor clear     里程与航向清零\r\n");
        return CMD_ERROR_PARAMENER_COUNT;
    }

    if ((packet->varList[0].type != CMD_STR_VAR_NUMBER) ||
        (packet->varList[1].type != CMD_STR_VAR_NUMBER))
    {
        CMD_PrintErr(comX, "线速度与角速度都必须是数字\r\n");
        return CMD_ERROR_PARAMENER_FORMAT;
    }

    lineMps    = packet->varList[0].floatNumber;
    angularRps = packet->varList[1].floatNumber;

    Chassis_SetVelocity(lineMps, angularRps);

    CMD_Printf(comX, "指令 v=%s m/s  w=%s rad/s  -> 左轮 %s  右轮 %s m/s\r\n",
               CMD_Fmt3(bufV, sizeof(bufV), Chassis_GetTargetLinear()),
               CMD_Fmt3(bufW, sizeof(bufW), Chassis_GetTargetAngular()),
               CMD_Fmt3(bufL, sizeof(bufL),
                        Chassis_GetTargetLinear() - Chassis_GetTargetAngular() * halfBase),
               CMD_Fmt3(bufR, sizeof(bufR),
                        Chassis_GetTargetLinear() + Chassis_GetTargetAngular() * halfBase));

    if (Chassis_IsCalibrated() == 0U)
    {
        CMD_Printf(comX, "提示: 每米计数用理论值 %ld，实测标定后可写入参数区\r\n",
                   (long)(Chassis_GetCountsPerMeter() + 0.5f));
    }

    return CMD_NO_ERROR;
}

/**
 * @brief 手柄状态查询与设置命令
 * @param comX 串口号
 * @param packet 变量数据包
 * @retval CMD_NO_ERROR 或参数错误码
 * @note   pad               查看链路、摇杆、扳机、按键与当前目标速度
 *         pad speed <v> <w> 设置遥控速度上限（受底盘限幅约束）
 *         pad off           退出手柄遥控并停车
 *         手柄走 COM2（板载 4P 蓝牙座，9600 8N1），需要 BT10 处于手柄连接模式。
 */
static uint16_t CMD_StrPad(uint8_t comX, CmdStringDataPacket_T *packet)
{
    static const char *const modeName[4] = { "无数据", "待解锁", "已预备", "遥控中" };
    static const struct
    {
        uint16_t    mask;
        const char *name;
    } keyMap[16] = {
        { GAMEPAD_KEY_UP,     "UP"     },
        { GAMEPAD_KEY_DOWN,   "DOWN"   },
        { GAMEPAD_KEY_LEFT,   "LEFT"   },
        { GAMEPAD_KEY_RIGHT,  "RIGHT"  },
        { GAMEPAD_KEY_START,  "START"  },
        { GAMEPAD_KEY_SELECT, "SELECT" },
        { GAMEPAD_KEY_L3,     "L3"     },
        { GAMEPAD_KEY_R3,     "R3"     },
        { GAMEPAD_KEY_LB,     "LB"     },
        { GAMEPAD_KEY_RB,     "RB"     },
        { GAMEPAD_KEY_HOME,   "HOME"   },
        { GAMEPAD_KEY_FN,     "FN"     },
        { GAMEPAD_KEY_A,      "A"      },
        { GAMEPAD_KEY_B,      "B"      },
        { GAMEPAD_KEY_X,      "X"      },
        { GAMEPAD_KEY_Y,      "Y"      }
    };
    GamepadState_T st;
    GamepadStats_T stats;
    char    bufV[12];
    char    bufW[12];
    float   armX;
    float   armZ;
    float   armWrist;
    uint8_t alive;
    uint8_t i;
    uint8_t printed;

    if (packet->count == 0U)
    {
        alive = Gamepad_GetState(&st);
        Gamepad_GetStats(&stats);

        CMD_Printf(comX, "手柄  链路=%s  状态=%s\r\n",
                   (alive != 0U) ? "已连接" : "无数据",
                   modeName[(uint8_t)AppPad_GetMode()]);
        CMD_Printf(comX, "摇杆  LX=%3u LY=%3u RX=%3u RY=%3u\r\n",
                   (unsigned)st.lx, (unsigned)st.ly,
                   (unsigned)st.rx, (unsigned)st.ry);
        CMD_Printf(comX, "扳机  LT=%3u RT=%3u\r\n",
                   (unsigned)st.lt, (unsigned)st.rt);

        CMD_Printf(comX, "按键  0x%04X", (unsigned)st.keys);
        printed = 0U;
        for (i = 0U; i < 16U; i++)
        {
            if ((st.keys & keyMap[i].mask) != 0U)
            {
                CMD_Printf(comX, " %s", keyMap[i].name);
                printed = 1U;
            }
        }
        if (printed == 0U)
        {
            CMD_Printf(comX, " 无");
        }
        CMD_Printf(comX, "\r\n");

        CMD_Printf(comX, "目标  v=%s m/s  w=%s rad/s\r\n",
                   CMD_Fmt3(bufV, sizeof(bufV), AppPad_GetTargetLinear()),
                   CMD_Fmt3(bufW, sizeof(bufW), AppPad_GetTargetAngular()));

        /* 遥控可动的另外三样：机械臂末端、爪旋转、夹爪；后照灯只读不控 */
        Arm_GetPose(&armX, &armZ, NULL);
        Arm_GetAngles(NULL, NULL, &armWrist);
        CMD_Printf(comX, "机械臂 x=%ld z=%ld mm  腕=%ld 度  夹爪=%u%%\r\n",
                   (long)(armX + ((armX >= 0.0f) ? 0.5f : -0.5f)),
                   (long)(armZ + ((armZ >= 0.0f) ? 0.5f : -0.5f)),
                   (long)(armWrist + ((armWrist >= 0.0f) ? 0.5f : -0.5f)),
                   (unsigned)Arm_GetGripper());
        CMD_Printf(comX, "前照灯 %u%%   尾灯 不接入手柄，随参数区 off/auto/custom\r\n",
                   (unsigned)Headlight_GetBrightness(0U));
        CMD_Printf(comX, "上限  v=%s m/s  w=%s rad/s\r\n",
                   CMD_Fmt3(bufV, sizeof(bufV), AppPad_GetMaxLinear()),
                   CMD_Fmt3(bufW, sizeof(bufW), AppPad_GetMaxAngular()));
        CMD_Printf(comX, "统计  有效帧 %lu  校验错 %lu  掉线 %lu\r\n",
                   (unsigned long)stats.validFrames,
                   (unsigned long)stats.bccErrors,
                   (unsigned long)stats.timeouts);
        CMD_Printf(comX, "接收  COM2 原始字节 %lu\r\n", (unsigned long)stats.rawBytes);
        CMD_Printf(comX, "安全  使能=%s  急停=%s  软件=%s\r\n",
                   (Safety_IsMotorEnabled() != 0U) ? "ON" : "OFF",
                   (Safety_IsEstopped() != 0U) ? "已锁定" : "正常",
                   (g_MotorEnableFlag != 0U) ? "ON" : "OFF");
        if (Safety_IsMotorEnabled() == 0U)
        {
            CMD_Printf(comX, "      安全闸关闭时推摇杆不会动：把 PD3 拨到 ON 或长按解除急停\r\n");
        }
        if (AppPad_NeedCenter() != 0U)
        {
            CMD_Printf(comX, "      已解锁但要求摇杆回中：松开左右摇杆，再前推才接管\r\n");
        }
        CMD_Printf(comX, "解锁  单击 SELECT，3 秒内前推左摇杆；SELECT 或 START 退出\r\n");
        CMD_Printf(comX, "遥控  X 刹车 B 油门 | LT/LB=x-/x+ RT/RB=z-/z+ | <-/->爪旋转 | 上/下前照灯\r\n");
        return CMD_NO_ERROR;
    }

    if ((packet->count == 1U) && (packet->varList[0].type == CMD_STR_VAR_STRING))
    {
        if (String_CompareWithoutCase(packet->varList[0].string, "off", 3U) == 0)
        {
            AppPad_Disable();
            CMD_Printf(comX, "已退出手柄遥控，底盘停车\r\n");
            return CMD_NO_ERROR;
        }
    }

    if ((packet->count == 3U) &&
        (packet->varList[0].type == CMD_STR_VAR_STRING) &&
        (String_CompareWithoutCase(packet->varList[0].string, "speed", 5U) == 0) &&
        (packet->varList[1].type == CMD_STR_VAR_NUMBER) &&
        (packet->varList[2].type == CMD_STR_VAR_NUMBER))
    {
        AppPad_SetSpeedLimit(packet->varList[1].floatNumber, packet->varList[2].floatNumber);
        CMD_Printf(comX, "遥控上限 v=%s m/s  w=%s rad/s\r\n",
                   CMD_Fmt3(bufV, sizeof(bufV), AppPad_GetMaxLinear()),
                   CMD_Fmt3(bufW, sizeof(bufW), AppPad_GetMaxAngular()));
        return CMD_NO_ERROR;
    }

    CMD_PrintErr(comX, "用法: pad                    查看手柄状态\r\n");
    CMD_PrintErr(comX, "      pad speed <v> <w>       设置遥控速度上限\r\n");
    CMD_PrintErr(comX, "      pad off                 退出遥控并停车\r\n");
    return CMD_ERROR_PARAMENER_FORMAT;
}

/**
 * @brief 姿态解算查询与设置命令
 * @param comX 串口号
 * @param packet 变量数据包
 * @retval CMD_NO_ERROR 或参数错误码
 * @note   att          查看姿态角、解算模式、磁力计与陀螺零偏
 *         att 9        切到 9 轴（加速度+陀螺+磁力计），磁力计不可用会拒绝
 *         att 6        切回 6 轴（加速度+陀螺）
 *         att reset    姿态归零并重新校准陀螺零偏，执行时须保持静止
 */
static uint16_t CMD_StrAttitude(uint8_t comX, CmdStringDataPacket_T *packet)
{
    static const char *const statusName[3] = { "无 IMU", "校准中", "运行" };
    const AttitudeAngle_T *att;
    AttitudeStatus_T status;
    char bufR[12];
    char bufP[12];
    char bufY[12];
    char bufM[12];

    att    = Attitude_GetAngle();
    status = Attitude_GetStatus();

    /* ---- 磁力计标定：att magcal [stop|reset] ---- */
    if ((packet->count >= 1U) &&
        (packet->varList[0].type == CMD_STR_VAR_STRING) &&
        (String_CompareWithoutCase(packet->varList[0].string, "magcal", 6U) == 0))
    {
        const char *sub = NULL;

        if (packet->count > 2U)
        {
            CMD_PrintErr(comX, "用法: att magcal [stop|reset]\r\n");
            return CMD_ERROR_PARAMENER_COUNT;
        }

        if (packet->count == 2U)
        {
            if (packet->varList[1].type != CMD_STR_VAR_STRING)
            {
                CMD_PrintErr(comX, "子命令必须是字符串：stop / reset\r\n");
                return CMD_ERROR_PARAMENER_FORMAT;
            }
            sub = packet->varList[1].string;
        }

        /* 清除标定 */
        if ((sub != NULL) && (String_CompareWithoutCase(sub, "reset", 5U) == 0))
        {
            Param_T *p = Param_Working();
            uint8_t  i;

            Imu_ResetMagCal();

            /* 参数区里那份也一起清掉，否则 param load 会把旧值装回来 */
            for (i = 0U; i < 3U; i++)
            {
                p->magOffset[i] = 0.0f;
                p->magScale[i]  = 1.0f;
            }
            p->magCalValid = 0U;

            CMD_Printf(comX, "磁力计标定已清除，恢复原始读数\r\n");
            CMD_Printf(comX, "如需落盘执行 param save\r\n");
            return CMD_NO_ERROR;
        }

        /* 结算 */
        if ((sub != NULL) && (String_CompareWithoutCase(sub, "stop", 4U) == 0))
        {
            const ImuMagCalResult_T *res;
            uint8_t k;

            if (Imu_IsMagCalRunning() == 0U)
            {
                CMD_PrintErr(comX, "当前没有在采集，先发 att magcal\r\n");
                return CMD_ERROR_EXCUTE;
            }

            Imu_StopMagCal();
            res = Imu_GetMagCalResult();

            CMD_Printf(comX, "标定采集结束：%u 帧\r\n", (unsigned)res->samples);
            CMD_Printf(comX, "  轴   跨度uT    偏置uT   比例\r\n");

            for (k = 0U; k < 3U; k++)
            {
                char name = (char)('X' + k);

                if ((res->axisOk & (uint8_t)(1U << k)) == 0U)
                {
                    CMD_Printf(comX, "  %c  %8s   跳过（没转到）\r\n", name,
                               CMD_Fmt3(bufR, sizeof(bufR), res->span[k]));
                }
                else
                {
                    CMD_Printf(comX, "  %c  %8s %8s %8s\r\n", name,
                               CMD_Fmt3(bufR, sizeof(bufR), res->span[k]),
                               CMD_Fmt3(bufP, sizeof(bufP), res->offset[k]),
                               CMD_Fmt3(bufY, sizeof(bufY), res->scale[k]));
                }
            }

            if (res->valid == 0U)
            {
                CMD_PrintErr(comX, "水平两轴没转够（每轴跨度至少 %s uT），这次没有可用结果\r\n",
                           CMD_Fmt3(bufR, sizeof(bufR), IMU_MAGCAL_MIN_SPAN_UT));
                CMD_PrintErr(comX, "静止不动时跨度只有 5 uT 上下，必须真的把车水平转满两整圈\r\n");
                CMD_PrintErr(comX, "上一次的标定保持不变，可直接重试\r\n");
                return CMD_ERROR_EXCUTE;
            }

            /* 同步进参数区工作副本，param save 即掉电保留 */
            {
                Param_T *p = Param_Working();
                uint8_t  valid;

                valid = Imu_GetMagCal(p->magOffset, p->magScale);
                p->magCalValid = (valid != 0U) ? 1U : 0U;
            }

            CMD_Printf(comX, "已应用。发 param save 写入 Flash 才能掉电保留\r\n");
            return CMD_NO_ERROR;
        }

        if (sub != NULL)
        {
            CMD_PrintErr(comX, "用法: att magcal [stop|reset]\r\n");
            return CMD_ERROR_PARAMENER_FORMAT;
        }

        /* 启动采集 */
        if (Attitude_GetMode() != ATTITUDE_MODE_9AXIS)
        {
            CMD_PrintErr(comX, "先发 att 9 切到 9 轴模式，磁力计才会被读取\r\n");
            return CMD_ERROR_EXCUTE;
        }

        {
            int8_t rc = Imu_StartMagCal();

            if (rc == -1)
            {
                CMD_PrintErr(comX, "磁力计不可用，先排查 att 9 的探测返回码\r\n");
                return CMD_ERROR_EXCUTE;
            }
            if (rc == -2)
            {
                CMD_PrintErr(comX, "已经在采集中，发 att magcal stop 结算\r\n");
                return CMD_ERROR_EXCUTE;
            }
        }

        CMD_Printf(comX, "磁力计标定开始：把车原地水平转两整圈（每轴跨度要超过 %s uT）\r\n",
                   CMD_Fmt3(bufR, sizeof(bufR), IMU_MAGCAL_MIN_SPAN_UT));
        CMD_Printf(comX, "期间磁力计不参与姿态，yaw 靠陀螺保持\r\n");
        CMD_Printf(comX, "采满 %u 帧自动结算，也可发 att magcal stop 提前结束\r\n",
                   (unsigned)IMU_MAGCAL_MAX_SAMPLES);
        return CMD_NO_ERROR;
    }

    if (packet->count == 0U)
    {
        CMD_Printf(comX, "姿态  %s  模式 %d 轴  磁力计 %s\r\n",
                   statusName[(uint8_t)status],
                   (Attitude_GetMode() == ATTITUDE_MODE_9AXIS) ? 9 : 6,
                   (Attitude_IsMagUsable() != 0U) ? "可用" : "不可用");
        CMD_Printf(comX, "角度  Roll=%s  Pitch=%s  Yaw=%s 度\r\n",
                   CMD_Fmt3(bufR, sizeof(bufR), att->roll),
                   CMD_Fmt3(bufP, sizeof(bufP), att->pitch),
                   CMD_Fmt3(bufY, sizeof(bufY), att->yaw));
        CMD_Printf(comX, "零偏  X=%s  Y=%s  Z=%s 度/秒\r\n",
                   CMD_Fmt3(bufR, sizeof(bufR), Attitude_GetGyroBias(0U)),
                   CMD_Fmt3(bufP, sizeof(bufP), Attitude_GetGyroBias(1U)),
                   CMD_Fmt3(bufY, sizeof(bufY), Attitude_GetGyroBias(2U)));

        /* 磁力计原始三轴与模长。正常地磁总场 25~65 uT，
           水平分量随方位变化、垂直分量随倾角变化，两者一起看能发现轴序接反或硬磁偏置。 */
        if (Attitude_IsMagUsable() != 0U)
        {
            const ImuMagData_T *mag = Imu_GetMag();

            /* 6 轴模式下磁力计只是初始化过，从来没读过，缓冲区里全是 0，不打印 */
            if (mag->valid != 0U)
            {
                CMD_Printf(comX, "磁场  X=%s  Y=%s  Z=%s uT  模长=%s\r\n",
                           CMD_Fmt3(bufR, sizeof(bufR), mag->magX),
                           CMD_Fmt3(bufP, sizeof(bufP), mag->magY),
                           CMD_Fmt3(bufY, sizeof(bufY), mag->magZ),
                           CMD_Fmt3(bufM, sizeof(bufM),
                                    sqrtf((mag->magX * mag->magX) + (mag->magY * mag->magY) +
                                          (mag->magZ * mag->magZ))));
            }
        }

        if (Imu_IsMagCalRunning() != 0U)
        {
            CMD_Printf(comX, "标定  采集中 %u%%（转两圈后发 att magcal stop）\r\n",
                       (unsigned)Imu_GetMagCalProgress());
        }

        if (status == ATTITUDE_STATUS_CALIBRATING)
        {
            CMD_Printf(comX, "校准  进度 %d%%，请保持车体静止\r\n",
                       (int)(Attitude_GetCalibProgress() * 100.0f));
        }

        CMD_Printf(comX, "切换  att 6 | att 9      重置  att reset\r\n");
        return CMD_NO_ERROR;
    }

    if (packet->count == 1U)
    {
        uint8_t wantNine = 0U;

        /* reset：姿态归零并重新校准 */
        if ((packet->varList[0].type == CMD_STR_VAR_STRING) &&
            (String_CompareWithoutCase(packet->varList[0].string, "reset", 5U) == 0))
        {
            Attitude_Reset();
            CMD_Printf(comX, "姿态已归零，正在重新校准陀螺零偏，请保持静止\r\n");
            return CMD_NO_ERROR;
        }

        /* 参数既可能是字符串 "9"/"6"，也可能被解析成数字 9/6，两种都要认 */
        if (packet->varList[0].type == CMD_STR_VAR_STRING)
        {
            if (packet->varList[0].string[0] == '9')
            {
                wantNine = 1U;
            }
            else if (packet->varList[0].string[0] != '6')
            {
                CMD_PrintErr(comX, "参数只接受 6、9 或 reset\r\n");
                return CMD_ERROR_PARAMENER_FORMAT;
            }
        }
        else
        {
            if (packet->varList[0].intNumber == 9)
            {
                wantNine = 1U;
            }
            else if (packet->varList[0].intNumber != 6)
            {
                CMD_PrintErr(comX, "参数只接受 6、9 或 reset\r\n");
                return CMD_ERROR_PARAMENER_FORMAT;
            }
        }

        if (wantNine != 0U)
        {
            int8_t rc;

            /* 已经在 9 轴就别再动：探测会软复位磁力计，把稳定的 yaw 拽偏约 1 度 */
            if (Attitude_GetMode() == ATTITUDE_MODE_9AXIS)
            {
                CMD_Printf(comX, "已经是 9 轴模式，无需切换\r\n");
                return CMD_NO_ERROR;
            }

            /* 先单独探测磁力计，失败时把具体原因打出来，便于判断是旁路没开还是型号不对 */
            rc = Attitude_ProbeMag();

            if (rc != 0)
            {
                CMD_PrintErr(comX, "磁力计探测失败 rc=%d：", (int)rc);
                if (rc == -1)
                {
                    CMD_Printf(comX, "0x0C 无应答，ICM20948 与 AK09916 之间没连通\r\n");
                }
                else if (rc == -2)
                {
                    CMD_Printf(comX, "WIA2 不是 0x09，芯片型号不符\r\n");
                }
                else if (rc == -4)
                {
                    CMD_Printf(comX, "旁路写入后回读未生效，检查是否停在 Bank0\r\n");
                }
                else
                {
                    CMD_PrintErr(comX, "当前不是 ICM20948，没有内置磁力计\r\n");
                }
                return CMD_ERROR_EXCUTE;
            }

            Attitude_SetMode(ATTITUDE_MODE_9AXIS);
        }
        else
        {
            Attitude_SetMode(ATTITUDE_MODE_6AXIS);
        }

        CMD_Printf(comX, "已切换到 %d 轴模式\r\n",
                   (Attitude_GetMode() == ATTITUDE_MODE_9AXIS) ? 9 : 6);
        if (Attitude_GetMode() == ATTITUDE_MODE_9AXIS)
        {
            CMD_Printf(comX, "提示: 电机通电后磁场会被污染，yaw 可能跳变，静态再看\r\n");
        }
        return CMD_NO_ERROR;
    }

    CMD_Printf(comX, "用法: att            查看姿态\r\n");
    CMD_PrintErr(comX, "      att 6 | att 9  切换解算模式\r\n");
    CMD_PrintErr(comX, "      att reset      姿态归零并重新校准\r\n");
    CMD_PrintErr(comX, "      att magcal     开始磁力计标定（9 轴下），转动车体后 stop 结算\r\n");
    CMD_PrintErr(comX, "      att magcal stop | reset   结算并应用 / 清除标定\r\n");
    return CMD_ERROR_PARAMENER_FORMAT;
}

/**
 * @brief 立即停止底盘
 * @param comX 串口号
 * @param packet 变量数据包（未使用）
 * @retval CMD_NO_ERROR
 * @note  目标速度清零、速度环积分复位，两路输出 0/0，TB6612 高阻，电机惯性滑行。
 */
static uint16_t CMD_StrMotorStop(uint8_t comX, CmdStringDataPacket_T *packet)
{
    (void)packet;
    Chassis_Stop();
    CMD_Printf(comX, "已停车：目标速度清零，积分复位，输出 0/0 滑行\r\n");
    return CMD_NO_ERROR;
}

/**
 * @brief 读取 4 路编码器计数
 * @param comX 串口号
 * @param packet 变量数据包，可选 1 个参数「窗口毫秒数」
 * @retval CMD_NO_ERROR 或错误码
 * @note   Encoder_GetCounter() 读后即清零，所以：
 *         - 不带参数：打印「自上条命令以来」的增量，连敲两次就是两次之间的增量；
 *         - enc 1000 ：先清零、等 1s、再读，得到一个干净的 1 秒窗口，
 *           同时换算成「计数/秒」，比肉眼看增量好判断转速是否合理。
 *         窗口上限 5s，故意卡住避免这里阻塞主循环太久（超声波与 OLED 都靠前台跑）。
 */
static uint16_t CMD_StrEncoder(uint8_t comX, CmdStringDataPacket_T *packet)
{
    int16_t counts[ENCODER_COUNT];
    uint32_t windowMs = 0U;
    uint8_t i;

    if (packet->count >= 1U)
    {
        if (packet->varList[0].type != CMD_STR_VAR_NUMBER)
        {
            CMD_PrintErr(comX, "窗口毫秒数必须是数字\r\n");
            return CMD_ERROR_PARAMENER_FORMAT;
        }
        if (packet->varList[0].floatNumber > 0.0f)
        {
            windowMs = (uint32_t)packet->varList[0].floatNumber;
        }
        if (windowMs > 5000U)
        {
            windowMs = 5000U;
        }
    }

    if (windowMs > 0U)
    {
        for (i = 0U; i < (uint8_t)ENCODER_COUNT; i++)
        {
            (void)Encoder_GetCounter((EncoderSelect_T)i);
        }
        HAL_Delay(windowMs);
    }

    for (i = 0U; i < (uint8_t)ENCODER_COUNT; i++)
    {
        counts[i] = Encoder_GetCounter((EncoderSelect_T)i);
    }

    if (windowMs > 0U)
    {
        CMD_Printf(comX, "编码器 %lu ms 窗口: A=%d B=%d C=%d D=%d\r\n",
                   (unsigned long)windowMs, (int)counts[0], (int)counts[1],
                   (int)counts[2], (int)counts[3]);
        CMD_Printf(comX, "  折合每秒:      A=%ld B=%ld C=%ld D=%ld\r\n",
                   (long)counts[0] * 1000L / (long)windowMs,
                   (long)counts[1] * 1000L / (long)windowMs,
                   (long)counts[2] * 1000L / (long)windowMs,
                   (long)counts[3] * 1000L / (long)windowMs);
    }
    else
    {
        CMD_Printf(comX, "编码器增量(上次读取以来): A=%d B=%d C=%d D=%d\r\n",
                   (int)counts[0], (int)counts[1], (int)counts[2], (int)counts[3]);
    }

    return CMD_NO_ERROR;
}

/**
 * @brief 按键事件累计查询命令
 * @param comX 串口号
 * @param packet 变量数据包（未使用）
 * @retval CMD_NO_ERROR
 * @note   只看事件，不看电平：读的是 Key_Tick() 累计的事件次数，
 *         不消费 Key_Is*() 的标志，所以查询多少次都不会吞掉真实事件。
 *         四路为 PC1(MODE) / PC2(ENTER) / PC3(UP) / PC5(DOWN)，上拉低有效。
 */
static uint16_t CMD_StrKey(uint8_t comX, CmdStringDataPacket_T *packet)
{
    static const char *const names[KEY_NUMBER] = { "MODE", "ENTER", "UP", "DOWN" };
    KeyStat_T st;
    uint8_t i;

    (void)packet;

    CMD_Printf(comX, "按键事件累计 (MODE=PC3 ENTER=PC5 UP=PC2 DOWN=PC1):\r\n");
    CMD_Printf(comX, "  按键   单击   双击   长按   连击\r\n");
    for (i = 0U; i < (uint8_t)KEY_NUMBER; i++)
    {
        Key_GetStat((KeyEnum_T)i, &st);
        CMD_Printf(comX, "  %-5s  %4u   %4u   %4u   %4u\r\n",
                   names[i],
                   (unsigned)st.click,
                   (unsigned)st.dblClick,
                   (unsigned)st.longPress,
                   (unsigned)st.repeat);
    }
    CMD_Printf(comX, "  keyclr 可清零计数\r\n");

    return CMD_NO_ERROR;
}

/**
 * @brief 按键事件累计清零命令
 * @param comX 串口号
 * @param packet 变量数据包（未使用）
 * @retval CMD_NO_ERROR
 */
static uint16_t CMD_StrKeyClear(uint8_t comX, CmdStringDataPacket_T *packet)
{
    (void)packet;

    Key_ResetStat();
    CMD_Printf(comX, "按键事件累计已清零\r\n");

    return CMD_NO_ERROR;
}

/**
 * @brief 软件 I2C 总线扫描命令
 * @param comX 串口号
 * @param packet 变量数据包（未使用）
 * @retval CMD_NO_ERROR
 * @note   扫 7 位地址 0x08~0x77，把所有应答的地址列出来。
 *         用来确认 IMU 是否真的挂在总线上、地址是 0x68 还是 0x69、
 *         以及 PB10/PB11 上有没有别的从机（如 EEPROM、OLED 之类）。
 */
static uint16_t CMD_StrI2cScan(uint8_t comX, CmdStringDataPacket_T *packet)
{
    uint8_t count;
    uint8_t i;

    (void)packet;

    count = Imu_ScanBus();
    CMD_Printf(comX, "软件 I2C 扫描 (SCL=PB10 SDA=PB11)，共 %u 个器件应答:\r\n",
               (unsigned)count);

    for (i = 0U; i < count; i++)
    {
        CMD_Printf(comX, "  0x%02X\r\n", (unsigned)Imu_GetScanAddress(i));
    }

    if (count == 0U)
    {
        CMD_Printf(comX, "  无应答：检查 IMU 是否焊接、上拉电阻、3V3 供电\r\n");
    }

    return CMD_NO_ERROR;
}

/**
 * @brief IMU 数据读取命令
 * @param comX 串口号
 * @param packet 变量数据包：0 个参数读 1 帧，1 个参数为帧数（上限 50，间隔 100ms）
 * @retval CMD_NO_ERROR 或错误码
 * @note   加速度按 mg 输出、角速度按 0.1 度/秒 输出、温度保留 1 位，
 *         全部走整数格式化，不依赖 %f（本工程 printf 不开浮点支持）。
 *         上电时若 IMU 未识别，这里会再试一次初始化，方便不重启就插好模块。
 */
static uint16_t CMD_StrImu(uint8_t comX, CmdStringDataPacket_T *packet)
{
    uint32_t frames = 1U;
    uint32_t k;
    const ImuData_T *d;
    uint8_t i;
    int accX;
    int accY;
    int accZ;
    int gyroX;
    int gyroY;
    int gyroZ;
    int tempX10;

    if (packet->count > 0U)
    {
        if (packet->varList[0].type != CMD_STR_VAR_NUMBER)
        {
            CMD_PrintErr(comX, "帧数必须是数字\r\n");
            return CMD_ERROR_PARAMENER_FORMAT;
        }

        frames = packet->varList[0].unsignedNumber;
        if (frames == 0U) { frames = 1U; }
        if (frames > 50U) { frames = 50U; }
    }

    /* 上电没识别到就再试一次，模块可能是后插的 */
    if (Imu_GetChip() == IMU_CHIP_NONE)
    {
        (void)Imu_Init();
    }

    CMD_Printf(comX, "IMU: %s @0x%02X  WHO_AM_I=0x%02X  读失败 %lu 次\r\n",
               Imu_GetChipName(), (unsigned)Imu_GetAddress(),
               (unsigned)Imu_GetWhoAmI(), (unsigned long)Imu_GetErrorCount());

    if (Imu_GetChip() == IMU_CHIP_NONE)
    {
        uint8_t count = Imu_ScanBus();

        CMD_Printf(comX, "总线上没有 IMU 应答，扫描到 %u 个器件:\r\n", (unsigned)count);
        for (i = 0U; i < count; i++)
        {
            CMD_Printf(comX, "  0x%02X\r\n", (unsigned)Imu_GetScanAddress(i));
        }
        return CMD_NO_ERROR;
    }

    if (Imu_GetChip() == IMU_CHIP_UNKNOWN)
    {
        CMD_Printf(comX, "有应答但 WHO_AM_I 不认识，按上面的值查数据手册\r\n");
        return CMD_NO_ERROR;
    }

    for (k = 0U; k < frames; k++)
    {
        if (Imu_Update() != 0)
        {
            CMD_Printf(comX, "  第 %lu 帧读取失败\r\n", (unsigned long)(k + 1U));
            continue;
        }

        d = Imu_GetData();

        accX = (int)(d->accelX * 1000.0f);
        accY = (int)(d->accelY * 1000.0f);
        accZ = (int)(d->accelZ * 1000.0f);
        gyroX = (int)(d->gyroX * 10.0f);
        gyroY = (int)(d->gyroY * 10.0f);
        gyroZ = (int)(d->gyroZ * 10.0f);
        tempX10 = (int)(d->tempC * 10.0f);

        CMD_Printf(comX, "  %lu/%lu  加速度[mg] X%d Y%d Z%d  角速度[0.1dps] X%d Y%d Z%d  %d.%dC\r\n",
                   (unsigned long)(k + 1U), (unsigned long)frames,
                   accX, accY, accZ, gyroX, gyroY, gyroZ,
                   tempX10 / 10, (tempX10 < 0 ? -tempX10 : tempX10) % 10);

        if ((k + 1U) < frames)
        {
            HAL_Delay(100U);
        }
    }

    return CMD_NO_ERROR;
}


/**
 * @brief 查看与操作参数区
 * @param comX 串口号
 * @param packet 变量数据包
 * @retval CMD_NO_ERROR 或错误码
 * @note   param            查看 RAM 中的当前值
 *         param save       写入 Flash（先停车，擦除期间 CPU 取指挂起约 1 秒）
 *         param load       从 Flash 重新载入并下发
 *         param default    恢复默认值，只改 RAM，需再 save 才落盘
 *         每米脉冲数、死区、速度环参数为 0 表示尚未标定，读取方必须先判 0。
 */
static uint16_t CMD_StrParam(uint8_t comX, CmdStringDataPacket_T *packet)
{
    const Param_T *p;
    uint8_t rc;
    uint8_t i;
    int32_t kpMilli;
    int32_t kiMilli;

    if (packet->count > 1U)
    {
        CMD_PrintErr(comX, "用法: param [save|load|default]\r\n");
        return CMD_ERROR_PARAMENER_COUNT;
    }

    if (packet->count == 1U)
    {
        if (packet->varList[0].type != CMD_STR_VAR_STRING)
        {
            CMD_PrintErr(comX, "子命令必须是字符串：save / load / default\r\n");
            return CMD_ERROR_PARAMENER_FORMAT;
        }

        if (String_CompareWithoutCase(packet->varList[0].string, "save", 8U) == 0)
        {
            CMD_Printf(comX, "保存中：先停车，擦除期间约卡 1 秒...\r\n");

            /* 校准运行中也一并中止，擦写那一秒电机不能还在转 */
            Chassis_Stop();
            rc = Param_Save();
            if (rc == 0U)
            {
                Beep_Play(80U, 80U, 2U);
                CMD_Printf(comX, "已写入并回读校验通过\r\n");
            }
            else
            {
                CMD_PrintErr(comX, "保存失败，错误码 %u（2=解锁 3=擦除 4=编程 5=回读）\r\n",
                           (unsigned)rc);
                return CMD_ERROR_PARAMENER_FORMAT;
            }
        }
        else if (String_CompareWithoutCase(packet->varList[0].string, "load", 8U) == 0)
        {
            if (Param_Load() == 0U)
            {
                Param_Apply();
                CMD_Printf(comX, "已从 Flash 载入并下发\r\n");
            }
            else
            {
                CMD_Printf(comX, "Flash 中没有有效参数，RAM 保持当前值\r\n");
            }
        }
        else if (String_CompareWithoutCase(packet->varList[0].string, "default", 8U) == 0)
        {
            Param_ResetDefaults();
            Param_Apply();
            CMD_Printf(comX, "已恢复默认值（仅 RAM，需 param save 才写入 Flash）\r\n");
        }
        else
        {
            CMD_PrintErr(comX, "未知子命令，可用：save / load / default\r\n");
            return CMD_ERROR_PARAMENER_FORMAT;
        }
    }

    p = Param_Get();
    kpMilli = (int32_t)(p->speedKp * 1000.0f);
    kiMilli = (int32_t)(p->speedKi * 1000.0f);

    CMD_Printf(comX, "参数区 @0x%08lX  %s\r\n",
               (unsigned long)PARAM_FLASH_ADDR,
               (Param_IsStored() != 0U) ? "Flash 有效" : "Flash 无有效数据");

    for (i = 0U; i < (uint8_t)PARAM_MOTOR_COUNT; i++)
    {
        int32_t cpmCenti = (int32_t)(p->countsPerMeter[i] * 100.0f + 0.5f);

        CMD_Printf(comX, "  %c 方向 %+d 编码器 %+d  每米脉冲 %ld.%02ld  死区 %u.%u%% / %u.%u%%\r\n",
                   (char)('A' + i), (int)p->motorDir[i], (int)p->encoderSign[i],
                   (long)(cpmCenti / 100), (long)(cpmCenti % 100),
                   (unsigned)(p->deadZone[i][0] / 10U), (unsigned)(p->deadZone[i][0] % 10U),
                   (unsigned)(p->deadZone[i][1] / 10U), (unsigned)(p->deadZone[i][1] % 10U));
    }

    CMD_Printf(comX, "  速度环 Kp=%ld.%03ld Ki=%ld.%03ld\r\n",
               (long)(kpMilli / 1000), (long)(kpMilli % 1000),
               (long)(kiMilli / 1000), (long)(kiMilli % 1000));

    CMD_Printf(comX, "  前照灯默认 %u%%  蜂鸣 %s\r\n",
               (unsigned)p->headlightDefault,
               (p->beepEnable != 0U) ? "开" : "关");
    CMD_Printf(comX, "  尾灯默认 %s 亮度 %u%%  自定义色 R%u G%u B%u\r\n",
               RearLight_ModeName((RearLightMode_T)p->rearLightMode),
               (unsigned)p->rearLightBright,
               (unsigned)p->rearLightR, (unsigned)p->rearLightG, (unsigned)p->rearLightB);

    CMD_Printf(comX, "  电池电压系数 %.4f（bat cal 标定）\r\n", p->batteryRevise);

    return CMD_NO_ERROR;
}

/**
 * @brief 自动校准命令
 * @param comX 串口号
 * @param packet 变量数据包：speed 表示做速度环校准
 * @retval CMD_NO_ERROR 或错误码
 * @note   calibrate speed   启动速度环校准（必须架空车轮）
 *         校准逐轮进行：先扫正反向死区，再取两个工作点用两点法求增益，
 *         最后按 lambda 整定换算 Kp/Ki，结果写进参数区 RAM。
 *         过程非阻塞，约 15 秒，完成后串口自动打印结果。
 *         要固化需再发 param save。
 */
static uint16_t CMD_StrCalibrate(uint8_t comX, CmdStringDataPacket_T *packet)
{
    uint8_t rc;

    if (packet->count != 1U)
    {
        CMD_PrintErr(comX, "用法: calibrate speed  - 速度环自动校准（需架空车轮）\r\n");
        return CMD_ERROR_PARAMENER_COUNT;
    }

    if (packet->varList[0].type != CMD_STR_VAR_STRING)
    {
        CMD_PrintErr(comX, "子命令必须是字符串，目前只有 speed\r\n");
        return CMD_ERROR_PARAMENER_FORMAT;
    }

    if (String_CompareWithoutCase(packet->varList[0].string, "speed", 8U) != 0)
    {
        CMD_PrintErr(comX, "未知子命令，目前只有 speed\r\n");
        return CMD_ERROR_PARAMENER_FORMAT;
    }

    CMD_Printf(comX, "速度环校准开始，约 15 秒\r\n");
    CMD_Printf(comX, "  前提：车轮必须架空，整车不得落地\r\n");
    CMD_Printf(comX, "  过程：逐轮扫正反向死区 -> 两点法求增益 -> 换算 Kp/Ki\r\n");

    rc = Chassis_CalibStart(comX);
    if (rc == 0U)
    {
        return CMD_NO_ERROR;
    }

    if (rc == 1U)
    {
        CMD_PrintErr(comX, "拒绝：车正在按速度指令运行，先发 motor 0 0 停车\r\n");
    }
    else if (rc == 2U)
    {
        CMD_PrintErr(comX, "拒绝：安全闸未开放，检查 PD3 使能开关或解除急停\r\n");
    }
    else
    {
        CMD_PrintErr(comX, "拒绝：已经在标定中\r\n");
    }

    return CMD_ERROR_PARAMENER_FORMAT;
}

/**
 * @brief 导出 OLED 显存的一段（32 字节）为十六进制文本
 * @param comX 串口号
 * @param packet 参数：<页> <段>，页 0~7，段 0~3
 * @retval CMD_NO_ERROR / CMD_PARAMETER_ERROR
 * @note  只输出显存原始字节，固件不做任何图片编码——BMP/PNG 都在 PC 端生成。
 *        格式：一行 "OLEDS <页> <段> <64 个 hex 字符>"，后跟 "OLEDS end"。
 *
 *        为什么一次只给 32 字节：
 *        - CMD_Printf 的临时行缓冲 CMD_IO_LINE_SIZE = 256 字节，
 *          一页 128 字节转 hex 是 256 字符，加前缀必被截断；
 *        - stdout 缓冲 CMD_IO_STDOUT_SIZE = 512 字节，满了静默丢弃；
 *        - 实测整页(320 字节省略 flush)或半页都还会在中途截断。
 *        32 字节 = 64 hex 字符，加前缀约 80 字节，离两个上限都很远，
 *        是整个链路里唯一实测稳定的粒度。PC 端按页 x 段循环调用。
 */
static uint16_t CMD_StrOledDump(uint8_t comX, CmdStringDataPacket_T *packet)
{
    static const char s_Hex[] = "0123456789abcdef";
    char    chunk[96];
    uint8_t page;
    uint8_t seg;
    uint8_t idx;
    int16_t x;
    int16_t y;
    int     n;

    if ((packet == NULL) || (packet->varList == NULL) || (packet->count < 2U))
    {
        CMD_PrintErr(comX, "用法: oledb <页 0~7> <段 0~3>`r`n");
        return CMD_ERROR_PARAMENER_COUNT;
    }

    page = (uint8_t)packet->varList[0].intNumber;
    seg  = (uint8_t)packet->varList[1].intNumber;
    if ((page >= (OLED_HEIGHT / 8U)) || (seg >= 4U))
    {
        CMD_PrintErr(comX, "范围: 页 0~7, 段 0~3`r`n");
        return CMD_ERROR_PARAMENER_COUNT;
    }

    CMD_Printf(comX, "OLEDS %u %u ", (unsigned)page, (unsigned)seg);
    n = 0;
    for (idx = 0U; idx < 32U; idx++)
    {
        uint8_t value = 0U;
        x = (int16_t)(seg * 32U + idx);
        for (y = 0; y < 8; y++)
        {
            if (OLED_GetPoint(x, (int16_t)(page * 8U + (uint8_t)y)) != 0U)
            {
                value |= (uint8_t)(1U << y);
            }
        }
        chunk[n++] = s_Hex[(value >> 4) & 0x0F];
        chunk[n++] = s_Hex[value & 0x0F];
    }
    chunk[n] = '\0';
    CMD_Printf(comX, "%s\r\n", chunk);
    CMD_Printf(comX, "OLEDS end\r\n");
    return CMD_NO_ERROR;
}

/**
 * @brief 软件复位（reboot）：立即重启板子
 * @param comX 串口号
 * @param packet 变量数据包（未使用）
 * @retval 不返回
 * @note  走 NVIC_SystemReset()，复位后 RCC->CSR 的 SFTRSTF 置位，
 *        `wdt` 会显示 "本次复位: SOFT"。
 *
 *        以前这里叫 wdthang，靠死循环等看门狗咬。改成 reboot 的原因：
 *        1) 死循环要等 3 秒，且期间串口完全无响应，容易误判成死机；
 *        2) 验证看门狗"该咬会咬"已经做过了（见 AGENTS.md 约束 43），
 *           这个命令现在的用途是"把板子重启一下"，不该再绕道看门狗。
 *
 *        调 Param_Save() 前后、烧录后要重新初始化时，用这条比重插拔电源快。
 */
static uint16_t CMD_StrReboot(uint8_t comX, CmdStringDataPacket_T *packet)
{
    (void)packet;

    /* 必须用"立即发送"而不是 CMD_Printf + Flush：
     *
     *   CMD_IO_Flush() 只是把缓冲交给 UART_SendArray()，那是往 TxFIFO 排队，
     *   由 UART_ProcessTx() 在后续主循环里推进。而我们马上就要复位，
     *   主循环再也不转了 —— 队列里的字节一个都发不出去。
     *   实测：CMD_Printf + Flush + DWT_DelayMs(10) 时，PC 端收不到任何提示。
     *
     *   UART_SendStringImm() 走 HAL_UART_Transmit()，阻塞到最后一个字节
     *   移位完成才返回，所以它之后复位是安全的。 */
    UART_SendStringImm((UartPort_T)comX, "正在重启...\r\n");

    NVIC_SystemReset();

    /* NVIC_SystemReset() 不返回，这里只是让编译器闭嘴 */
    return CMD_NO_ERROR;
}

/**
 * @brief 查看看门狗状态与复位原因
 * @param comX 串口号
 * @param packet 变量数据包（未使用）
 * @retval CMD_NO_ERROR
 * @note  喂狗计数持续增长 = IDLE 钩子在正常工作。
 *        若数目长时间不变，说明主循环没进空闲态（某个任务卡住了）。
 */
static uint16_t CMD_StrWatchdog(uint8_t comX, CmdStringDataPacket_T *packet)
{
    uint32_t feeds;

    (void)packet;

    feeds = Watchdog_GetFeedCount();
    CMD_Printf(comX, "看门狗: 运行中, 超时 %u ms\r\n", (unsigned)WATCHDOG_TIMEOUT_MS);
    CMD_Printf(comX, "喂狗次数: %lu\r\n", (unsigned long)feeds);
    CMD_Printf(comX, "本次复位: %s\r\n",
               Watchdog_ResetCauseName(Watchdog_GetResetCause()));
    return CMD_NO_ERROR;
}

/**
 * @brief 注册字符串业务命令
 * @param 无
 * @retval 无
 * @note   先调用 CMD_StrBaseInit() 拿到 list/help/test 基础命令（它会清空命令表），
 *         再追加本板业务命令；由 CMD_Init() 调用
 */
void CMD_StringProcInit(void)
{
    CMD_StrBaseInit();

    (void)CMD_StrAdd("ping", CMD_StrPing, 0U, "ping - 连通性测试");
    (void)CMD_StrAdd("ver", CMD_StrVersion, 0U, "ver - 查看固件版本与时钟");
    (void)CMD_StrAdd("net", CMD_StrNet, CMD_STR_VARIABLE_PARAMS,
                     "net [ip <a.b.c.d>|rssi <-120~-1>] - 上位机链路信息，主界面显示");
    (void)CMD_StrAdd("led", CMD_StrLed, 1U, "led <0|1|2> - 0=灭 1=亮 2=翻转");
    (void)CMD_StrAdd("beep", CMD_StrBeep, 1U, "beep <0|N> - 0=停, N=响 N 声(每声100ms,间隔100ms)");
    (void)CMD_StrAdd("light", CMD_StrLight, CMD_STR_VARIABLE_PARAMS,
                     "light [<0|1>|front <0~100>|rear [mode off|auto|custom|bright <0~100>|rgb <r> <g> <b>]]"
                     " - 前照灯 PWM 与尾灯(WS2812)");
    (void)CMD_StrAdd("bright", CMD_StrBright, 1U, "bright <0~100> - 前照灯亮度百分比 (等同 light front)");
    (void)CMD_StrAdd("home", CMD_StrHome, 0U, "home - 机械臂回中（4 关节 0 度，爪子 50%）");
    (void)CMD_StrAdd("stop", CMD_StrStop, 0U, "stop - 舵机停止/解除过载保护（#255PDST!）");
    (void)CMD_StrAdd("pulse", CMD_StrPulse, 2U, "pulse <ID> <脉宽us> - 按裸 ID 直接下发，用于反查 ID");
    (void)CMD_StrAdd("arm", CMD_StrArm, CMD_STR_VARIABLE_PARAMS,
                     "arm [<x> <z>] - 机械臂末端坐标(mm)，无参数则查看当前位姿");
    (void)CMD_StrAdd("us", CMD_StrUltrasonic, 0U, "us - 读取前后超声波距离");
    (void)CMD_StrAdd("bat", CMD_StrBattery, CMD_STR_VARIABLE_PARAMS, "bat [cal <实测mV>] - 读电池电压；带 cal 用万用表读数校准");
    (void)CMD_StrAdd("adc", CMD_StrAdc, CMD_STR_VARIABLE_PARAMS,
                     "adc [scan|<ch>|ratio <实测mV>] - ADC 寄存器与 VREFINT 体检，反查电压读数偏差");
    (void)CMD_StrAdd("stat", CMD_StrStatus, 0U, "stat - 查看串口收发统计");
    (void)CMD_StrAdd("strict", CMD_StrStrict, 1U, "strict <0|1> - HEX CRC 严格/宽松校验");
    (void)CMD_StrAdd("bcast", CMD_StrBroadcast, 1U, "bcast <间隔ms|0> - 0x04 状态帧周期广播");
    (void)CMD_StrAdd("motor", CMD_StrMotor, CMD_STR_VARIABLE_PARAMS,
                     "motor <v> <w> - 差速底盘速度：v 线速度 m/s，w 角速度 rad/s，如 motor 0.1 0.2");
    (void)CMD_StrAdd("mstop", CMD_StrMotorStop, 0U, "mstop - 立即停全部电机");
    (void)CMD_StrAdd("enc", CMD_StrEncoder, CMD_STR_VARIABLE_PARAMS,
                     "enc [窗口ms] - 读 4 路编码器计数（读后清零，给窗口ms则换算每秒）");
    (void)CMD_StrAdd("key", CMD_StrKey, 0U, "key - 查看四路按键事件累计(单击/双击/长按/连击)");
    (void)CMD_StrAdd("keyclr", CMD_StrKeyClear, 0U, "keyclr - 清零按键事件累计计数");
    (void)CMD_StrAdd("i2c", CMD_StrI2cScan, 0U, "i2c - 扫描软件 I2C 总线(SCL=PB10 SDA=PB11)上所有器件");
    (void)CMD_StrAdd("imu", CMD_StrImu, CMD_STR_VARIABLE_PARAMS,
                     "imu [帧数] - 读 IMU 加速度/角速度/温度，默认 1 帧，最多 50 帧");
    (void)CMD_StrAdd("calibrate", CMD_StrCalibrate, CMD_STR_VARIABLE_PARAMS,
                     "calibrate speed - 速度环自动校准（须架空车轮，结果需 param save 固化）");
    (void)CMD_StrAdd("param", CMD_StrParam, CMD_STR_VARIABLE_PARAMS,
                     "param [save|load|default] - 查看参数区；save 写 Flash(先停车, 约卡 1s)");
    (void)CMD_StrAdd("pad", CMD_StrPad, CMD_STR_VARIABLE_PARAMS,
                     "pad [speed <v> <w>|off] - RC500 手柄遥控：查看状态/设速度上限/退出");
    (void)CMD_StrAdd("oledb", CMD_StrOledDump, 2U, "oledb <page 0~7> <seg 0~3> - export 32 bytes of OLED gram, PC side converts via oled_shot.py");
    (void)CMD_StrAdd("wdt", CMD_StrWatchdog, 0U, "wdt - 查看看门狗状态、喂狗次数与本次复位原因");
    (void)CMD_StrAdd("reboot", CMD_StrReboot, 0U, "reboot - 软件复位，立即重启板子");
    (void)CMD_StrAdd("att", CMD_StrAttitude, CMD_STR_VARIABLE_PARAMS,
                     "att [6|9|reset|magcal] - IMU 姿态角：查看/切 6 或 9 轴/归零重校/磁力计标定");
}
