/**
  * @file    script_bind.c
  * @brief   Felis 脚本语言与本机硬件的绑定层
  * @note    把 Board/Hardware 下的驱动能力以 C 函数形式注册给脚本引擎，
  *          让脚本可以直接读传感器、控电机、点灯、动机械臂。
  *
  *          分两类：读取类返回数值；动作类返回 0 表示成功、非 0 表示被拒绝。
  *
  *          安全边界（硬要求）：
  *            1) 电机输出都经 Motor_SetPWM 的统一闸门，本层不绕开。
  *            2) motor() 走 LOCAL 控制源，不触发上位机看门狗。
  *            3) 急停只锁底盘，机械臂与灯光照常，与字符串命令语义一致。
  *            4) 本层不做阻塞等待：脚本在主循环里跑，阻塞会拖垮 1 ms 节拍。
  *
  *          依赖收窄：只包含用到的驱动头文件，不整包引入 bsp_system.h，
  *          否则会把 stm32f4xx_hal.h 拖进来，本文件就无法在 PC 上编译，
  *          而宿主机测试 Project/Simulation/test_bind.c 正是靠这一点脱离硬件。
  */

#include <string.h>
#include <stdint.h>

#include "felis_engine.h"
#include "felis_value.h"
#include "bsp_version.h"
#include "bsp_ultrasonic.h"
#include "bsp_battery.h"
#include "bsp_chassis.h"
#include "bsp_attitude.h"
#include "bsp_safety.h"
#include "bsp_motor.h"
#include "bsp_arm.h"
#include "bsp_headlight.h"
#include "bsp_beep.h"

/**
  * @brief  从脚本参数取浮点数（整数自动提升）
  * @param  v 脚本值
  * @retval 浮点数值；非数值类型返回 0
  */
static float Bind_ArgFloat(const FLVal_T *v)
{
    if (v == NULL) { return 0.0f; }
    if (v->kind == FELISV_INT) { return (float)v->i; }
    if (v->kind == FELISV_FLOAT) { return v->f; }
    return 0.0f;
}

/**
  * @brief  从脚本参数取整数
  * @param  v 脚本值
  * @retval 整数值；非数值类型返回 0
  */
static int32_t Bind_ArgInt(const FLVal_T *v)
{
    if (v == NULL) { return 0; }
    if (v->kind == FELISV_INT) { return (int32_t)v->i; }
    if (v->kind == FELISV_FLOAT) { return (int32_t)v->f; }
    return 0;
}

/**
  * @brief  把浮点结果写回脚本返回值
  * @param  out 输出值
  * @param  v   浮点数
  * @retval 无
  */
static void Bind_RetFloat(FLVal_T *out, float v)
{
    if (out == NULL) { return; }
    FLVal_Reset(out);
    out->kind = FELISV_FLOAT;
    out->f = v;
}

/**
  * @brief  把整数结果写回脚本返回值
  * @param  out 输出值
  * @param  v   整数
  * @retval 无
  */
static void Bind_RetInt(FLVal_T *out, int32_t v)
{
    if (out == NULL) { return; }
    FLVal_Reset(out);
    out->kind = FELISV_INT;
    out->i = (FELIS_INT_T)v;
}

/**
  * @brief  把字符串结果写回脚本返回值
  * @param  out 输出值
  * @param  s   以 0 结尾的字符串
  * @retval 无
  * @note   走 FLVal_SetStr，内存来自引擎的 TLSF 池，由 GC 回收
  */
static void Bind_RetStr(FLVal_T *out, const char *s)
{
    FLStr_T *fs;
    if ((out == NULL) || (s == NULL)) { return; }
    fs = FLStr_New(s, strlen(s));
    if (fs == NULL) { Bind_RetInt(out, -1); return; }
    FLVal_Reset(out);
    FLVal_SetStr(out, fs);
}

/* ---------------- 读取类 ---------------- */

/**
  * @brief  读取超声波距离
  * @param  args[0] 0 = 前，1 = 后；缺省为前
  * @param  argc 参数个数
  * @param  out 距离，cm；无回波为 0
  * @retval 0
  */
static int Script_Us(FLVal_T *args, int argc, FLVal_T *out)
{
    UltrasonicId_T id = ULTRASONIC_FRONT;
    if ((argc >= 1) && (Bind_ArgInt(&args[0]) != 0)) { id = ULTRASONIC_BACK; }
    Bind_RetFloat(out, Ultrasonic_GetDistanceCm(id));
    return 0;
}

/**
  * @brief  读取电池电压
  * @param  args 无
  * @param  argc 参数个数
  * @param  out 电压，V
  * @retval 0
  */
static int Script_Bat(FLVal_T *args, int argc, FLVal_T *out)
{
    (void)args; (void)argc;
    Bind_RetFloat(out, Battery_GetVoltage());
    return 0;
}

/**
  * @brief  读取底盘实测速度
  * @param  args[0] 0 = 线速度，1 = 角速度，2 = 左轮，3 = 右轮
  * @param  argc 参数个数
  * @param  out 返回值
  * @retval 0
  */
static int Script_Speed(FLVal_T *args, int argc, FLVal_T *out)
{
    const ChassisState_T *st = Chassis_GetState();
    int32_t sel = (argc >= 1) ? Bind_ArgInt(&args[0]) : 0;
    switch (sel)
    {
        case 1:  Bind_RetFloat(out, st->angularRps); break;
        case 2:  Bind_RetFloat(out, st->wheelMps[CHASSIS_LEFT]); break;
        case 3:  Bind_RetFloat(out, st->wheelMps[CHASSIS_RIGHT]); break;
        default: Bind_RetFloat(out, st->linearMps); break;
    }
    return 0;
}

/**
  * @brief  读取里程与航向
  * @param  args[0] 0 = X，1 = Y，2 = 航向 rad，3 = 累计路程
  * @param  argc 参数个数
  * @param  out 返回值
  * @retval 0
  */
static int Script_Odom(FLVal_T *args, int argc, FLVal_T *out)
{
    const ChassisState_T *st = Chassis_GetState();
    int32_t sel = (argc >= 1) ? Bind_ArgInt(&args[0]) : 0;
    switch (sel)
    {
        case 1:  Bind_RetFloat(out, st->odomY); break;
        case 2:  Bind_RetFloat(out, st->odomYaw); break;
        case 3:  Bind_RetFloat(out, st->distanceM); break;
        default: Bind_RetFloat(out, st->odomX); break;
    }
    return 0;
}

/**
  * @brief  读取姿态角
  * @param  args[0] 0 = yaw，1 = roll，2 = pitch，单位度
  * @param  argc 参数个数
  * @param  out 返回值
  * @retval 0
  */
static int Script_Att(FLVal_T *args, int argc, FLVal_T *out)
{
    const AttitudeAngle_T *a = Attitude_GetAngle();
    int32_t sel = (argc >= 1) ? Bind_ArgInt(&args[0]) : 0;
    if (a == NULL) { Bind_RetFloat(out, 0.0f); return 0; }
    switch (sel)
    {
        case 1:  Bind_RetFloat(out, a->roll); break;
        case 2:  Bind_RetFloat(out, a->pitch); break;
        default: Bind_RetFloat(out, a->yaw); break;
    }
    return 0;
}

/**
  * @brief  读取安全状态
  * @param  args[0] 0 = 电机可动，1 = 急停锁存
  * @param  argc 参数个数
  * @param  out 1/0
  * @retval 0
  */
static int Script_Safe(FLVal_T *args, int argc, FLVal_T *out)
{
    int32_t sel = (argc >= 1) ? Bind_ArgInt(&args[0]) : 0;
    if (sel == 1) { Bind_RetInt(out, (Safety_IsEstopped() != 0U) ? 1 : 0); }
    else          { Bind_RetInt(out, (Safety_IsMotorEnabled() != 0U) ? 1 : 0); }
    return 0;
}

/**
  * @brief  读取机械臂末端位姿
  * @param  args[0] 0 = X mm，1 = Z mm，2 = 夹爪角度
  * @param  argc 参数个数
  * @param  out 返回值
  * @retval 0
  */
static int Script_ArmPose(FLVal_T *args, int argc, FLVal_T *out)
{
    float x = 0.0f, z = 0.0f, alpha = 0.0f;
    int32_t sel = (argc >= 1) ? Bind_ArgInt(&args[0]) : 0;
    Arm_GetPose(&x, &z, &alpha);
    switch (sel)
    {
        case 1:  Bind_RetFloat(out, z); break;
        case 2:  Bind_RetFloat(out, alpha); break;
        default: Bind_RetFloat(out, x); break;
    }
    return 0;
}

/**
  * @brief  读取固件版本
  * @param  args 无
  * @param  argc 参数个数
  * @param  out 版本字符串
  * @retval 0
  */
static int Script_Ver(FLVal_T *args, int argc, FLVal_T *out)
{
    (void)args; (void)argc;
    Bind_RetStr(out, BSP_VERSION_STR);
    return 0;
}

/* ---------------- 动作类 ---------------- */

/**
  * @brief  设置底盘速度
  * @param  args[0] 线速度 m/s，args[1] 角速度 rad/s
  * @param  argc 参数个数
  * @param  out 0 成功，4 安全闸未开放
  * @retval 0
  */
static int Script_Motor(FLVal_T *args, int argc, FLVal_T *out)
{
    float v = (argc >= 1) ? Bind_ArgFloat(&args[0]) : 0.0f;
    float w = (argc >= 2) ? Bind_ArgFloat(&args[1]) : 0.0f;
    if ((g_MotorEnableFlag == 0U) || (Safety_IsMotorEnabled() == 0U))
    {
        Bind_RetInt(out, 4);
        return 0;
    }
    Chassis_SetVelocity(v, w);
    Bind_RetInt(out, 0);
    return 0;
}

/**
  * @brief  立即停车
  * @param  args 无
  * @param  argc 参数个数
  * @param  out 0
  * @retval 0
  */
static int Script_Stop(FLVal_T *args, int argc, FLVal_T *out)
{
    (void)args; (void)argc;
    Chassis_Stop();
    Bind_RetInt(out, 0);
    return 0;
}

/**
  * @brief  移动到指定末端坐标
  * @param  args[0] x mm，args[1] z mm
  * @param  argc 参数个数
  * @param  out 0 成功；非 0 = ArmStatus_T
  * @retval 0
  */
static int Script_Arm(FLVal_T *args, int argc, FLVal_T *out)
{
    ArmStatus_T st;
    if (argc < 2) { Bind_RetInt(out, -1); return 0; }
    st = Arm_MoveTo(Bind_ArgFloat(&args[0]), Bind_ArgFloat(&args[1]));
    Bind_RetInt(out, (int32_t)st);
    return 0;
}

/**
  * @brief  设置夹爪开合
  * @param  args[0] 0~75 百分比
  * @param  argc 参数个数
  * @param  out 0
  * @retval 0
  */
static int Script_Grip(FLVal_T *args, int argc, FLVal_T *out)
{
    int32_t pct = (argc >= 1) ? Bind_ArgInt(&args[0]) : 0;
    if (pct < 0) { pct = 0; }
    if (pct > 75) { pct = 75; }
    Arm_SetGripper((uint8_t)pct);
    Bind_RetInt(out, 0);
    return 0;
}

/**
  * @brief  机械臂回中
  * @param  args 无
  * @param  argc 参数个数
  * @param  out 0
  * @retval 0
  */
static int Script_ArmHome(FLVal_T *args, int argc, FLVal_T *out)
{
    (void)args; (void)argc;
    Arm_Home();
    Bind_RetInt(out, 0);
    return 0;
}

/**
  * @brief  设置前照灯亮度
  * @param  args[0] 0~100 百分比
  * @param  argc 参数个数
  * @param  out 0
  * @retval 0
  */
static int Script_Led(FLVal_T *args, int argc, FLVal_T *out)
{
    int32_t pct = (argc >= 1) ? Bind_ArgInt(&args[0]) : 0;
    if (pct < 0) { pct = 0; }
    if (pct > 100) { pct = 100; }
    Headlight_AllSetBrightness((uint8_t)pct);
    Bind_RetInt(out, 0);
    return 0;
}

/**
  * @brief  蜂鸣器鸣叫
  * @param  args[0] 次数，缺省 1
  * @param  argc 参数个数
  * @param  out 0
  * @retval 0
  * @note   只登记请求，实际发声由 20 ms 的 Beep 任务推进
  */
static int Script_Beep(FLVal_T *args, int argc, FLVal_T *out)
{
    int32_t n = (argc >= 1) ? Bind_ArgInt(&args[0]) : 1;
    if (n < 0) { n = 0; }
    if (n > 10) { n = 10; }
    if (n == 0) { Beep_Stop(); }
    else        { Beep_Play(100U, 100U, (uint32_t)n); }
    Bind_RetInt(out, 0);
    return 0;
}

/* ---------------- 注册表 ---------------- */

/**
  * @brief  脚本可调用的 C 函数表
  * @note   名字即脚本里的函数名。新增硬件能力时在这里加一行。
  */
/* Defined with the hardware-state dict section further down; called from
   ScriptBind_Init() so the dicts exist before the first tick. */
static void Bind_CreateVars(void);

static const ShCFuncEntry_T s_ScriptFuncs[] = {
    /* 读取 */
    { "us",       Script_Us      },
    { "bat",      Script_Bat     },
    { "speed",    Script_Speed   },
    { "odom",     Script_Odom    },
    { "att",      Script_Att     },
    { "safe",     Script_Safe    },
    { "armpose",  Script_ArmPose },
    { "ver",      Script_Ver     },
    /* 动作 */
    { "motor",    Script_Motor   },
    { "stop",     Script_Stop    },
    { "arm",      Script_Arm     },
    { "grip",     Script_Grip    },
    { "armhome",  Script_ArmHome },
    { "led",      Script_Led     },
    { "beep",     Script_Beep    },
};

/**
  * @brief  初始化脚本与硬件的绑定
  * @param  无
  * @retval 无
  * @note   必须在 FL_Init() 之后调用；Board_Init() 里放在 CMD_Init() 之后。
  */
void ScriptBind_Init(void)
{
    (void)FL_RegisterCFuncs(s_ScriptFuncs,
                            (int)(sizeof(s_ScriptFuncs) / sizeof(s_ScriptFuncs[0])));

    /* Build the hardware-state dicts here, not lazily inside the tick: this runs
       right after CMD_Init() -> FL_Init(), while the variable table is in a known
       (freshly cleared) state and the runtime pool is registered. Creating them
       later from a task context produced a wild pointer store on hardware. */
    Bind_CreateVars();
    /* gc reset wipes the whole pool; the three dicts above live in it, so they
     * must be recreated or every later ScriptBind_Tick() write becomes a
     * dangling-pointer write into the fresh pool. */
    FL_SetResetCallback(Bind_CreateVars);
}
/* =================================================================================== *//* =================================================================================== */
/* 硬件状态 dict：初始化时建立，之后按节拍原地刷新                                     */
/* =================================================================================== */
/*
 * 顺序很关键，写错就是野指针：
 *   1) FL_Init() 靠 CMD_Init() 内部完成（含 memset(s_Ctx) 清空变量表）。
 *   2) 本函数在其后运行，此时变量表是干净的，才可以用 FLVal_MakeDict() 建对象。
 *   3) 建好后立刻 FL_SetSystemValue() 下发，让引擎自己持有引用。
 *   4) 刷新只改已有键的值（FLVal_DictSet 对已存在的键是原地更新，不分配内存）。
 *
 * 不要改成"在 Tick 里惰性创建"：Tick 跑在任务上下文里，此时拿到的内存池
 * 状态与初始化阶段不同，2026-11-30 实测那样会触发 BusFault(BFAR=0x41000000)。
 */

#define SCRIPT_SENSOR_PERIOD_MS   20U   /* 传感器/底盘：50 Hz */
#define SCRIPT_STATUS_PERIOD_MS  100U   /* 安全与机械臂：10 Hz */

static FLVal_T s_Sensor;    /* 与引擎共享，引用由 FL_SetSystemValue 持有一份 */
static FLVal_T s_Chassis;
static FLVal_T s_Status;
static uint8_t s_VarsReady;

/**
  * @brief  把一个浮点数写进 dict 的键
  * @param  dict 目标 dict
  * @param  key  键名
  * @param  v    浮点值
  * @retval 无
  */
static void Bind_PutFloat(FLVal_T *dict, const char *key, float v)
{
    FLVal_T item;

    if (dict->kind != FELISV_DICT)
    {
        return;
    }
    FLVal_Reset(&item);
    item.kind = FELISV_FLOAT;
    item.f = (FELIS_FLOAT_T)v;
    (void)FLVal_DictSet(dict, key, &item);
    FLVal_Clear(&item);
}

/**
  * @brief  刷新 $sensor 的字段
  * @param  无
  * @retval 无
  */
static void Bind_FillSensor(void)
{
    const AttitudeAngle_T *a;

    Bind_PutFloat(&s_Sensor, "us0", Ultrasonic_GetDistanceCm(ULTRASONIC_FRONT));
    Bind_PutFloat(&s_Sensor, "us1", Ultrasonic_GetDistanceCm(ULTRASONIC_BACK));
    Bind_PutFloat(&s_Sensor, "bat", Battery_GetVoltage());

    a = Attitude_GetAngle();
    if (a != NULL)
    {
        Bind_PutFloat(&s_Sensor, "yaw", a->yaw);
        Bind_PutFloat(&s_Sensor, "roll", a->roll);
        Bind_PutFloat(&s_Sensor, "pitch", a->pitch);
    }
}

/**
  * @brief  刷新 $chassis 的字段
  * @param  无
  * @retval 无
  */
static void Bind_FillChassis(void)
{
    const ChassisState_T *st = Chassis_GetState();

    Bind_PutFloat(&s_Chassis, "v", st->linearMps);
    Bind_PutFloat(&s_Chassis, "w", st->angularRps);
    Bind_PutFloat(&s_Chassis, "x", st->odomX);
    Bind_PutFloat(&s_Chassis, "y", st->odomY);
    Bind_PutFloat(&s_Chassis, "yaw", st->odomYaw);
    Bind_PutFloat(&s_Chassis, "dist", st->distanceM);
    Bind_PutFloat(&s_Chassis, "vl", st->wheelMps[CHASSIS_LEFT]);
    Bind_PutFloat(&s_Chassis, "vr", st->wheelMps[CHASSIS_RIGHT]);
}

/**
  * @brief  刷新 $status 的字段
  * @param  无
  * @retval 无
  */
static void Bind_FillStatus(void)
{
    float x = 0.0f;
    float z = 0.0f;
    float alpha = 0.0f;

    Bind_PutFloat(&s_Status, "safe",  (Safety_IsMotorEnabled() != 0U) ? 1.0f : 0.0f);
    Bind_PutFloat(&s_Status, "estop", (Safety_IsEstopped() != 0U) ? 1.0f : 0.0f);
    Bind_PutFloat(&s_Status, "motorok", (g_MotorEnableFlag != 0U) ? 1.0f : 0.0f);

    Arm_GetPose(&x, &z, &alpha);
    Bind_PutFloat(&s_Status, "armx", x);
    Bind_PutFloat(&s_Status, "armz", z);
    Bind_PutFloat(&s_Status, "armr", alpha);
}

/**
  * @brief  建立三个 dict 并把初值下发到引擎
  * @param  无
  * @retval 无
  * @note   只能在 FL_Init() 之后调用一次
  */
static void Bind_CreateVars(void)
{
    FLVal_Reset(&s_Sensor);
    FLVal_Reset(&s_Chassis);
    FLVal_Reset(&s_Status);

    s_Sensor  = FLVal_MakeDict();
    s_Chassis = FLVal_MakeDict();
    s_Status  = FLVal_MakeDict();

    /* 内存池不足时 MakeDict 会把 kind 退化成 INT；那种情况下宁可不发布，
       也不要拿非 dict 的值去 FLVal_DictSet（会写坏堆）。 */
    if ((s_Sensor.kind != FELISV_DICT) ||
        (s_Chassis.kind != FELISV_DICT) ||
        (s_Status.kind != FELISV_DICT))
    {
        FLVal_Clear(&s_Sensor);
        FLVal_Clear(&s_Chassis);
        FLVal_Clear(&s_Status);
        return;
    }

    Bind_FillSensor();
    Bind_FillChassis();
    Bind_FillStatus();

    FL_SetSystemValue("$sensor",  &s_Sensor);
    FL_SetSystemValue("$chassis", &s_Chassis);
    FL_SetSystemValue("$status",  &s_Status);

    s_VarsReady = 1U;
}

/**
  * @brief  按节拍刷新脚本可见的硬件变量
  * @param  nowMs 当前毫秒时刻（HAL_GetTick）
  * @retval 无
  * @note   在普通任务里调用；内部自己分频，调用频率高于周期是安全的。
  */
void ScriptBind_Tick(uint32_t nowMs)
{
    static uint32_t s_LastSensorMs;
    static uint32_t s_LastStatusMs;

    if (s_VarsReady == 0U)
    {
        return;
    }

    if ((uint32_t)(nowMs - s_LastSensorMs) >= SCRIPT_SENSOR_PERIOD_MS)
    {
        s_LastSensorMs = nowMs;
        Bind_FillSensor();
        Bind_FillChassis();
    }

    if ((uint32_t)(nowMs - s_LastStatusMs) >= SCRIPT_STATUS_PERIOD_MS)
    {
        s_LastStatusMs = nowMs;
        Bind_FillStatus();
    }
}