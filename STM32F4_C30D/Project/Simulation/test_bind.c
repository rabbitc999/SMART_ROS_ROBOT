/**
  * @file    test_bind.c
  * @brief   script_bind.c 的宿主机验证程序（不需要硬件）
  * @note    用桩函数替代 Board/Hardware 的驱动接口，只验证绑定层自身逻辑：
  *          参数解析、返回值类型、错误码、越界钳制。
  *          头文件来自 Sim/bindstub/，与真实硬件头同名但只含声明。
  */

#include <stdio.h>
#include <string.h>
#include <stdint.h>

#include "felis_engine.h"
#include "felis_value.h"
#include "cmd_io.h"
#include "script_bind.h"
#include "bsp_system.h"

/* ==================== 硬件桩实现 ==================== */

uint8_t g_MotorEnableFlag = 1;

static ChassisState_T  g_st;
static AttitudeAngle_T g_att = { 1.5f, -2.5f, 90.0f };

static int   g_motorCalls = 0;
static float g_motorV = 0.0f;
static float g_motorW = 0.0f;
static int   g_stopCalls = 0;
static int   g_ledPct = -1;
static int   g_beepN = -1;
static int   g_gripPct = -1;
static int   g_armStatus = 0;
static float g_armX = 0.0f;
static float g_armZ = 0.0f;
static int   g_armHomeCalls = 0;
static uint8_t g_safe = 1;

static float g_stubUsDist = 42.5f;
/**
 * @brief  超声波距离桩：返回可改写的测试值
 * @param  id: 探头编号（不使用）
 * @retval 距离厘米
 */
float Ultrasonic_GetDistanceCm(UltrasonicId_T id) { (void)id; return g_stubUsDist; }
/**
 * @brief  电池电压桩
 * @retval 恒 11.7 V
 */
float Battery_GetVoltage(void) { return 11.7f; }

/**
 * @brief  底盘状态桩：填入一组可打印的速度与里程
 * @param  无
 * @retval 状态指针
 */
const ChassisState_T *Chassis_GetState(void)
{
    g_st.linearMps = 0.25f;
    g_st.angularRps = 0.1f;
    g_st.wheelMps[0] = 0.2f;
    g_st.wheelMps[1] = 0.3f;
    g_st.odomX = 1.5f; g_st.odomY = 2.5f; g_st.odomYaw = 0.5f; g_st.distanceM = 3.5f;
    return &g_st;
}
/**
 * @brief  姿态角桩
 * @retval 固定姿态指针
 */
const AttitudeAngle_T *Attitude_GetAngle(void) { return &g_att; }
/**
 * @brief  电机使能桩
 * @retval 测试使能标志
 */
uint8_t Safety_IsMotorEnabled(void) { return g_safe; }
/**
 * @brief  急停状态桩
 * @retval 恒 0
 */
uint8_t Safety_IsEstopped(void) { return 0; }
/**
 * @brief  底盘设速桩：记录调用次数与目标值
 * @param  v: 线速度
 * @param  w: 角速度
 * @retval 无
 */
void Chassis_SetVelocity(float v, float w) { g_motorCalls++; g_motorV = v; g_motorW = w; }
/**
 * @brief  底盘停车桩：记录调用次数
 * @param  无
 * @retval 无
 */
void Chassis_Stop(void) { g_stopCalls++; }
/**
 * @brief  机械臂移动桩：记录坐标并返回可设状态码
 * @param  x: 目标 x
 * @param  z: 目标 z
 * @retval 测试状态码
 */
ArmStatus_T Arm_MoveTo(float x, float z) { g_armX = x; g_armZ = z; return (ArmStatus_T)g_armStatus; }
/**
 * @brief  机械臂位姿桩：回固定值
 * @param  x: 输出 x
 * @param  z: 输出 z
 * @param  a: 输出姿态角
 * @retval 无
 */
void Arm_GetPose(float *x, float *z, float *a) { *x = 10.0f; *z = 20.0f; *a = 30.0f; }
/**
 * @brief  夹爪开合桩：记录百分比
 * @param  p: 开合度
 * @retval 无
 */
void Arm_SetGripper(uint8_t p) { g_gripPct = (int)p; }
/**
 * @brief  机械臂回中桩：记录调用次数
 * @param  无
 * @retval 无
 */
void Arm_Home(void) { g_armHomeCalls++; }
/**
 * @brief  前照灯亮度桩：记录百分比
 * @param  p: 亮度
 * @retval 无
 */
void Headlight_AllSetBrightness(uint8_t p) { g_ledPct = (int)p; }
/**
 * @brief  蜂鸣器鸣叫桩：记录次数
 * @param  on: 响时长（不使用）
 * @param  off: 停时长（不使用）
 * @param  n: 次数
 * @retval 无
 */
void Beep_Play(uint32_t on, uint32_t off, uint32_t n) { (void)on; (void)off; g_beepN = (int)n; }
/**
 * @brief  蜂鸣器停止桩
 * @param  无
 * @retval 无
 */
void Beep_Stop(void) { g_beepN = 0; }

/* ==================== 测试框架 ==================== */

/**
 * @brief  输出 sink：把 cmd_io 缓冲写到 stdout
 * @param  comX: 串口号（不使用）
 * @param  pData: 数据首地址
 * @param  length: 字节数
 * @param  isErr: 错误标志（不使用，统一写 stdout）
 * @retval 无
 */
static void SimSink(uint16_t comX, const char *pData, uint32_t length, uint8_t isErr)
{
    (void)comX; (void)isErr;
    fwrite(pData, 1, length, stdout);
}

static int g_pass = 0;
static int g_fail = 0;

/**
 * @brief  断言辅助：按条件打印 PASS/FAIL 并累计计数
 * @param  name: 用例名
 * @param  cond: 条件（真为通过）
 * @retval 无
 */
static void Check(const char *name, int cond)
{
    if (cond) { g_pass++; printf("PASS %s\n", name); }
    else      { g_fail++; printf("FAIL %s\n", name); }
}

/* 执行一段脚本，输出走 cmd_io 到 stdout */
/**
 * @brief  执行一段脚本并把输出冲刷到 stdout
 * @param  prog: 脚本文本
 * @retval 无
 */
static void Run(const char *prog)
{
    CMD_IO_Begin(0);
    FL_Execute(0, prog);
    CMD_IO_Flush(0);
}

/* ==================== dict 变量刷新测试 ==================== */

/**
 * @brief  测试 dict 变量随 Tick 刷新：$sensor/$chassis/$status 能否读到新桩值
 * @param  无
 * @retval 0
 */
static int TestDictVars(void)
{
    int pass = 0;
    int fail = 0;

    printf("=== dict 变量刷新 ===\n");

    /* 首次 Tick 建立 dict */
    ScriptBind_Tick(0);

    CMD_IO_Begin(0);
    FL_Execute(0, "echo {$sensor[\"us0\"]}");
    CMD_IO_Flush(0);

    CMD_IO_Begin(0);
    FL_Execute(0, "echo {$chassis[\"v\"]}");
    CMD_IO_Flush(0);

    CMD_IO_Begin(0);
    FL_Execute(0, "echo {$status[\"safe\"]}");
    CMD_IO_Flush(0);

    /* 改桩值，过一个刷新周期后再读，应看到新值 */
    g_stubUsDist = 99.0f;
    ScriptBind_Tick(1000);

    CMD_IO_Begin(0);
    FL_Execute(0, "echo {$sensor[\"us0\"]}");
    CMD_IO_Flush(0);

    (void)pass;
    (void)fail;
    return 0;
}

/**
 * @brief  绑定层验证入口：初始化桩与绑定层，逐项执行动作/读取类用例
 * @param  无
 * @retval 0 正常结束
 */
int main(void)
{
    CMD_IO_Init(SimSink);
    FL_Init();
    ScriptBind_Init();

    printf("=== 绑定层逻辑测试 ===\n");

    /* 动作类：命令是否真的到达硬件 */
    g_motorCalls = 0;
    Run("motor(0.3, 0.5)");
    Check("motor 传到硬件", g_motorCalls == 1 && g_motorV == 0.3f && g_motorW == 0.5f);

    g_stopCalls = 0;
    Run("stop()");
    Check("stop 传到硬件", g_stopCalls == 1);

    g_armHomeCalls = 0;
    Run("armhome()");
    Check("armhome 传到硬件", g_armHomeCalls == 1);

    g_armX = 0.0f; g_armZ = 0.0f;
    Run("arm(200, -50)");
    Check("arm 坐标传对", g_armX == 200.0f && g_armZ == -50.0f);

    /* 安全闸关闭时应拒绝 */
    g_safe = 0;
    g_motorCalls = 0;
    Run("motor(0.3, 0.0)");
    Check("安全闸关闭时 motor 不调用硬件", g_motorCalls == 0);
    g_safe = 1;

    /* 越界钳制 */
    g_gripPct = -1; Run("grip(200)");   Check("grip(200) 钳到 75", g_gripPct == 75);
    g_gripPct = -1; Run("grip(-5)");    Check("grip(-5) 钳到 0",  g_gripPct == 0);
    g_ledPct  = -1; Run("led(150)");    Check("led(150) 钳到 100", g_ledPct == 100);
    g_beepN   = -1; Run("beep(99)");    Check("beep(99) 上限 10", g_beepN == 10);
    g_beepN   = -1; Run("beep(0)");     Check("beep(0) 停止", g_beepN == 0);

    /* 读取类：把值算出来打印，人工核对 */
    printf("--- 读取类输出（人工核对）---\n");
    printf("us(0)      = "); Run("echo {us(0)}");      printf("\n");
    printf("bat()      = "); Run("echo {bat()}");      printf("\n");
    printf("speed(0)   = "); Run("echo {speed(0)}");   printf("\n");
    printf("odom(0)    = "); Run("echo {odom(0)}");    printf("\n");
    printf("att(0)     = "); Run("echo {att(0)}");     printf("\n");
    printf("safe(0)    = "); Run("echo {safe(0)}");    printf("\n");
    printf("armpose(0) = "); Run("echo {armpose(0)}"); printf("\n");
    printf("ver()      = "); Run("echo {ver()}");      printf("\n");

    /* 脚本里的真实用法：用读取值做判断 */
    printf("--- 脚本组合逻辑 ---\n");
    g_beepN = -1;
    Run("$d := us(0); if ($d > 40) { beep(3) }");
    Check("us 返回值可参与判断并触发动作", g_beepN == 3);


    TestDictVars();

    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return (g_fail == 0) ? 0 : 1;
}