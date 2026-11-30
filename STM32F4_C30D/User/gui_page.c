/**
  * @file    gui_page.c
  * @brief   OLED 菜单的全部页面：菜单项表、页面绘制、按键处理、可编辑参数表
  * @note    框架（按键队列/导航栈/滚屏/绘制工具）在 gui.c，本文件只管"每一页画什么、
  *          按下去干什么"。
  *
  *          三处硬约束，改代码前先看：
  *          1. 参数只写 Param_Working()，落 Flash 一律走"参数存储"页的 Param_Save()，
  *             那个函数会停车并卡约 1 秒，不能在别处调。
  *          2. 底盘标定必须先 Gamepad_Disable() 独占：遥控接管时 Chassis_CalibStart()
  *             直接返回 1，界面上只会看到"车还在运行"，很难查。
  *          3. 机械臂卸力会让舵机掉力、手臂自由下落，必须走二次确认页，不能一步直达。
  *
  *          宽度预算：一行 128 像素，8x16 字号下 ASCII 占 8 列、汉字占 16 列，
  *          汉字超过 7 个就溢出，改文案前先数一遍。
  */

#include <stdio.h>
#include <string.h>
#include <stddef.h>

#include "gui.h"
#include "gui_page.h"
#include "bsp_oled.h"
#include "bsp_param.h"
#include "bsp_attitude.h"
#include "bsp_ultrasonic.h"
#include "bsp_chassis.h"
#include "bsp_servo.h"
#include "bsp_gamepad.h"
#include "bsp_safety.h"
#include "bsp_battery.h"
#include "bsp_headlight.h"
#include "bsp_version.h"
#include "net_link.h"
#include "app_pad.h"

/* ---------------- 常量 ---------------- */

#define GUI_BOOT_TICKS      15U    /* 100 ms 一拍，15 拍约 1.5 秒 */

#define GUI_GRIPPER_STEP    5U     /* 爪子一次调 5% */
#define GUI_ARM_STEP_MM     10.0f  /* x/z 一次调 10mm */
#define GUI_ARM_MOVE_MS     200U   /* 爪子单步运动的平滑时间 */
#define GUI_ARM_SPIN_STEP   5.0f   /* 爪子旋转一次调 5 度 */

/* ---------------- 可编辑参数表 ---------------- */

typedef enum __GUI_ParamIdx_T
{
    GP_L_DEAD_FWD = 0,   /* 左轮前馈死区 */
    GP_L_DEAD_REV,       /* 左轮回馈死区 */
    GP_R_DEAD_FWD,       /* 右轮前馈死区 */
    GP_R_DEAD_REV,       /* 右轮回馈死区 */
    GP_SPEED_KP,         /* 速度环比例 */
    GP_SPEED_KI,         /* 速度环积分 */
    GP_ODOM_LEFT,        /* 每米计数 左 */
    GP_ODOM_RIGHT,       /* 每米计数 右 */
    GP_HEADLIGHT,        /* 上电前照灯亮度 */
    GP_REAR_BRIGHT,      /* 尾灯亮度 */
    GP_MOTOR_DIR_A,      /* 电机方向 A */
    GP_MOTOR_DIR_B,      /* 电机方向 B */
    GP_ENCODER_A,        /* 编码器极性 A */
    GP_ENCODER_B,        /* 编码器极性 B */
    GP_COUNT
} GUI_ParamIdx_T;

typedef enum __GUIValType_T
{
    GUI_VT_U8 = 0,
    GUI_VT_U16,
    GUI_VT_I8,
    GUI_VT_F32
} GUIValType_T;

/*
 * 一个可编辑参数的描述。
 *
 * scale 是"原始值到显示值"的换算系数：死区在参数区里存的是 0.1% 为单位，
 * 显示成百分比要乘 0.1，写回时再除回去。其余参数一律 1.0。
 * offset 用 offsetof 而不是裸指针，因为 Param_Working() 的地址要到运行时才确定，
 * 而这张表必须是编译期常量。
 */
typedef struct __GUI_ParamDef_T
{
    const char *name;
    uint16_t    offset;    /* 相对 Param_T 起始的字节偏移 */
    uint8_t     type;      /* GUIValType_T */
    float       scale;
    float       min;       /* 显示值下限 */
    float       max;       /* 显示值上限 */
    float       step;      /* 一次调整多少（显示值） */
    uint8_t     decimals;  /* 显示小数位 */
    const char *unit;
} GUI_ParamDef_T;

static const GUI_ParamDef_T s_ParamDefs[GP_COUNT] =
{
    { "左轮前馈", offsetof(Param_T, deadZone[0][0]), GUI_VT_U16, 0.1f, 0.0f, 100.0f, 1.0f, 1U, "%" },
    { "左轮回馈", offsetof(Param_T, deadZone[0][1]), GUI_VT_U16, 0.1f, 0.0f, 100.0f, 1.0f, 1U, "%" },
    { "右轮前馈", offsetof(Param_T, deadZone[1][0]), GUI_VT_U16, 0.1f, 0.0f, 100.0f, 1.0f, 1U, "%" },
    { "右轮回馈", offsetof(Param_T, deadZone[1][1]), GUI_VT_U16, 0.1f, 0.0f, 100.0f, 1.0f, 1U, "%" },
    { "速度 Kp",  offsetof(Param_T, speedKp),        GUI_VT_F32, 1.0f, 0.0f,  50.0f,  0.2f, 2U, ""  },
    { "速度 Ki",  offsetof(Param_T, speedKi),        GUI_VT_F32, 1.0f, 0.0f, 100.0f,  0.5f, 2U, ""  },
    { "每米计数 左", offsetof(Param_T, countsPerMeter[0]), GUI_VT_F32, 1.0f, 0.0f, 20000.0f, 10.0f, 0U, "" },
    { "每米计数 右", offsetof(Param_T, countsPerMeter[1]), GUI_VT_F32, 1.0f, 0.0f, 20000.0f, 10.0f, 0U, "" },
    { "前照灯亮度", offsetof(Param_T, headlightDefault), GUI_VT_U8, 1.0f, 0.0f, 100.0f, 5.0f, 0U, "%" },
    { "后灯亮度",   offsetof(Param_T, rearLightBright),  GUI_VT_U8, 1.0f, 0.0f, 100.0f, 5.0f, 0U, "%" },
    { "电机方向 A", offsetof(Param_T, motorDir[0]),  GUI_VT_I8,  1.0f, -1.0f,  1.0f, 1.0f, 0U, ""  },
    { "电机方向 B", offsetof(Param_T, motorDir[1]),  GUI_VT_I8,  1.0f, -1.0f,  1.0f, 1.0f, 0U, ""  },
    { "编码器极性 A", offsetof(Param_T, encoderSign[0]), GUI_VT_I8, 1.0f, -1.0f, 1.0f, 1.0f, 0U, "" },
    { "编码器极性 B", offsetof(Param_T, encoderSign[1]), GUI_VT_I8, 1.0f, -1.0f, 1.0f, 1.0f, 0U, "" }
};

/* ---------------- 页面内部状态 ---------------- */

static uint8_t s_BootTick = 0U;

/* 参数编辑页：当前编辑的描述、当前值对应第几档 */
static const GUI_ParamDef_T *s_EditDef   = NULL;
static int32_t               s_EditIdx   = 0;
static uint8_t               s_EditSaved = 0U;   /* 1 = 本页刚写入过，第三行显示"已写入" */

/* 底盘标定页：0xFF 表示本次进页还没尝试启动 */
static uint8_t s_ChassisCalRet = 0xFFU;

/* 参数存储页：0xFF 表示本次上电还没保存过 */
static uint8_t s_StorageRet = 0xFFU;

/* 机械臂 x/z 页：s_ArmField 0=X 1=Z，值以 mm 为单位；爪子停在 1500us 对应 50% */
static uint8_t     s_ArmField   = 0U;
static float       s_ArmX       = 200.0f;
static float       s_ArmZ       = 0.0f;   /* z 以 1 号舵机轴为 0，(200, 0) 正好水平前伸、与肩同高 */
static uint8_t     s_ArmMoved   = 0U;      /* 1 = 本页刚成功下发过 */
static ArmStatus_T s_ArmStatus  = ARM_OK;  /* 当前坐标的可达性 */
static uint8_t     s_GripperPct = 50U;
static uint8_t     s_GripperApplied = 0U;
static float       s_SpinDeg    = 0.0f;   /* 爪子旋转角 -90~90，与腕关节 s4 同一个量 */
static uint8_t     s_SpinApplied = 0U;

/* 确认页 */
static uint8_t s_ConfirmAction = (uint8_t)GUI_ACT_NONE;
static uint8_t s_ConfirmDone   = 0U;

/* ---------------- 参数读写 ---------------- */

/**
  * @brief  把参数区里的原始值读成显示值
  * @param  def 参数描述
  * @retval 显示值（已乘 scale）
  * @note   Param_Working() 与 Param_Get() 是同一块内存，改这里立即影响运行值，
  *         只是没落 Flash。
  */
static float Param_ReadDisp(const GUI_ParamDef_T *def)
{
    const uint8_t *base = (const uint8_t *)Param_Working();
    float          raw  = 0.0f;

    switch (def->type)
    {
        case GUI_VT_U8:
            raw = (float)(*(const uint8_t *)(base + def->offset));
            break;

        case GUI_VT_U16:
            raw = (float)(*(const uint16_t *)(base + def->offset));
            break;

        case GUI_VT_I8:
            raw = (float)(*(const int8_t *)(base + def->offset));
            break;

        default:
            raw = *(const float *)(base + def->offset);
            break;
    }

    return raw * def->scale;
}

/**
  * @brief  把显示值写回参数区
  * @param  def 参数描述
  * @param  dispVal 显示值（会按 scale 除回原始单位）
  * @retval 无
  * @note   只写 RAM，不碰 Flash；写完由调用方补一次 Param_Apply()。
  */
static void Param_WriteDisp(const GUI_ParamDef_T *def, float dispVal)
{
    uint8_t *base = (uint8_t *)Param_Working();
    float    raw  = (def->scale != 0.0f) ? (dispVal / def->scale) : dispVal;

    switch (def->type)
    {
        case GUI_VT_U8:
            *(uint8_t *)(base + def->offset) = (uint8_t)(raw + 0.5f);
            break;

        case GUI_VT_U16:
            *(uint16_t *)(base + def->offset) = (uint16_t)(raw + 0.5f);
            break;

        case GUI_VT_I8:
            *(int8_t *)(base + def->offset) =
                (int8_t)((raw >= 0.0f) ? (raw + 0.5f) : (raw - 0.5f));
            break;

        default:
            *(float *)(base + def->offset) = raw;
            break;
    }
}

/* ---------------- 小工具 ---------------- */

/**
  * @brief  在指定行显示一个带符号的角度
  * @param  row 列表行号 0~2
  * @param  tag 轴标签 'R' / 'P' / 'Y'
  * @param  deg 角度，单位度
  * @retval 无
  * @note   裸机没有浮点 printf，用 GUI_FmtFloat 手工插小数点，精度 0.1 度。
  */
static void GUI_ShowAngleRow(uint8_t row, char tag, float deg)
{
    char    buf[12];
    int16_t y = (int16_t)(GUI_TITLE_HEIGHT + (uint16_t)row * GUI_ROW_HEIGHT);

    GUI_FmtFloat(buf, sizeof(buf), deg, 1U);

    if (buf[0] != '-')
    {
        OLED_Printf(6, y, OLED_FONT_8X16, "%c +%s", tag, buf);
    }
    else
    {
        OLED_Printf(6, y, OLED_FONT_8X16, "%c %s", tag, buf);
    }
}

/* ---------------- 开机画面 ---------------- */

/**
  * @brief  开机画面
  * @retval 无
  */
static void PageBoot_Draw(void)
{
    OLED_ShowStringEx(8, 4, "ROS2小车控制板", OLED_FONT_8X16);
    OLED_ShowStringEx(8, 24, "OLED 菜单系统", OLED_FONT_8X16);
    OLED_ShowStringEx(8, 44, "正在加载中...", OLED_FONT_8X16);
}

/**
  * @brief  开机画面计时，到点换主菜单
  * @retval 无
  * @note   用 GUI_Replace() 而不是 GUI_Goto()：开机页不该留在导航栈里，
  *         否则在主菜单按 MODE 会退回开机画面。
  */
static void PageBoot_Tick(void)
{
    s_BootTick++;

    if (s_BootTick >= GUI_BOOT_TICKS)
    {
        GUI_Replace(GUI_PAGE_HOME, 0U);
    }
}

/**
  * @brief  开机画面按任意键进入主菜单
  * @param  key 按键语义
  * @retval 1 已处理
  */
static uint8_t PageBoot_Key(GUI_Key_T key)
{
    if (key == GUI_KEY_NONE)
    {
        return 0U;
    }

    GUI_Replace(GUI_PAGE_HOME, 0U);

    return 1U;
}

/* ---------------- 主界面 ---------------- */

/*
 * 电池电量换算区间：3S 锂电，满 12.6 V、空 9.9 V（3.3 V/节）。
 * 换电池组只改这两个数，图标和百分比一起跟着变；
 * 如果是 12 V 铅酸，把满电改成 12.7、空电改成 11.0 更准。
 */
#define GUI_BATT_FULL_MV     12600.0f
#define GUI_BATT_EMPTY_MV     9900.0f

/**
  * @brief  电压折算成电量百分比
  * @param  mv 电池电压，单位 mV
  * @retval 0~100
  */
static uint8_t GUI_BatteryPercent(float mv)
{
    if (mv >= GUI_BATT_FULL_MV)
    {
        return 100U;
    }

    if (mv <= GUI_BATT_EMPTY_MV)
    {
        return 0U;
    }

    return (uint8_t)((mv - GUI_BATT_EMPTY_MV) * 100.0f /
                     (GUI_BATT_FULL_MV - GUI_BATT_EMPTY_MV));
}

/**
  * @brief  格式化带符号的定点数
  * @param  dst 输出缓冲
  * @param  size 缓冲大小
  * @param  value 数值
  * @param  decimals 小数位
  * @retval 无
  * @note   正数也补 '+'，这样刷新时数字宽度不变，整行不会左右跳。
  */
static void GUI_FmtSign(char *dst, uint32_t size, float value, uint8_t decimals)
{
    char num[12];

    GUI_FmtFloat(num, sizeof(num), (value < 0.0f) ? -value : value, decimals);
    (void)snprintf(dst, size, "%c%s", (value < 0.0f) ? '-' : '+', num);
}

/**
  * @brief  格式化超声波距离
  * @param  dst 输出缓冲
  * @param  size 缓冲大小
  * @param  cm 距离，<=0 视为无回波
  * @retval 无
  */
static void GUI_FmtCm(char *dst, uint32_t size, float cm)
{
    if (cm <= 0.0f)
    {
        (void)snprintf(dst, size, "--");
    }
    else
    {
        GUI_FmtFloat(dst, size, cm, 0U);
    }
}

/**
  * @brief  主界面：六行信息面板
  * @retval 无
  * @note   信息量比菜单页大得多，8x16 一屏只放得下四行，所以这里整体用 6x8：
  *         标题栏 16 像素 + 六行各 8 像素正好铺满 64 行。
  *         代价是标签只能用英文缩写（6x8 没有中文字模），
  *         换来的是电压、链路、测距、速度、姿态全在一屏。
  *
  *         行 1/行 2 的图标统一贴左边缘（x=0），文字从 x=18 起，
  *         右侧百分比固定右对齐到 x=104。
  *
  *         行 1  BAT 电压 + 电量图标 + 百分比
  *         行 2  WiFi 信号条 + 连接 IP + 信号百分比（地址不带 "IP " 前缀，
  *                否则 15 字符地址会吃掉百分比的 24 像素）
  *         行 3  前后超声波距离（FRONT 左对齐、BACK 右对齐，避免拼成一句超宽）
  *         行 4  线速度与角速度
  *         行 5  三轴姿态角
  *         行 6  急停警示（优先）或进菜单提示
  */
static void PageHome_Draw(void)
{
    const AttitudeAngle_T *att = Attitude_GetAngle();
    const ChassisState_T  *ch  = Chassis_GetState();
    char    buf[32];
    char    n1[12];
    char    n2[12];
    char    n3[12];
    uint8_t pct;
    float   mvBat;
    int16_t y;
    int16_t end;

    OLED_ShowStringEx(3, 0, "小车控制板", OLED_FONT_8X16);

    /* ---- 行 1：电池，图标在左、百分比在右 ---- */
    y = (int16_t)GUI_TITLE_HEIGHT;

    /* Battery_GetVoltage() 返回单位是伏特，而 GUI_BatteryPercent() 比的是毫伏
       （GUI_BATT_FULL_MV / GUI_BATT_EMPTY_MV）。以前这里直接把 11.51 传进去，
       "11.51 <= 9900" 恒成立，于是百分比永远 0%、图标永远是个空框，
       偏偏左边的 "BAT 11.51V" 数字是对的 —— 看上去像"电量显示失效"。
       一帧只读一次，保证百分比和电压数字来自同一次采样。 */
    mvBat = Battery_GetVoltage() * 1000.0f;
    pct   = GUI_BatteryPercent(mvBat);

    GUI_FmtFloat(n1, sizeof(n1), mvBat / 1000.0f, 1U);
    (void)snprintf(buf, sizeof(buf), "P=%4sV", n1);
    OLED_ShowStringEx(85, 0, buf, OLED_FONT_6X8);

    (void)snprintf(buf, sizeof(buf), "%3d%%", (int)pct);
    OLED_ShowStringEx(85, 8, buf, OLED_FONT_6X8);

    GUI_DrawBatteryIcon(111, 8, pct);

    OLED_ReverseArea(0, 0, OLED_WIDTH, GUI_TITLE_HEIGHT);

    OLED_DrawLine(0, (int16_t)(GUI_TITLE_HEIGHT - 1U),
                  (int16_t)(OLED_WIDTH - 1U), (int16_t)(GUI_TITLE_HEIGHT - 1U), 0U);

    /* ---- 行 2：WiFi 信号条 + 连接 IP + 信号百分比 ---- */
    y = (int16_t)GUI_TITLE_HEIGHT;

    GUI_DrawWifiIcon(0, y, NetLink_GetRssiLevel());

    (void)snprintf(buf, sizeof(buf), "IP=%s", NetLink_GetIp());
    /* x=13 起写：WiFi 图标占 0..10（4 根柱、3px 间距、最宽 2px），
       留 2px 间隙；IP 最长 15 字符到 102，百分比固定在 104。 */
    OLED_ShowStringEx(13, y, buf, OLED_FONT_6X8);

    /* 地址最长 15 字符（255.255.255.255）到 x=102，百分比固定右对齐到 104，
       两头刚好卡住；这里仍留个护栏，万一 SetIp 以后放宽长度也不压字 */
    end = (int16_t)(13 + (int16_t)(strlen(buf) * 6U));
    if (end <= 103)
    {
        if (NetLink_HasRssi() != 0U)
        {
            (void)snprintf(buf, sizeof(buf), "%3d%%", (int)NetLink_GetRssiPercent());
        }
        else
        {
            (void)snprintf(buf, sizeof(buf), " -- ");
        }
        OLED_ShowStringEx(104, y, buf, OLED_FONT_6X8);
    }

    /* ---- 行 3：超声波测距 ---- */
    GUI_FmtCm(n1, sizeof(n1), Ultrasonic_GetDistanceCm(ULTRASONIC_FRONT));
    GUI_FmtCm(n2, sizeof(n2), Ultrasonic_GetDistanceCm(ULTRASONIC_BACK));

    /* FRONT 左对齐、BACK 右对齐到最右一列。
       拼成一句 "FRONT 400cm BACK 400cm" 要 22 字符 = 132 像素，会顶出屏幕；
       左对齐硬排又会在 400cm 时挤成 "400cmBACK"，所以短的 BACK 靠右站开。 */
    (void)snprintf(buf, sizeof(buf), "FRONT=%scm", n1);
    OLED_ShowStringEx(0, (int16_t)(GUI_TITLE_HEIGHT + 8), buf, OLED_FONT_6X8);

    (void)snprintf(buf, sizeof(buf), "BACK=%scm", n2);
    OLED_ShowStringEx((int16_t)((int16_t)OLED_WIDTH - (int16_t)(strlen(buf) * 6U)),
                      (int16_t)(GUI_TITLE_HEIGHT + 8), buf, OLED_FONT_6X8);

    /* ---- 行 4：速度 ---- */
    GUI_FmtSign(n1, sizeof(n1), ch->linearMps, 2U);
    GUI_FmtSign(n2, sizeof(n2), ch->angularRps, 2U);
    (void)snprintf(buf, sizeof(buf), "v=%sm/s w=%sr/s", n1, n2);
    OLED_ShowStringEx(0, (int16_t)(GUI_TITLE_HEIGHT + 16), buf, OLED_FONT_6X8);

    /* ---- 行 5：姿态 ---- */
    if (Attitude_GetStatus() == ATTITUDE_STATUS_NO_IMU)
    {
        OLED_ShowStringEx(0, (int16_t)(GUI_TITLE_HEIGHT + 24), "R=-- P=-- Y=--", OLED_FONT_6X8);
    }
    else
    {
        GUI_FmtSign(n1, sizeof(n1), att->roll, 0U);
        GUI_FmtSign(n2, sizeof(n2), att->pitch, 0U);
        GUI_FmtSign(n3, sizeof(n3), att->yaw, 1U);
        (void)snprintf(buf, sizeof(buf), "R=%s P=%s Y=%s", n1, n2, n3);
        OLED_ShowStringEx(0, (int16_t)(GUI_TITLE_HEIGHT + 24), buf, OLED_FONT_6X8);
    }

    /* ---- 行 6：急停优先 ---- */
    if (Safety_IsEstopped() != 0U)
    {
        OLED_ShowStringEx(0, (int16_t)(GUI_TITLE_HEIGHT + 32), "!!  急停锁定  !!", OLED_FONT_8X16);
        OLED_ReverseArea(0, (int16_t)(GUI_TITLE_HEIGHT + 32), OLED_WIDTH, 16U);
    }
    else
    {
        OLED_ShowStringEx(0, (int16_t)(GUI_TITLE_HEIGHT + 32), "确定=>菜单", OLED_FONT_8X16);
        OLED_ReverseArea(0, (int16_t)(GUI_TITLE_HEIGHT + 32), OLED_WIDTH, 16U);
    }
}

/**
  * @brief  主界面按键：只认 ENTER
  * @param  key 按键语义
  * @retval 1 已处理
  * @note   压栈进主菜单，这样在主菜单按 MODE 能退回主界面。
  */
static uint8_t PageHome_Key(GUI_Key_T key)
{
    if (key != GUI_KEY_ENTER)
    {
        return 0U;
    }

    GUI_Goto(GUI_PAGE_MAIN, 0U);

    return 1U;
}

/* ---------------- 蜂鸣器开关 ---------------- */

static uint8_t s_BeepTouched = 0U;  /* 1 = 本次进页改过，提示还没落 Flash */

/**
  * @brief  进入蜂鸣器开关页
  * @param  arg 未用
  * @retval 无
  */
static void PageBeep_Enter(uint16_t arg)
{
    (void)arg;
    s_BeepTouched = 0U;
}

/**
  * @brief  绘制蜂鸣器开关页
  * @retval 无
  * @note   开关本身就是参数区的 beepEnable，这里改的是 Param_Working()，
  *         断电保存要走"参数存储"页的 Param_Save()，所以第三行要提示。
  */
static void PageBeep_Draw(void)
{
    uint8_t on = Param_Get()->beepEnable;

    GUI_DrawTitle("蜂鸣器", (on != 0U) ? "开" : "关");

    OLED_ShowStringEx(6, (int16_t)GUI_TITLE_HEIGHT,
                      (on != 0U) ? "当前 开" : "当前 关", OLED_FONT_8X16);

    OLED_ShowStringEx(6, (int16_t)(GUI_TITLE_HEIGHT + GUI_ROW_HEIGHT), "确定=>切换",
                      OLED_FONT_8X16);

    OLED_ShowStringEx(6, (int16_t)(GUI_TITLE_HEIGHT + 2U * GUI_ROW_HEIGHT),
                      (s_BeepTouched != 0U) ? "已切换 需保存" : "存于参数区",
                      OLED_FONT_8X16);
}

/**
  * @brief  蜂鸣器开关页按键：ENTER 翻转
  * @param  key 按键语义
  * @retval 1 已处理
  * @note   改完立刻 Param_Apply()，这样"关"的那一刻就不再响；
  *         打开时会由 GUI 的按键反馈音给一声确认。
  */
static uint8_t PageBeep_Key(GUI_Key_T key)
{
    Param_T *p;

    switch (key)
    {
        case GUI_KEY_ENTER:
            p = Param_Working();
            p->beepEnable = (uint8_t)((p->beepEnable != 0U) ? 0U : 1U);
            Param_Apply();
            s_BeepTouched = 1U;
            return 1U;

        case GUI_KEY_BACK:
            GUI_Back();
            return 1U;

        default:
            return 0U;
    }
}

/* ---------------- 状态监视 ---------------- */

/*
 * 三个状态页组成的环，UP/DOWN 在环上横切。
 * 横切走 GUI_Replace()，不压栈，否则来回切几次就把栈撑满了。
 */
static const uint16_t s_StatusRing[3] =
{
    (uint16_t)GUI_PAGE_STATUS_IMU,
    (uint16_t)GUI_PAGE_STATUS_DIST,
    (uint16_t)GUI_PAGE_STATUS_CHASSIS
};

/**
  * @brief  状态监视三页共用的按键处理
  * @param  page 当前页
  * @param  key  按键语义
  * @retval 1 已处理
  */
static uint8_t PageStatus_Key(uint16_t page, GUI_Key_T key)
{
    uint8_t i;
    uint8_t idx = 0U;

    for (i = 0U; i < 3U; i++)
    {
        if (s_StatusRing[i] == page)
        {
            idx = i;
            break;
        }
    }

    switch (key)
    {
        case GUI_KEY_UP:
            GUI_Replace(s_StatusRing[(uint8_t)((idx + 2U) % 3U)], 0U);
            return 1U;

        case GUI_KEY_DOWN:
            GUI_Replace(s_StatusRing[(uint8_t)((idx + 1U) % 3U)], 0U);
            return 1U;

        case GUI_KEY_BACK:
            GUI_Back();
            return 1U;

        default:
            return 0U;
    }
}

/**
  * @brief  姿态页按键
  * @param  key 按键语义
  * @retval 1 已处理
  */
static uint8_t PageStatusImu_Key(GUI_Key_T key)
{
    return PageStatus_Key((uint16_t)GUI_PAGE_STATUS_IMU, key);
}

/**
  * @brief  测距页按键
  * @param  key 按键语义
  * @retval 1 已处理
  */
static uint8_t PageStatusDist_Key(GUI_Key_T key)
{
    return PageStatus_Key((uint16_t)GUI_PAGE_STATUS_DIST, key);
}

/**
  * @brief  底盘页按键
  * @param  key 按键语义
  * @retval 1 已处理
  */
static uint8_t PageStatusChassis_Key(GUI_Key_T key)
{
    return PageStatus_Key((uint16_t)GUI_PAGE_STATUS_CHASSIS, key);
}

/**
  * @brief  姿态页：标题栏兼顾系统状态，三行显示 Roll/Pitch/Yaw
  * @retval 无
  * @note   急停锁存时标题优先给警示，这件事比姿态角重要。
  */
static void PageStatusImu_Draw(void)
{
    const AttitudeAngle_T *att = Attitude_GetAngle();
    AttitudeStatus_T       status = Attitude_GetStatus();
    char                   info[16];

    if (Safety_IsEstopped() != 0U)
    {
        (void)snprintf(info, sizeof(info), "急停");
    }
    else if (status == ATTITUDE_STATUS_NO_IMU)
    {
        (void)snprintf(info, sizeof(info), "无IMU");
    }
    else if (status == ATTITUDE_STATUS_CALIBRATING)
    {
        (void)snprintf(info, sizeof(info), "校准%2d%%",
                       (int)(Attitude_GetCalibProgress() * 100.0f + 0.5f));
    }
    else
    {
        (void)snprintf(info, sizeof(info), "%s",
                       (Attitude_GetMode() == ATTITUDE_MODE_9AXIS) ? "9轴" : "6轴");
    }

    GUI_DrawTitle("姿态", info);

    GUI_ShowAngleRow(0U, 'R', att->roll);
    GUI_ShowAngleRow(1U, 'P', att->pitch);
    GUI_ShowAngleRow(2U, 'Y', att->yaw);
}

/**
  * @brief  测距页：前后两路超声波
  * @retval 无
  */
static void PageStatusDist_Draw(void)
{
    float front = Ultrasonic_GetDistanceCm(ULTRASONIC_FRONT);
    float back  = Ultrasonic_GetDistanceCm(ULTRASONIC_BACK);
    char  buf[12];

    GUI_DrawTitle("测距", "超声");

    if (front > 0.0f)
    {
        GUI_FmtFloat(buf, sizeof(buf), front, 0U);
        OLED_Printf(6, (int16_t)GUI_TITLE_HEIGHT, OLED_FONT_8X16, "前 %s cm", buf);
    }
    else
    {
        OLED_ShowStringEx(6, (int16_t)GUI_TITLE_HEIGHT, "前 --", OLED_FONT_8X16);
    }

    if (back > 0.0f)
    {
        GUI_FmtFloat(buf, sizeof(buf), back, 0U);
        OLED_Printf(6, (int16_t)(GUI_TITLE_HEIGHT + GUI_ROW_HEIGHT), OLED_FONT_8X16,
                    "后 %s cm", buf);
    }
    else
    {
        OLED_ShowStringEx(6, (int16_t)(GUI_TITLE_HEIGHT + GUI_ROW_HEIGHT), "后 --",
                          OLED_FONT_8X16);
    }

    OLED_ShowStringEx(6, (int16_t)(GUI_TITLE_HEIGHT + 2U * GUI_ROW_HEIGHT),
                      (Chassis_IsCalibrated() != 0U) ? "里程已标定" : "里程未标定",
                      OLED_FONT_8X16);
}

/**
  * @brief  底盘页：线速度、角速度、累计里程
  * @retval 无
  */
static void PageStatusChassis_Draw(void)
{
    const ChassisState_T *st = Chassis_GetState();
    char                  buf[16];

    GUI_DrawTitle("底盘", (Chassis_IsActive() != 0U) ? "运行" : "静止");

    GUI_FmtFloat(buf, sizeof(buf), st->linearMps, 3U);
    OLED_Printf(6, (int16_t)GUI_TITLE_HEIGHT, OLED_FONT_8X16, "v %s m/s", buf);

    GUI_FmtFloat(buf, sizeof(buf), st->angularRps, 3U);
    OLED_Printf(6, (int16_t)(GUI_TITLE_HEIGHT + GUI_ROW_HEIGHT), OLED_FONT_8X16, "w %s r/s", buf);

    GUI_FmtFloat(buf, sizeof(buf), st->distanceM, 2U);
    OLED_Printf(6, (int16_t)(GUI_TITLE_HEIGHT + 2U * GUI_ROW_HEIGHT), OLED_FONT_8X16,
                "s %s m", buf);
}

/* ---------------- 参数编辑页 ---------------- */

/**
  * @brief  进入编辑页：记下参数描述，把当前值换算成第几档
  * @param  arg 参数表下标
  * @retval 无
  * @note   内部用"第几档"而不是浮点值累加，避免连按 100 次 0.1 之后
  *         出现 9.999999 这种显示。
  */
static void PageParamEdit_Enter(uint16_t arg)
{
    if (arg >= (uint16_t)GP_COUNT)
    {
        s_EditDef = NULL;
        return;
    }

    s_EditDef   = &s_ParamDefs[arg];
    s_EditSaved = 0U;

    s_EditIdx = (int32_t)((Param_ReadDisp(s_EditDef) - s_EditDef->min) / s_EditDef->step + 0.5f);

    if (s_EditIdx < 0)
    {
        s_EditIdx = 0;
    }
}

/**
  * @brief  绘制编辑页：参数名、当前值、允许范围、操作提示
  * @retval 无
  */
static void PageParamEdit_Draw(void)
{
    char  buf[24];
    char  num[16];
    float val;

    if (s_EditDef == NULL)
    {
        GUI_DrawTitle("参数", NULL);
        return;
    }

    val = s_EditDef->min + (float)s_EditIdx * s_EditDef->step;

    /* 参数名最长 "编码器极性 A" 有 96 像素，再加右侧信息就溢出 128 了 */
    GUI_DrawTitle(s_EditDef->name, NULL);

    GUI_FmtFloat(num, sizeof(num), val, s_EditDef->decimals);
    OLED_Printf(6, (int16_t)GUI_TITLE_HEIGHT, OLED_FONT_8X16, "值 %s", num);

    /* 第二行给范围，避免调到头之后不知道为什么按不动 */
    (void)snprintf(buf, sizeof(buf), "范围 %d~%d", (int)s_EditDef->min, (int)s_EditDef->max);
    OLED_ShowStringEx(6, (int16_t)(GUI_TITLE_HEIGHT + GUI_ROW_HEIGHT), buf, OLED_FONT_8X16);

    OLED_ShowStringEx(6, (int16_t)(GUI_TITLE_HEIGHT + 2U * GUI_ROW_HEIGHT),
                      (s_EditSaved != 0U) ? "已写入" : "确定=>写入", OLED_FONT_8X16);
}

/**
  * @brief  编辑页按键：上下调值、ENTER 写入、MODE 放弃
  * @param  key 按键语义
  * @retval 1 已处理
  * @note   写入后停在原页，用户可以接着调；要退出按 MODE。
  *         前照灯亮度要单独下发给驱动，Param_Apply() 不管这一项。
  *         写 Param_Working() 只改内存，落 Flash 得去"参数存储"页。
  */
static uint8_t PageParamEdit_Key(GUI_Key_T key)
{
    int32_t maxIdx;

    if (s_EditDef == NULL)
    {
        GUI_Back();
        return 1U;
    }

    maxIdx = (int32_t)((s_EditDef->max - s_EditDef->min) / s_EditDef->step + 0.5f);

    switch (key)
    {
        case GUI_KEY_UP:
            if (s_EditIdx < maxIdx)
            {
                s_EditIdx++;
            }
            s_EditSaved = 0U;
            return 1U;

        case GUI_KEY_DOWN:
            if (s_EditIdx > 0)
            {
                s_EditIdx--;
            }
            s_EditSaved = 0U;
            return 1U;

        case GUI_KEY_ENTER:
            Param_WriteDisp(s_EditDef, s_EditDef->min + (float)s_EditIdx * s_EditDef->step);
            /* Param_Apply() 内部已经把前照灯亮度、尾灯模式/亮度/颜色一起下发 */
            Param_Apply();
            s_EditSaved = 1U;
            return 1U;

        case GUI_KEY_BACK:
            GUI_Back();
            return 1U;

        default:
            return 0U;
    }
}

/* ---------------- 标定：陀螺零偏 ---------------- */

/**
  * @brief  进入陀螺零偏校准
  * @param  arg 未用
  * @retval 无
  * @note   Attitude_Reset() 会把状态打到 CALIBRATING 并重新采样 80 拍，
  *         期间车必须静止，动了就重来。
  */
static void PageCalibImu_Enter(uint16_t arg)
{
    (void)arg;
    Attitude_Reset();
}

/**
  * @brief  绘制陀螺零偏校准页
  * @retval 无
  */
static void PageCalibImu_Draw(void)
{
    AttitudeStatus_T status = Attitude_GetStatus();
    char             buf[20];
    char             num[12];
    uint8_t          pct;

    GUI_DrawTitle("陀螺零偏", "IMU");

    if (status == ATTITUDE_STATUS_NO_IMU)
    {
        OLED_ShowStringEx(6, (int16_t)GUI_TITLE_HEIGHT, "IMU 未找到", OLED_FONT_8X16);
        OLED_ShowStringEx(6, (int16_t)(GUI_TITLE_HEIGHT + GUI_ROW_HEIGHT), "检查 I2C", OLED_FONT_8X16);
        OLED_ShowStringEx(6, (int16_t)(GUI_TITLE_HEIGHT + 2U * GUI_ROW_HEIGHT), "MODE 返回",
                          OLED_FONT_8X16);
        return;
    }

    if (status == ATTITUDE_STATUS_CALIBRATING)
    {
        pct = (uint8_t)(Attitude_GetCalibProgress() * 100.0f + 0.5f);

        OLED_ShowStringEx(6, (int16_t)GUI_TITLE_HEIGHT, "保持静止", OLED_FONT_8X16);

        GUI_DrawBar(6, (int16_t)(GUI_TITLE_HEIGHT + GUI_ROW_HEIGHT), 80U, 14U, pct);
        OLED_Printf(92, (int16_t)(GUI_TITLE_HEIGHT + GUI_ROW_HEIGHT), OLED_FONT_8X16,
                    "%3d%%", (int)pct);

        OLED_ShowStringEx(6, (int16_t)(GUI_TITLE_HEIGHT + 2U * GUI_ROW_HEIGHT), "采样中",
                          OLED_FONT_8X16);
        return;
    }

    /* 校准完成：给出三轴零偏，单位度每秒 */
    OLED_ShowStringEx(6, (int16_t)GUI_TITLE_HEIGHT, "校准完成", OLED_FONT_8X16);

    GUI_FmtFloat(num, sizeof(num), Attitude_GetGyroBias(0U), 2U);
    (void)snprintf(buf, sizeof(buf), "gx %s", num);
    OLED_ShowStringEx(6, (int16_t)(GUI_TITLE_HEIGHT + GUI_ROW_HEIGHT), buf, OLED_FONT_8X16);

    GUI_FmtFloat(num, sizeof(num), Attitude_GetGyroBias(1U), 2U);
    (void)snprintf(buf, sizeof(buf), "gy %s", num);
    OLED_ShowStringEx(6, (int16_t)(GUI_TITLE_HEIGHT + 2U * GUI_ROW_HEIGHT), buf, OLED_FONT_8X16);
}

/**
  * @brief  陀螺零偏页按键：ENTER 重新校准，MODE 返回
  * @param  key 按键语义
  * @retval 1 已处理
  */
static uint8_t PageCalibImu_Key(GUI_Key_T key)
{
    switch (key)
    {
        case GUI_KEY_ENTER:
            Attitude_Reset();
            return 1U;

        case GUI_KEY_BACK:
            GUI_Back();
            return 1U;

        default:
            return 0U;
    }
}

/* ---------------- 标定：底盘速度环 ---------------- */

/**
  * @brief  启动底盘速度环标定
  * @param  arg 未用
  * @retval 无
  * @note   三步顺序不能变：先关遥控独占底盘（遥控接管时 CalibStart 直接返回 1），
  *         再停车（车在跑也返回 1），最后启动。
  */
static void PageCalibChassis_Enter(uint16_t arg)
{
    (void)arg;

    AppPad_Disable();

    if (Chassis_IsActive() != 0U)
    {
        Chassis_Stop();
    }

    s_ChassisCalRet = Chassis_CalibStart(0U);
}

/**
  * @brief  离开页面时兜底中止标定
  * @retval 无
  * @note   长按 MODE 直接回主菜单也要走这里，不能让标定在后台继续转轮子。
  */
static void PageCalibChassis_Leave(void)
{
    if (Chassis_IsCalibrating() != 0U)
    {
        Chassis_CalibAbort();
    }
}

/**
  * @brief  绘制底盘标定页
  * @retval 无
  */
static void PageCalibChassis_Draw(void)
{
    char num[16];

    GUI_DrawTitle("底盘标定", NULL);

    if (s_ChassisCalRet != 0U)
    {
        OLED_ShowStringEx(6, (int16_t)GUI_TITLE_HEIGHT, "启动失败", OLED_FONT_8X16);

        if (s_ChassisCalRet == 1U)
        {
            OLED_ShowStringEx(6, (int16_t)(GUI_TITLE_HEIGHT + GUI_ROW_HEIGHT), "车还在运行",
                              OLED_FONT_8X16);
        }
        else if (s_ChassisCalRet == 2U)
        {
            OLED_ShowStringEx(6, (int16_t)(GUI_TITLE_HEIGHT + GUI_ROW_HEIGHT), "安全闸未开",
                              OLED_FONT_8X16);
        }
        else
        {
            OLED_ShowStringEx(6, (int16_t)(GUI_TITLE_HEIGHT + GUI_ROW_HEIGHT), "已在标定中",
                              OLED_FONT_8X16);
        }

        OLED_ShowStringEx(6, (int16_t)(GUI_TITLE_HEIGHT + 2U * GUI_ROW_HEIGHT), "MODE 返回",
                          OLED_FONT_8X16);
        return;
    }

    if (Chassis_IsCalibrating() != 0U)
    {
        OLED_ShowStringEx(6, (int16_t)GUI_TITLE_HEIGHT, "车轮必须架空", OLED_FONT_8X16);
        OLED_ShowStringEx(6, (int16_t)(GUI_TITLE_HEIGHT + GUI_ROW_HEIGHT), "标定中",
                          OLED_FONT_8X16);
        OLED_ShowStringEx(6, (int16_t)(GUI_TITLE_HEIGHT + 2U * GUI_ROW_HEIGHT), "MODE 中止",
                          OLED_FONT_8X16);
        return;
    }

    /* 已经跑完：直接给出新的每米计数，省得上位机翻串口日志 */
    GUI_FmtFloat(num, sizeof(num), Chassis_GetCountsPerMeter(), 0U);
    OLED_ShowStringEx(6, (int16_t)GUI_TITLE_HEIGHT, "标定结束", OLED_FONT_8X16);
    OLED_Printf(6, (int16_t)(GUI_TITLE_HEIGHT + GUI_ROW_HEIGHT), OLED_FONT_8X16,
                "每米 %s", num);
    OLED_ShowStringEx(6, (int16_t)(GUI_TITLE_HEIGHT + 2U * GUI_ROW_HEIGHT), "MODE 返回",
                      OLED_FONT_8X16);
}

/**
  * @brief  底盘标定页按键：ENTER 重新开始，MODE 中止并返回
  * @param  key 按键语义
  * @retval 1 已处理
  */
static uint8_t PageCalibChassis_Key(GUI_Key_T key)
{
    switch (key)
    {
        case GUI_KEY_ENTER:
            if (Chassis_IsCalibrating() != 0U)
            {
                Chassis_CalibAbort();
            }

            if (Chassis_IsActive() != 0U)
            {
                Chassis_Stop();
            }

            s_ChassisCalRet = Chassis_CalibStart(0U);
            return 1U;

        case GUI_KEY_BACK:
            /* 中止由 leave 回调负责，GUI_Back() 会走到它，不要在这里重复调一次 */
            GUI_Back();
            return 1U;

        default:
            return 0U;
    }
}

/* ---------------- 标定：磁力计 ---------------- */

/**
  * @brief  进入磁力计页时探一次总线
  * @param  arg 未用
  * @retval 无
  * @note   完整标定要求把车水平转满两整圈，那套采集状态机在 `att magcal` 命令里，
  *         菜单这边只做状态呈现和连通性探测，避免两处各写一套、结果互相覆盖。
  */
static void PageCalibMag_Enter(uint16_t arg)
{
    (void)arg;
    (void)Attitude_ProbeMag();
}

/**
  * @brief  绘制磁力计状态页
  * @retval 无
  */
static void PageCalibMag_Draw(void)
{
    const Param_T *p = Param_Get();
    char           bx[12];
    char           by[12];
    char           bz[12];
    char           buf[24];

    GUI_DrawTitle("磁力计", "AK09916");

    if (Attitude_IsMagUsable() == 0U)
    {
        OLED_ShowStringEx(6, (int16_t)GUI_TITLE_HEIGHT, "未找到", OLED_FONT_8X16);
        OLED_ShowStringEx(6, (int16_t)(GUI_TITLE_HEIGHT + GUI_ROW_HEIGHT), "查 Bank0 旁路",
                          OLED_FONT_8X16);
        OLED_ShowStringEx(6, (int16_t)(GUI_TITLE_HEIGHT + 2U * GUI_ROW_HEIGHT), "命令 att 9",
                          OLED_FONT_8X16);
        return;
    }

    OLED_ShowStringEx(6, (int16_t)GUI_TITLE_HEIGHT,
                      (p->magCalValid != 0U) ? "标定有效" : "尚未标定", OLED_FONT_8X16);

    GUI_FmtFloat(bx, sizeof(bx), p->magOffset[0], 1U);
    GUI_FmtFloat(by, sizeof(by), p->magOffset[1], 1U);
    (void)snprintf(buf, sizeof(buf), "X%s Y%s", bx, by);
    OLED_ShowStringEx(6, (int16_t)(GUI_TITLE_HEIGHT + GUI_ROW_HEIGHT), buf, OLED_FONT_8X16);

    GUI_FmtFloat(bz, sizeof(bz), p->magOffset[2], 1U);
    (void)snprintf(buf, sizeof(buf), "Z%s", bz);
    OLED_ShowStringEx(6, (int16_t)(GUI_TITLE_HEIGHT + 2U * GUI_ROW_HEIGHT), buf, OLED_FONT_8X16);
}

/* ---------------- 机械臂：x/z 坐标 ---------------- */

/*
 * 交互说明：
 *   菜单里有「X 坐标」「Z 坐标」两项，进的是同一个页面，arg 决定先编辑哪个轴；
 *   上下键改 10mm，ENTER 才真正下发（连按上下键不会每一格都往总线灌指令）；
 *   要改另一个轴，MODE 返回后选另一项即可 —— 页面上两行数值都看得见，不用来回切。
 *
 * 可达性每次都现算：Arm_Check() 只做数学不做动作，128 像素的屏上直接告诉你能不能到，
 * 免得上位机发一个够不到的坐标，然后对着不动的机械臂猜原因。
 */

static const char *const s_ArmAxisName[2] = { "X", "Z" };

/**
  * @brief  进入 x/z 页
  * @param  arg 0=先编辑 X，1=先编辑 Z
  * @retval 无
  */
static void PageArmXZ_Enter(uint16_t arg)
{
    float x;
    float z;

    s_ArmField = (arg < 2U) ? (uint8_t)arg : 0U;
    s_ArmMoved = 0U;

    /* 用上一次成功的位姿做初值；上电刚回中时是 (0, 580)，x 太小不可达，
       那种情况保留编译期给的默认值 (200, 250)，别让人一进来就看到"x 太小" */
    Arm_GetPose(&x, &z, NULL);
    if (x >= ARM_X_MIN_MM)
    {
        s_ArmX = x;
        s_ArmZ = z;
    }

    s_ArmStatus = Arm_Check(s_ArmX, s_ArmZ, NULL);
}

/**
  * @brief  绘制 x/z 页
  * @retval 无
  */
static void PageArmXZ_Draw(void)
{
    char num[12];

    GUI_DrawTitle("机械臂 XZ", s_ArmAxisName[s_ArmField]);

    GUI_FmtFloat(num, sizeof(num), s_ArmX, 0U);
    OLED_Printf(6, (int16_t)GUI_TITLE_HEIGHT, OLED_FONT_8X16, "X %smm", num);
    if (s_ArmField == 0U)
    {
        OLED_ReverseArea(0, (int16_t)GUI_TITLE_HEIGHT, OLED_WIDTH, 16U);
    }

    GUI_FmtFloat(num, sizeof(num), s_ArmZ, 0U);
    OLED_Printf(6, (int16_t)(GUI_TITLE_HEIGHT + GUI_ROW_HEIGHT), OLED_FONT_8X16,
                "Z %smm", num);
    if (s_ArmField == 1U)
    {
        OLED_ReverseArea(0, (int16_t)(GUI_TITLE_HEIGHT + GUI_ROW_HEIGHT), OLED_WIDTH, 16U);
    }

    /* 第三行：动过就报"已移动"，否则可达显示操作提示、不可达直接说原因。
       状态文本都控制在 4 个汉字以内，加上前面这行放得下 128 像素 */
    if (s_ArmMoved != 0U)
    {
        OLED_ShowStringEx(6, (int16_t)(GUI_TITLE_HEIGHT + 2U * GUI_ROW_HEIGHT),
                          "已移动", OLED_FONT_8X16);
    }
    else if (s_ArmStatus != ARM_OK)
    {
        OLED_ShowStringEx(6, (int16_t)(GUI_TITLE_HEIGHT + 2U * GUI_ROW_HEIGHT),
                          Arm_StatusText(s_ArmStatus), OLED_FONT_8X16);
    }
    else
    {
        OLED_ShowStringEx(6, (int16_t)(GUI_TITLE_HEIGHT + 2U * GUI_ROW_HEIGHT),
                          "确定=>移动", OLED_FONT_8X16);
    }
}

/**
  * @brief  x/z 页按键：上下调坐标，ENTER 下发
  * @param  key 按键语义
  * @retval 1 已处理
  */
static uint8_t PageArmXZ_Key(GUI_Key_T key)
{
    float lo = (s_ArmField == 0U) ? ARM_X_MIN_MM : ARM_Z_MIN_MM;
    float hi = (s_ArmField == 0U) ? ARM_X_MAX_MM : ARM_Z_MAX_MM;
    float value = (s_ArmField == 0U) ? s_ArmX : s_ArmZ;

    switch (key)
    {
        case GUI_KEY_UP:
        case GUI_KEY_DOWN:
            value += (key == GUI_KEY_UP) ? GUI_ARM_STEP_MM : -GUI_ARM_STEP_MM;
            if (value > hi)
            {
                value = hi;
            }
            if (value < lo)
            {
                value = lo;
            }

            if (s_ArmField == 0U)
            {
                s_ArmX = value;
            }
            else
            {
                s_ArmZ = value;
            }

            s_ArmMoved  = 0U;
            s_ArmStatus = Arm_Check(s_ArmX, s_ArmZ, NULL);
            return 1U;

        case GUI_KEY_ENTER:
            s_ArmStatus = Arm_MoveTo(s_ArmX, s_ArmZ);
            s_ArmMoved  = (s_ArmStatus == ARM_OK) ? 1U : 0U;
            return 1U;

        case GUI_KEY_BACK:
            GUI_Back();
            return 1U;

        default:
            return 0U;
    }
}

/* ---------------- 机械臂：爪子 ---------------- */

/**
  * @brief  进入爪子页
  * @param  arg 未用
  * @retval 无
  * @note   上电回中把爪子停在 1500 us，对应 50%，作为初值。
  */
static void PageArmGripper_Enter(uint16_t arg)
{
    (void)arg;
    s_GripperApplied = 0U;
}

/**
  * @brief  绘制爪子页
  * @retval 无
  */
static void PageArmGripper_Draw(void)
{
    GUI_DrawTitle("爪子", "开合");

    GUI_DrawBar(6, (int16_t)GUI_TITLE_HEIGHT, 100U, 14U, s_GripperPct);

    OLED_Printf(6, (int16_t)(GUI_TITLE_HEIGHT + GUI_ROW_HEIGHT), OLED_FONT_8X16,
                "开合 %d%%", (int)s_GripperPct);

    OLED_ShowStringEx(6, (int16_t)(GUI_TITLE_HEIGHT + 2U * GUI_ROW_HEIGHT),
                      (s_GripperApplied != 0U) ? "已下发" : "确定=>下发", OLED_FONT_8X16);
}

/**
  * @brief  爪子页按键：上下调百分比，ENTER 下发
  * @param  key 按键语义
  * @retval 1 已处理
  * @note   上限由 SERVO_GRIPPER_PERCENT_MAX 决定，超过 75% 顶到机械限位只会堵转。
  */
static uint8_t PageArmGripper_Key(GUI_Key_T key)
{
    switch (key)
    {
        case GUI_KEY_UP:
            if ((uint16_t)s_GripperPct + GUI_GRIPPER_STEP <= (uint16_t)SERVO_GRIPPER_PERCENT_MAX)
            {
                s_GripperPct = (uint8_t)(s_GripperPct + GUI_GRIPPER_STEP);
            }
            else
            {
                s_GripperPct = (uint8_t)SERVO_GRIPPER_PERCENT_MAX;
            }
            s_GripperApplied = 0U;
            return 1U;

        case GUI_KEY_DOWN:
            if (s_GripperPct >= (uint8_t)(GUI_GRIPPER_STEP + SERVO_GRIPPER_PERCENT_MIN))
            {
                s_GripperPct = (uint8_t)(s_GripperPct - GUI_GRIPPER_STEP);
            }
            else
            {
                s_GripperPct = (uint8_t)SERVO_GRIPPER_PERCENT_MIN;
            }
            s_GripperApplied = 0U;
            return 1U;

        case GUI_KEY_ENTER:
            Servo_SetGripper(s_GripperPct, GUI_ARM_MOVE_MS);
            s_GripperApplied = 1U;
            return 1U;

        case GUI_KEY_BACK:
            GUI_Back();
            return 1U;

        default:
            return 0U;
    }
}

/* ---------------- 机械臂：爪子旋转 ---------------- */

/*
 * 交互说明：
 *   腕关节（ID4）既是逆解里的姿态自由度 s4，也是"夹爪朝哪"的唯一控制量。
 *   Arm_Plan() 只会按 s_AlphaPrefer 那九档自动挑一个能解且自然的姿态，
 *   用户没法指定朝向，所以这里把这一维单独开放出来：
 *   上下键改 5 度，ENTER 才下发，范围与 ARM_TH3_MIN/MAX、`arm spin` 完全一致。
 *
 *   副作用要提前知道：肩肘不动只转腕，爪尖挂在 L3 末端会沿弧线平移，
 *   所以返回 XZ 页时坐标会按正解重算（PageArmXZ_Enter 里就是这么做的），
 *   这和串口 `arm spin` 的行为一致，不是记录错了。
 */

/**
  * @brief  进入爪子旋转页
  * @param  arg 未用
  * @retval 无
  * @note   初值取当前腕角，而不是 0 —— 逆解刚摆好的姿态不该被这一页抹掉。
  *         取整是为了让屏幕上的度数与真正下发的度数一致（IK 会给小数）。
  */
static void PageArmSpin_Enter(uint16_t arg)
{
    float s2;
    float s3;
    float s4;

    (void)arg;

    s_SpinApplied = 0U;

    Arm_GetAngles(&s2, &s3, &s4);
    s_SpinDeg = (s4 >= 0.0f) ? (float)(int32_t)(s4 + 0.5f)
                             : (float)(int32_t)(s4 - 0.5f);
}

/**
  * @brief  绘制爪子旋转页
  * @retval 无
  */
static void PageArmSpin_Draw(void)
{
    char num[12];
    uint8_t percent;

    GUI_DrawTitle("机械臂", "爪子旋转");

    /* 进度条把 -90~90 映射到 0~100，中点 50% 就是腕关节居中 */
    percent = (uint8_t)(((s_SpinDeg - ARM_TH3_MIN) * 100.0f /
                         (ARM_TH3_MAX - ARM_TH3_MIN)) + 0.5f);
    GUI_DrawBar(6, (int16_t)GUI_TITLE_HEIGHT, 100U, 14U, percent);

    GUI_FmtFloat(num, sizeof(num), s_SpinDeg, 0U);
    OLED_Printf(6, (int16_t)(GUI_TITLE_HEIGHT + GUI_ROW_HEIGHT), OLED_FONT_8X16,
                "旋转 %s 度", num);

    OLED_ShowStringEx(6, (int16_t)(GUI_TITLE_HEIGHT + 2U * GUI_ROW_HEIGHT),
                      (s_SpinApplied != 0U) ? "已下发" : "确定=>下发", OLED_FONT_8X16);
}

/**
  * @brief  爪子旋转页按键：上下调角度，ENTER 下发
  * @param  key 按键语义
  * @retval 1 已处理
  * @note   限幅用 ARM_TH3_MIN/MAX，和 Arm_SetWrist() 的判据同一个来源，
  *         不会出现"界面允许但驱动拒收"的角落值。
  */
static uint8_t PageArmSpin_Key(GUI_Key_T key)
{
    switch (key)
    {
        case GUI_KEY_UP:
            s_SpinDeg += GUI_ARM_SPIN_STEP;
            if (s_SpinDeg > ARM_TH3_MAX)
            {
                s_SpinDeg = ARM_TH3_MAX;
            }
            s_SpinApplied = 0U;
            return 1U;

        case GUI_KEY_DOWN:
            s_SpinDeg -= GUI_ARM_SPIN_STEP;
            if (s_SpinDeg < ARM_TH3_MIN)
            {
                s_SpinDeg = ARM_TH3_MIN;
            }
            s_SpinApplied = 0U;
            return 1U;

        case GUI_KEY_ENTER:
            s_SpinApplied = (Arm_SetWrist(s_SpinDeg) == ARM_OK) ? 1U : 0U;
            return 1U;

        case GUI_KEY_BACK:
            GUI_Back();
            return 1U;

        default:
            return 0U;
    }
}

/* ---------------- 机械臂：回中结果页 ---------------- */

/**
  * @brief  执行"全部回中"
  * @param  arg 未用
  * @retval 无
  * @note   回中是安全动作（广播 ID 发 1500 us，四关节归零），不需要二次确认；
  *         卸力才需要，那个走 GUI_PAGE_CONFIRM。
  */
static void PageArmAction_Enter(uint16_t arg)
{
    (void)arg;

    /* Arm_Home() 内部广播 1500us 回中，并把 x/z 记录复位到 (0, 580) */
    Arm_Home();

    s_GripperPct = 50U;
}

/**
  * @brief  绘制回中结果页
  * @retval 无
  */
static void PageArmAction_Draw(void)
{
    GUI_DrawTitle("机械臂", "回中");

    OLED_ShowStringEx(6, (int16_t)GUI_TITLE_HEIGHT, "全部回中", OLED_FONT_8X16);
    OLED_ShowStringEx(6, (int16_t)(GUI_TITLE_HEIGHT + GUI_ROW_HEIGHT), "已下发", OLED_FONT_8X16);
    OLED_ShowStringEx(6, (int16_t)(GUI_TITLE_HEIGHT + 2U * GUI_ROW_HEIGHT), "MODE 返回",
                      OLED_FONT_8X16);
}

/**
  * @brief  回中结果页按键：任意键返回
  * @param  key 按键语义
  * @retval 1 已处理
  */
static uint8_t PageArmAction_Key(GUI_Key_T key)
{
    if (key == GUI_KEY_NONE)
    {
        return 0U;
    }

    GUI_Back();

    return 1U;
}

/* ---------------- 通用确认页 ---------------- */

/**
  * @brief  执行确认过的动作
  * @param  act 动作编号
  * @retval 无
  * @note   卸力只发 #255PDST!，舵机一掉力机械臂就自由下落，这是唯一需要
  *         二次确认的机械动作。恢复默认只改 RAM，还要去"参数存储"页保存。
  */
static void GUI_RunAction(uint8_t act)
{
    switch (act)
    {
        case (uint8_t)GUI_ACT_ARM_RELAX:
            Servo_StopAll();
            break;

        case (uint8_t)GUI_ACT_PARAM_RESET:
            Param_ResetDefaults();
            Param_Apply();   /* 灯光也在这里归位：前照灯 0%、尾灯 0% 亮度 */
            break;

        default:
            break;
    }
}

/**
  * @brief  进入确认页
  * @param  arg 动作编号
  * @retval 无
  */
static void PageConfirm_Enter(uint16_t arg)
{
    s_ConfirmAction = (uint8_t)arg;
    s_ConfirmDone   = 0U;
}

/**
  * @brief  绘制确认页
  * @retval 无
  * @note   执行完之后页面原地变成"完成"提示，按 MODE 返回，
  *         省得为了显示一句结果再开一个页面。
  */
static void PageConfirm_Draw(void)
{
    const char *text = "操作";
    const char *sub  = "";

    if (s_ConfirmAction == (uint8_t)GUI_ACT_ARM_RELAX)
    {
        text = "卸力后手臂掉落";
        sub  = "舵机失去力矩";
    }
    else if (s_ConfirmAction == (uint8_t)GUI_ACT_PARAM_RESET)
    {
        text = "恢复参数默认值";
        sub  = "只改内存";
    }

    if (s_ConfirmDone != 0U)
    {
        GUI_DrawTitle("完成", NULL);
        OLED_ShowStringEx(6, (int16_t)GUI_TITLE_HEIGHT, "已执行", OLED_FONT_8X16);
        OLED_ShowStringEx(6, (int16_t)(GUI_TITLE_HEIGHT + 2U * GUI_ROW_HEIGHT), "MODE 返回",
                          OLED_FONT_8X16);
        return;
    }

    GUI_DrawTitle("确认", "危险");

    OLED_ShowStringEx(6, (int16_t)GUI_TITLE_HEIGHT, text, OLED_FONT_8X16);

    if (sub[0] != '\0')
    {
        OLED_ShowStringEx(6, (int16_t)(GUI_TITLE_HEIGHT + GUI_ROW_HEIGHT), sub, OLED_FONT_8X16);
    }

    OLED_ShowStringEx(6, (int16_t)(GUI_TITLE_HEIGHT + 2U * GUI_ROW_HEIGHT), "确定=>执行",
                      OLED_FONT_8X16);
}

/**
  * @brief  确认页按键
  * @param  key 按键语义
  * @retval 1 已处理
  */
static uint8_t PageConfirm_Key(GUI_Key_T key)
{
    if (s_ConfirmDone != 0U)
    {
        if (key == GUI_KEY_NONE)
        {
            return 0U;
        }

        GUI_Back();
        return 1U;
    }

    switch (key)
    {
        case GUI_KEY_ENTER:
            GUI_RunAction(s_ConfirmAction);
            s_ConfirmDone = 1U;
            return 1U;

        case GUI_KEY_BACK:
            GUI_Back();
            return 1U;

        default:
            return 0U;
    }
}

/* ---------------- 系统信息 ---------------- */

/**
  * @brief  绘制版本与运行状态页
  * @retval 无
  */
static void PageSysAbout_Draw(void)
{
    char buf[16];

    GUI_DrawTitle("关于", BSP_VERSION_STR);

    OLED_Printf(6, (int16_t)GUI_TITLE_HEIGHT, OLED_FONT_8X16, "MCU %u MHz",
                (unsigned)(SystemCoreClock / 1000000UL));

    /* Battery_GetVoltage() 返回的就是伏，这里不要再除 1000（主界面百分比那里
       乘 1000 才是对的，两处单位不要混淆） */
    GUI_FmtFloat(buf, sizeof(buf), Battery_GetVoltage(), 2U);
    OLED_Printf(6, (int16_t)(GUI_TITLE_HEIGHT + GUI_ROW_HEIGHT), OLED_FONT_8X16,
                "VBAT %s V", buf);

    OLED_Printf(6, (int16_t)(GUI_TITLE_HEIGHT + 2U * GUI_ROW_HEIGHT), OLED_FONT_8X16,
                "运行 %lu s", (unsigned long)(HAL_GetTick() / 1000U));
}

/**
  * @brief  绘制参数存储页
  * @retval 无
  */
static void PageSysStorage_Draw(void)
{
    GUI_DrawTitle("参数存储", "Flash");

    OLED_ShowStringEx(6, (int16_t)GUI_TITLE_HEIGHT,
                      (Param_IsStored() != 0U) ? "Flash 有效" : "Flash 空", OLED_FONT_8X16);

    OLED_ShowStringEx(6, (int16_t)(GUI_TITLE_HEIGHT + GUI_ROW_HEIGHT), "确定=>保存",
                      OLED_FONT_8X16);

    if (s_StorageRet == 0xFFU)
    {
        OLED_ShowStringEx(6, (int16_t)(GUI_TITLE_HEIGHT + 2U * GUI_ROW_HEIGHT), "本次未保存",
                          OLED_FONT_8X16);
    }
    else if (s_StorageRet == 0U)
    {
        OLED_ShowStringEx(6, (int16_t)(GUI_TITLE_HEIGHT + 2U * GUI_ROW_HEIGHT), "写入成功",
                          OLED_FONT_8X16);
    }
    else
    {
        OLED_ShowStringEx(6, (int16_t)(GUI_TITLE_HEIGHT + 2U * GUI_ROW_HEIGHT), "写入失败",
                          OLED_FONT_8X16);
    }
}

/**
  * @brief  参数存储页按键：ENTER 立即保存
  * @param  key 按键语义
  * @retval 1 已处理
  * @note   Param_Save() 擦 Sector 7 期间 CPU 取指挂起约 1 秒，
  *         所以先把"正在写入"刷到屏上再去保存，否则用户会以为死机了。
  */
static uint8_t PageSysStorage_Key(GUI_Key_T key)
{
    switch (key)
    {
        case GUI_KEY_ENTER:
            OLED_Clear();
            GUI_DrawTitle("参数存储", "Flash");
            OLED_ShowStringEx(6, (int16_t)GUI_TITLE_HEIGHT, "正在写入", OLED_FONT_8X16);
            OLED_Update();

            s_StorageRet = Param_Save();
            return 1U;

        case GUI_KEY_BACK:
            GUI_Back();
            return 1U;

        default:
            return 0U;
    }
}

/**
  * @brief  绘制遥控状态页
  * @retval 无
  */
static void PageSysPad_Draw(void)
{
    GamepadState_T st;
    GamepadStats_T stats;
    const char    *mode;

    (void)Gamepad_GetState(&st);
    Gamepad_GetStats(&stats);

    switch (AppPad_GetMode())
    {
        case APP_PAD_MODE_NO_LINK: mode = "无链接"; break;
        case APP_PAD_MODE_IDLE:    mode = "待解锁"; break;
        case APP_PAD_MODE_ARMED:   mode = "等前推"; break;
        default:                   mode = "遥控中"; break;
    }

    GUI_DrawTitle("遥控", mode);

    OLED_Printf(6, (int16_t)GUI_TITLE_HEIGHT, OLED_FONT_8X16, "LX%3u LY%3u",
                (unsigned)st.lx, (unsigned)st.ly);

    OLED_Printf(6, (int16_t)(GUI_TITLE_HEIGHT + GUI_ROW_HEIGHT), OLED_FONT_8X16,
                "RX%3u RY%3u", (unsigned)st.rx, (unsigned)st.ry);

    OLED_Printf(6, (int16_t)(GUI_TITLE_HEIGHT + 2U * GUI_ROW_HEIGHT), OLED_FONT_8X16,
                "帧 %lu", (unsigned long)stats.validFrames);
}

/* ---------------- 菜单项表 ---------------- */

static const GUI_Item_T s_MainItems[] =
{
    { "状态监视", GUI_PAGE_STATUS_IMU,   0U },
    { "参数设置", GUI_PAGE_PARAM_MENU,   0U },
    { "标定",     GUI_PAGE_CALIB_MENU,   0U },
    { "机械臂",   GUI_PAGE_ARM_MENU,     0U },
    { "系统信息", GUI_PAGE_SYS_MENU,     0U },
    { "恢复默认", GUI_PAGE_CONFIRM,      (uint16_t)GUI_ACT_PARAM_RESET }
};

static const GUI_Item_T s_ParamMenuItems[] =
{
    { "死区标定值", GUI_PAGE_PARAM_DEADZONE, 0U },
    { "速度与里程", GUI_PAGE_PARAM_SPEED,    0U },
    { "输出与方向", GUI_PAGE_PARAM_OUTPUT,   0U },
    { "参数存储",   GUI_PAGE_SYS_STORAGE,    0U }
};

static const GUI_Item_T s_ParamDeadItems[] =
{
    { "左轮前馈", GUI_PAGE_PARAM_EDIT, (uint16_t)GP_L_DEAD_FWD },
    { "左轮回馈", GUI_PAGE_PARAM_EDIT, (uint16_t)GP_L_DEAD_REV },
    { "右轮前馈", GUI_PAGE_PARAM_EDIT, (uint16_t)GP_R_DEAD_FWD },
    { "右轮回馈", GUI_PAGE_PARAM_EDIT, (uint16_t)GP_R_DEAD_REV }
};

static const GUI_Item_T s_ParamSpeedItems[] =
{
    { "速度 Kp",     GUI_PAGE_PARAM_EDIT, (uint16_t)GP_SPEED_KP },
    { "速度 Ki",     GUI_PAGE_PARAM_EDIT, (uint16_t)GP_SPEED_KI },
    { "每米计数 左", GUI_PAGE_PARAM_EDIT, (uint16_t)GP_ODOM_LEFT },
    { "每米计数 右", GUI_PAGE_PARAM_EDIT, (uint16_t)GP_ODOM_RIGHT }
};

static const GUI_Item_T s_ParamOutputItems[] =
{
    { "前照灯亮度",   GUI_PAGE_PARAM_EDIT, (uint16_t)GP_HEADLIGHT },
    { "后灯亮度",     GUI_PAGE_PARAM_EDIT, (uint16_t)GP_REAR_BRIGHT },
    { "电机方向 A",   GUI_PAGE_PARAM_EDIT, (uint16_t)GP_MOTOR_DIR_A },
    { "电机方向 B",   GUI_PAGE_PARAM_EDIT, (uint16_t)GP_MOTOR_DIR_B },
    { "编码器极性 A", GUI_PAGE_PARAM_EDIT, (uint16_t)GP_ENCODER_A },
    { "编码器极性 B", GUI_PAGE_PARAM_EDIT, (uint16_t)GP_ENCODER_B }
};

static const GUI_Item_T s_CalibItems[] =
{
    { "陀螺零偏",   GUI_PAGE_CALIB_IMU,     0U },
    { "底盘速度环", GUI_PAGE_CALIB_CHASSIS, 0U },
    { "磁力计",     GUI_PAGE_CALIB_MAG,     0U }
};

static const GUI_Item_T s_ArmItems[] =
{
    { "X 坐标",   GUI_PAGE_ARM_XZ,      0U },
    { "Z 坐标",   GUI_PAGE_ARM_XZ,      1U },
    { "爪子开合", GUI_PAGE_ARM_GRIPPER, 0U },
    { "爪子旋转", GUI_PAGE_ARM_SPIN,    0U },
    { "全部回中", GUI_PAGE_ARM_ACTION,  0U },
    { "全部卸力", GUI_PAGE_CONFIRM,     (uint16_t)GUI_ACT_ARM_RELAX }
};

static const GUI_Item_T s_SysItems[] =
{
    { "版本与电池", GUI_PAGE_SYS_ABOUT,   0U },
    { "蜂鸣器",     GUI_PAGE_BEEP,        0U },
    { "参数存储",   GUI_PAGE_SYS_STORAGE, 0U },
    { "遥控状态",   GUI_PAGE_SYS_PAD,     0U }
};

/* ---------------- 页面表 ---------------- */

/*
 * 下标必须与 GUI_PageId_T 一一对应，所以全部用 [枚举名] 指定初始化：
 * 顺序写错也不会串页，漏填的项退化成空页（三个入口全 NULL）。
 */
const GUI_PageDef_T g_GuiPages[GUI_PAGE_COUNT] =
{
    [GUI_PAGE_BOOT] =
    {
        .tickRefresh = 1U,
        .draw        = PageBoot_Draw,
        .tick        = PageBoot_Tick,
        .key         = PageBoot_Key
    },

    [GUI_PAGE_HOME] =
    {
        .tickRefresh = 1U,
        .draw        = PageHome_Draw,
        .key         = PageHome_Key
    },

    [GUI_PAGE_MAIN] =
    {
        .title     = "主菜单",
        .items     = s_MainItems,
        .itemCount = (uint8_t)(sizeof(s_MainItems) / sizeof(s_MainItems[0]))
    },

    /* ---- 状态监视 ---- */
    [GUI_PAGE_STATUS_IMU] =
    {
        .tickRefresh = 1U,
        .draw        = PageStatusImu_Draw,
        .key         = PageStatusImu_Key
    },

    [GUI_PAGE_STATUS_DIST] =
    {
        .tickRefresh = 1U,
        .draw        = PageStatusDist_Draw,
        .key         = PageStatusDist_Key
    },

    [GUI_PAGE_STATUS_CHASSIS] =
    {
        .tickRefresh = 1U,
        .draw        = PageStatusChassis_Draw,
        .key         = PageStatusChassis_Key
    },

    /* ---- 参数设置 ---- */
    [GUI_PAGE_PARAM_MENU] =
    {
        .title     = "参数设置",
        .items     = s_ParamMenuItems,
        .itemCount = (uint8_t)(sizeof(s_ParamMenuItems) / sizeof(s_ParamMenuItems[0]))
    },

    [GUI_PAGE_PARAM_DEADZONE] =
    {
        .title     = "死区",
        .items     = s_ParamDeadItems,
        .itemCount = (uint8_t)(sizeof(s_ParamDeadItems) / sizeof(s_ParamDeadItems[0]))
    },

    [GUI_PAGE_PARAM_SPEED] =
    {
        .title     = "速度与里程",
        .items     = s_ParamSpeedItems,
        .itemCount = (uint8_t)(sizeof(s_ParamSpeedItems) / sizeof(s_ParamSpeedItems[0]))
    },

    [GUI_PAGE_PARAM_OUTPUT] =
    {
        .title     = "输出与方向",
        .items     = s_ParamOutputItems,
        .itemCount = (uint8_t)(sizeof(s_ParamOutputItems) / sizeof(s_ParamOutputItems[0]))
    },

    [GUI_PAGE_PARAM_EDIT] =
    {
        .enter = PageParamEdit_Enter,
        .draw  = PageParamEdit_Draw,
        .key   = PageParamEdit_Key
    },

    /* ---- 标定 ---- */
    [GUI_PAGE_CALIB_MENU] =
    {
        .title     = "标定",
        .items     = s_CalibItems,
        .itemCount = (uint8_t)(sizeof(s_CalibItems) / sizeof(s_CalibItems[0]))
    },

    [GUI_PAGE_CALIB_IMU] =
    {
        .tickRefresh = 1U,
        .enter       = PageCalibImu_Enter,
        .draw        = PageCalibImu_Draw,
        .key         = PageCalibImu_Key
    },

    [GUI_PAGE_CALIB_CHASSIS] =
    {
        .tickRefresh = 1U,
        .enter       = PageCalibChassis_Enter,
        .leave       = PageCalibChassis_Leave,
        .draw        = PageCalibChassis_Draw,
        .key         = PageCalibChassis_Key
    },

    [GUI_PAGE_CALIB_MAG] =
    {
        .tickRefresh = 1U,
        .enter       = PageCalibMag_Enter,
        .draw        = PageCalibMag_Draw
    },

    /* ---- 机械臂 ---- */
    [GUI_PAGE_ARM_MENU] =
    {
        .title     = "机械臂",
        .items     = s_ArmItems,
        .itemCount = (uint8_t)(sizeof(s_ArmItems) / sizeof(s_ArmItems[0]))
    },

    [GUI_PAGE_ARM_XZ] =
    {
        .enter = PageArmXZ_Enter,
        .draw  = PageArmXZ_Draw,
        .key   = PageArmXZ_Key
    },

    [GUI_PAGE_ARM_GRIPPER] =
    {
        .enter = PageArmGripper_Enter,
        .draw  = PageArmGripper_Draw,
        .key   = PageArmGripper_Key
    },

    [GUI_PAGE_ARM_SPIN] =
    {
        .enter = PageArmSpin_Enter,
        .draw  = PageArmSpin_Draw,
        .key   = PageArmSpin_Key
    },

    [GUI_PAGE_ARM_ACTION] =
    {
        .enter = PageArmAction_Enter,
        .draw  = PageArmAction_Draw,
        .key   = PageArmAction_Key
    },

    /* ---- 系统信息 ---- */
    [GUI_PAGE_SYS_MENU] =
    {
        .title     = "系统信息",
        .items     = s_SysItems,
        .itemCount = (uint8_t)(sizeof(s_SysItems) / sizeof(s_SysItems[0]))
    },

    [GUI_PAGE_SYS_ABOUT] =
    {
        .tickRefresh = 1U,
        .draw        = PageSysAbout_Draw
    },

    [GUI_PAGE_SYS_STORAGE] =
    {
        .draw = PageSysStorage_Draw,
        .key  = PageSysStorage_Key
    },

    [GUI_PAGE_SYS_PAD] =
    {
        .tickRefresh = 1U,
        .draw        = PageSysPad_Draw
    },

    [GUI_PAGE_BEEP] =
    {
        .enter = PageBeep_Enter,
        .draw  = PageBeep_Draw,
        .key   = PageBeep_Key
    },

    /* ---- 通用 ---- */
    [GUI_PAGE_CONFIRM] =
    {
        .enter = PageConfirm_Enter,
        .draw  = PageConfirm_Draw,
        .key   = PageConfirm_Key
    }
};
