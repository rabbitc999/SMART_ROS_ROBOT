/**
  * @file    run_tasks.c
  * @brief   任务表：控制类交给 TIM7 硬实时节拍，其余走主循环协作调度
  * @note    节拍来源：TIM7 的 1ms 更新中断 -> Task_Tick()。
  *
  *          硬实时任务在中断上下文直接执行，必须短小、不得阻塞、不得串口打印：
  *            安全输入   5ms  —— 急停按住计时按 5ms 累加，周期必须严格
  *            差速底盘  20ms  —— 测速、运动学、速度环、校准状态机
  *
  *          普通任务在主循环里协作调度，允许被中断打断：
  *            命令/超声波 10ms、按键 20ms、蜂鸣 20ms、显示 100ms
  *
  *          这样拆分的好处：串口打印、OLED 软 I2C 这类动辄几毫秒的操作
  *          不会再拖慢 20ms 控制节拍，底盘速度环的采样间隔变成确定的。
  */

#include "run_tasks.h"
#include "simple_task.h"
#include "bsp_system.h"
#include "cmd.h"
#include "bsp_key_sm.h"   /* 按键电平/事件枚举（bsp_key.h 只有前置声明） */
#include "gui.h"
#include "app_pad.h"
#include "script_bind.h"

/* ---------------- 任务周期 ---------------- */

#define SAFETY_TASK_PERIOD_MS   5U    /* 急停去抖与按住计时依赖这个周期 */
#define CHASSIS_TASK_PERIOD_MS  20U   /* 与 CHASSIS_TICK_US 一致 */
#define CMD_TASK_PERIOD_MS      10U
#define KEY_TASK_PERIOD_MS      20U
#define BEEP_TASK_PERIOD_MS     20U
#define DISPLAY_TASK_PERIOD_MS  100U
#define PAD_TASK_PERIOD_MS      20U    /* 与底盘控制周期一致，手感不发飘 */
#define ATTITUDE_TASK_PERIOD_MS 20U    /* 软件 I2C 读一次约 2ms，与底盘同频 */
#define LIGHT_TASK_PERIOD_MS    20U    /* 尾灯闪烁半周期按 20 拍算，周期必须严格 */
#define FELIS_TASK_IDLE_MS      20U    /* 队列空时的轮询间隔；有命令时立刻连跑 */

/* 心跳：100ms 一次，累计 5 次约 500ms 翻一次 LED */
#define HEARTBEAT_DIV           5U

/* 上电默认姿态与灯亮度 */
#define ARM_HOME_TIME_MS        1000U /* 回中转动时间，机械臂较长，放慢一点更稳 */

/*
 * 上电电机占空比（0 = 上电不转）
 *
 * 为 0 时完全不写占空比，让 A~D 保持 Motor_Init() 末尾 Motor_Stop() 置的
 * 0/0 高阻状态（惯性滑行）；不要用「写 0%」来停，那在双输入模式下是短路刹车。
 * 需要上电自转联调时把这里改成 10.0f 之类的正数。
 */
#define MOTOR_BOOT_PERCENT      0.0f

/* ---------------- 任务句柄 ---------------- */

static Task_T *s_TaskCmd     = NULL;
static Task_T *s_TaskFelis   = NULL;
static Task_T *s_TaskKey     = NULL;
static Task_T *s_TaskBeep    = NULL;
static Task_T *s_TaskDisplay = NULL;
static Task_T *s_TaskPad     = NULL;
static Task_T *s_TaskAttitude = NULL;
static Task_T *s_TaskLight    = NULL;

#if TASK_USE_HARD_REAL_TIME_TASK
static HardRealTimeTask_T *s_TaskSafety  = NULL;
static HardRealTimeTask_T *s_TaskChassis = NULL;
#endif

/* ---------------- 显示与按键状态 ---------------- */

/* 四路按键名字，顺序与 KeyEnum_T 一致 */
static const char *const s_KeyName[KEY_NUMBER] = { "MODE", "ENTER", "UP", "DOWN" };

/* LED 心跳分频计数。屏幕刷新由 GUI 自己判断，这里只留心跳 */
static uint8_t s_HeartDiv = 0U;

/**
  * @brief  轮询四路按键的事件，翻译成菜单语义后投递给 GUI
  * @note   判断顺序：长按 -> 双击 -> 连击 -> 单击，避免一次动作被重复上报。
  *         Key_Is*() 读后自动清除，所以这里是全工程唯一的消费点。
  *         连击只给上下键（快速滚列表/连续加值），ENTER 不接连击。
  *         蜂鸣反馈由 GUI 自己做，这里不再固定响三声。
  */
static void App_KeyPoll(void)
{
    /* 下标 0=单击 1=双击 2=长按 3=连击 */
    static const char *const actionName[4] = { "CLICK", "DBL", "LONG", "REP" };
    uint8_t i;

    for (i = 0U; i < (uint8_t)KEY_NUMBER; i++)
    {
        uint8_t   actionId = 0xFFU;
        GUI_Key_T guiKey   = GUI_KEY_NONE;

        if (Key_IsLongPressed((KeyEnum_T)i))        { actionId = 2U; }
        else if (Key_IsDoubleClicked((KeyEnum_T)i)) { actionId = 1U; }
        else if (Key_IsRepeated((KeyEnum_T)i))      { actionId = 3U; }
        else if (Key_IsClicked((KeyEnum_T)i))       { actionId = 0U; }

        if (actionId == 0xFFU) { continue; }

        UART_Printf(COM4, "[KEY] %s %s\r\n", s_KeyName[i], actionName[actionId]);

        /* 物理键到菜单语义的翻译表，改键位只动这一段 */
        switch ((KeyEnum_T)i)
        {
            case KEY_UP:
                guiKey = GUI_KEY_UP;
                break;

            case KEY_DOWN:
                guiKey = GUI_KEY_DOWN;
                break;

            case KEY_ENTER:
                /* 长按也当一次确认；连击不接，否则按住不放会连发危险动作 */
                if ((actionId == 0U) || (actionId == 2U)) { guiKey = GUI_KEY_ENTER; }
                break;

            case KEY_MODE:
                guiKey = (actionId == 2U) ? GUI_KEY_HOME : GUI_KEY_BACK;
                break;

            default:
                break;
        }

        GUI_KeyPost(guiKey);
    }
}

/* ---------------- 硬实时任务（中断上下文） ---------------- */

#if TASK_USE_HARD_REAL_TIME_TASK
/**
  * @brief  安全输入硬实时任务：5ms 一次
  * @note   急停按住计时按 SAFETY_TICK_MS 累加，周期被拖长会直接导致
  *         解锁时间变长，所以必须放在定时器中断里。
  */
static TaskRet_T Safety_HardTask(TaskParam_T *param)
{
    (void)param;

    Safety_Step();

    /* 返回 0 表示周期不变，由 Task_SetHardRealTimePeriod() 固定 */
    return Task_Delay(0U);
}

/**
  * @brief  差速底盘硬实时任务：20ms 一次
  * @note   测速、运动学正解、速度环、校准状态机都在这里。
  *         校准报告的串口输出已改为写缓冲，由 Chassis_PollReport()
  *         在普通任务里发出，中断里不做阻塞打印。
  */
static TaskRet_T Chassis_HardTask(TaskParam_T *param)
{
    (void)param;

    Chassis_Step();

    return Task_Delay(0U);
}
#endif /* TASK_USE_HARD_REAL_TIME_TASK */

/* ---------------- 普通任务（主循环） ---------------- */

/**
  * @brief  命令与超声波任务：10ms 一次
  * @note   CMD_Task() 是命令中间件的前台，必须周期性推进；
  *         Ultrasonic_Process() 推动两路交替测距的状态机；
  *         Chassis_PollReport() 把中断里攒下的校准报告发出去。
  */
static TaskRet_T Cmd_Task(TaskParam_T *param)
{
    (void)param;

    CMD_Task();
    Ultrasonic_Process();
    Chassis_PollReport();

    /* 把硬件状态刷进脚本变量（$sensor / $chassis / $status）。
       内部按 20 ms / 100 ms 分频，放在 10 ms 的命令任务里调用是安全的；
       不要挪进硬实时任务，那里不能做 dict 写入。 */
    ScriptBind_Tick(HAL_GetTick());

    return Task_Delay(CMD_TASK_PERIOD_MS);
}

/**
  * @brief 脚本执行任务：从命令行队列取一条，交给 Felis 执行
  * @param param 任务参数（未使用）
  * @retval 下次调用延迟
  * @note  Cmd_Task 现在只负责"收包入队"，执行挪到这里，两者异步。
  *
  *        为什么这样分开：以前 CMD_StrProcess() 是内联在 CMD_Task 里的，
  *        FL_Input() 不返回，Cmd_Task 就出不来，脚本里一句 while(1)
  *        会把 UI、按键、IMU 全部一起锁死。
  *
  *        现在脚本跑的时候：Display_Task / Key_Task / Attitude_Task
  *        照常被调度器轮转，只有"下一条命令"要等当前命令执行完。
  *
  *        注意 FL_Execute 内部还是同步的 —— 一条命令跑完才返回。
  *        要让脚本本身也能被打断，得靠 Felis 的指令计数钩子（见 exec limit）。
  */
static TaskRet_T Felis_Task(TaskParam_T *param)
{
    static CmdLineItem_T s_Item;

    (void)param;

    if (CMD_LinePop(&s_Item) != 0U)
    {
        /* 一次只执行一条。执行完立刻返回 Task_Delay(0) 让调度器再转一圈，
         * 这样连续多条命令之间其它任务也能插进来。 */
        CMD_StrProcess(s_Item.port, s_Item.line, s_Item.length);
        return Task_Delay(0);
    }

    return Task_Delay(FELIS_TASK_IDLE_MS);
}

/**
  * @brief  按键任务：20ms 一次
  * @note   Key_Tick() 内部按 20ms 消抖，调用周期必须与之对齐。
  */
static TaskRet_T Key_Task(TaskParam_T *param)
{
    (void)param;

    Key_Tick();
    App_KeyPoll();

    return Task_Delay(KEY_TASK_PERIOD_MS);
}

/**
  * @brief  蜂鸣器任务：20ms 一次
  * @note   Beep_Tick() 按固定 BEEP_TIMER_CALLBACK(20ms) 累加计时，
  *         调用周期必须严格，否则响的时长会走样。
  */
static TaskRet_T Beep_Task(TaskParam_T *param)
{
    (void)param;

    Beep_Tick();

    return Task_Delay(BEEP_TASK_PERIOD_MS);
}

/**
  * @brief  手柄任务：20ms 一次
  * @note   拼帧与校验在串口 DMA 回调里完成（Board/Hardware/bsp_gamepad.c），
  *         这里跑的是 APP 层（User/app_pad.c）：链路维护、解锁状态机、
  *         底盘/机械臂/灯光映射，因此可以安全调用底盘、舵机与灯光接口。
  */
static TaskRet_T Pad_Task(TaskParam_T *param)
{
    (void)param;

    AppPad_Step();

    return Task_Delay(PAD_TASK_PERIOD_MS);
}

/**
  * @brief  姿态任务：20ms 一次
  * @note   读 IMU 与解算都在这里，软件 I2C 一次约 2ms，只能放普通任务。
  *         校准期间本任务只累计陀螺零偏，不输出姿态。
  */
static TaskRet_T Attitude_Task(TaskParam_T *param)
{
    (void)param;

    Attitude_Step();

    return Task_Delay(ATTITUDE_TASK_PERIOD_MS);
}

/**
  * @brief  尾灯任务：20 ms 一次
  * @note   自动模式的闪烁按"拍"计数（20 拍 = 400ms），周期被拖长会直接改变
  *         闪灯频率，所以单独占一个任务，不搭别人的车。
  *         WS2812 发送约 220us 且关中断，函数内部做了颜色去重，稳态下不重发。
  */
static TaskRet_T Light_Task(TaskParam_T *param)
{
    (void)param;

    RearLight_Tick();

    return Task_Delay(LIGHT_TASK_PERIOD_MS);
}

/**
  * @brief  显示任务：100 ms 一次
  * @note   OLED 走软件 SPI，刷一屏要几毫秒，放普通任务里做，
  *         这样不会挤占中断里的控制节拍。
  *         是否重绘由 GUI 自己判断：按键后立即刷，实时页按两拍分频刷。
  */
static TaskRet_T Display_Task(TaskParam_T *param)
{
    (void)param;

    /* LED 心跳与刷屏解耦，保证 500 ms 节奏不被按键事件打乱 */
    s_HeartDiv++;
    if (s_HeartDiv >= HEARTBEAT_DIV)
    {
        s_HeartDiv = 0U;
        LED1_Turn();
    }

    GUI_Step();

    return Task_Delay(DISPLAY_TASK_PERIOD_MS);
}

/* ---------------- 初始化 ---------------- */

/**
  * @brief  建立任务表并完成上电动作
  * @note   此时 TIM7 节拍尚未启动，硬实时任务不会提前执行。
  */
void ProgramTask_Init(void)
{
    /* 上电姿态：机械臂回中（4 关节 0 度、爪子半开），前照灯按参数区默认亮度 */
    Servo_SendCommand(SERVO_BROADCAST_ID, SERVO_INIT, ARM_HOME_TIME_MS);
    Headlight_AllSetBrightness(Param_Get()->headlightDefault);

    /* 上电默认不动电机：保持 Motor_Init() 留下的高阻滑行状态 */
    if (MOTOR_BOOT_PERCENT != 0.0f)
    {
        (void)Motor_SetPercent(MOTOR_A, MOTOR_BOOT_PERCENT);
        (void)Motor_SetPercent(MOTOR_B, MOTOR_BOOT_PERCENT);
    }

    /* 开机打印：COM1/COM4 都是命令控制台 */
    UART_Printf(COM4, "\r\nL150Pro_C30D BSP ready, system clock %lu MHz\r\n",
                (unsigned long)(SystemCoreClock / 1000000UL));
    UART_Printf(COM4, "Arm: center (all 1500us), headlight = %u%%\r\n",
                (unsigned)Param_Get()->headlightDefault);
    UART_Printf(COM4, "Light: rear mode=%s, bright = %u%%\r\n",
                RearLight_ModeName(RearLight_GetMode()),
                (unsigned)RearLight_GetBrightness());
    if (MOTOR_BOOT_PERCENT != 0.0f)
    {
        UART_Printf(COM4, "Motor: A/B = %d%% duty\r\n", (int)MOTOR_BOOT_PERCENT);
    }
    else
    {
        UART_Printf(COM4, "Motor: idle, use motor 0.1 0 to run\r\n");
    }
    UART_Printf(COM4, "Command console: type 'help' for the list.\r\n> ");

    /* 手柄应用层：清解锁状态与速度上限（接收侧已在 Board_Init 里 Gamepad_Init） */
    AppPad_Init();

    /* 普通任务：周期由各自返回值给出，这里只需登记 */
    s_TaskCmd     = Task_Add(Cmd_Task, "Cmd");
    s_TaskFelis   = Task_Add(Felis_Task, "Felis");  /* 脚本执行，与 Cmd 解耦 */
    s_TaskKey     = Task_Add(Key_Task, "Key");
    s_TaskBeep    = Task_Add(Beep_Task, "Beep");
    s_TaskDisplay = Task_Add(Display_Task, "Display");
    s_TaskPad     = Task_Add(Pad_Task, "Pad");
    s_TaskAttitude = Task_Add(Attitude_Task, "Attitude");
    s_TaskLight   = Task_Add(Light_Task, "Light");

#if TASK_USE_HARD_REAL_TIME_TASK
    /* 硬实时任务：必须紧接着设周期，控制块默认周期为 0 */
    s_TaskSafety  = Task_AddHardRealTime(Safety_HardTask, "Safety");
    s_TaskChassis = Task_AddHardRealTime(Chassis_HardTask, "Chassis");

    if (s_TaskSafety != NULL)
    {
        Task_SetHardRealTimePeriod(s_TaskSafety, SAFETY_TASK_PERIOD_MS);
    }
    if (s_TaskChassis != NULL)
    {
        Task_SetHardRealTimePeriod(s_TaskChassis, CHASSIS_TASK_PERIOD_MS);
    }
#endif

    /* MODE 在菜单里当"返回"用，双击使能会让单击必须等双击窗口超时才上报，
       手感发钝；菜单本来也不需要 MODE 双击，这里直接关掉。 */
    KeySM_SetDoubleEnable(Key_GetSm(KEY_MODE), 0U);

    /* 建菜单：上电先停在开机画面，1.5 秒后自动进主菜单 */
    GUI_Init();

    /* 看门狗：喂狗点只有这一个 —— 注册给调度器的 IDLE 钩子。
     * 钩子在 Task_Loop() 判定"所有到期任务都跑完"时触发；
     * 任一任务卡死出不来，钩子就不会被调用，狗自然咬。
     * 不要在别的任务里再调 Watchdog_Feed()，那会让保护失效。 */
    Task_SetIdleCallback(Watchdog_Feed);
}
