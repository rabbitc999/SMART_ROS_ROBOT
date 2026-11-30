/**
  * @file    app_pad.c
  * @brief   手柄遥控的应用层：解锁状态机 + 底盘/机械臂/灯光映射
  * @note    接收、拼帧与快照发布在 Board/Hardware/bsp_gamepad.c，本文件只消费快照。
  *          每 20 ms 由 Pad_Task 调一次 AppPad_Step()。
  *
  *          为什么这些逻辑不写在驱动里：驱动只该回答「手柄现在是什么状态」，
  *          不该回答「按这个键车要做什么」。后者是车辆行为，跟着整车走，
  *          换接收源（PS2、上位机转发）时不应该重写一遍。
  */

#include "app_pad.h"

/* ---------------- 应用层状态 ---------------- */

static AppPadMode_T s_Mode = APP_PAD_MODE_NO_LINK;
static uint16_t     s_LastKeys;      /* 上一拍按键位图，用于取按下边沿 */
static uint32_t     s_ArmedTick;     /* 按下 SELECT 的时刻 */
static float        s_MaxLinear  = PAD_DEFAULT_MAX_LINEAR;
static float        s_MaxAngular = PAD_DEFAULT_MAX_ANGULAR;
static float        s_TargetLinear;
static float        s_TargetAngular;
static uint8_t      s_IsMoving;      /* 上一拍是否下发过非零速度 */
static uint8_t      s_NeedCenter;    /* 刚解锁，要求摇杆回中一次才接管 */

/* 机械臂遥控目标。只在遥控期间维护，退出后不再改动，机械臂停在原地 */
static float        s_ArmX;          /* 末端 x 目标，mm */
static float        s_ArmZ;          /* 末端 z 目标，mm */
static uint8_t      s_ArmLoaded;     /* 0 = 本轮遥控还没从当前位姿取初值 */
static uint32_t     s_ArmTick;       /* 上一次 x/z 步进的时刻 */
static uint32_t     s_WristTick;     /* 上一次爪旋转步进的时刻 */
static uint32_t     s_GripperTick;   /* 上一次夹爪下发的时刻 */
static uint32_t     s_LightTick;     /* 上一次前照灯步进的时刻 */

/* ---------------- 内部函数声明 ---------------- */

static float   AppPad_MapAxis(uint8_t value, float maxValue);
static uint8_t AppPad_AxisInDeadzone(uint8_t value);
static float   AppPad_ClampF(float value, float low, float high);
static void    AppPad_StopMotion(void);
static void    AppPad_ApplyControl(const GamepadState_T *state);
static void    AppPad_ApplyArmAndLight(const GamepadState_T *state, uint32_t now);

/**
  * @brief  判断单轴是否落在中位死区内
  * @param  value 原始值 0~255，中位 128
  * @retval 1 在死区内（视为回中）
  * @note   与 AppPad_MapAxis 用同一套中位与死区常数，避免两处判据不一致
  */
static uint8_t AppPad_AxisInDeadzone(uint8_t value)
{
    int32_t delta = (int32_t)value - (int32_t)GAMEPAD_AXIS_CENTER;

    return (uint8_t)((delta >= -(int32_t)PAD_AXIS_DEADZONE) &&
                     (delta <= (int32_t)PAD_AXIS_DEADZONE));
}

/**
  * @brief  把单轴原始值换算成带死区的比例值
  * @param  value 原始值 0~255，中位 128
  * @param  maxValue 满行程对应的输出量
  * @retval 死区内为 0，死区外按剩余行程线性归一化
  * @note   死区外的行程重新拉伸到满量程，推到底正好是 maxValue，
  *         这样死区不会让最大速度变小
  */
static float AppPad_MapAxis(uint8_t value, float maxValue)
{
    int32_t delta = (int32_t)value - (int32_t)GAMEPAD_AXIS_CENTER;
    float   ratio;

    if ((delta >= -(int32_t)PAD_AXIS_DEADZONE) && (delta <= (int32_t)PAD_AXIS_DEADZONE))
    {
        return 0.0f;
    }

    if (delta > 0)
    {
        ratio = (float)(delta - (int32_t)PAD_AXIS_DEADZONE) /
                (float)(255 - GAMEPAD_AXIS_CENTER - PAD_AXIS_DEADZONE);
    }
    else
    {
        ratio = (float)(delta + (int32_t)PAD_AXIS_DEADZONE) /
                (float)(GAMEPAD_AXIS_CENTER - PAD_AXIS_DEADZONE);
    }

    return ratio * maxValue;
}

/**
  * @brief  把浮点数夹到闭区间
  * @param  value 输入值
  * @param  low 下限
  * @param  high 上限
  * @retval 夹紧后的值
  * @note   不做 NaN 防护：四个输入都来自常量与实测位姿，不会出 NaN
  */
static float AppPad_ClampF(float value, float low, float high)
{
    if (value < low)
    {
        return low;
    }
    if (value > high)
    {
        return high;
    }
    return value;
}

/**
  * @brief  停车并记录当前不再运动
  * @param  无
  * @retval 无
  * @note   只在「上一拍还在动」时调用 Chassis_Stop()，避免每拍重复写电机；
  *         遥控松手回中属于正常操作，不应该反复冲击电机驱动。
  */
static void AppPad_StopMotion(void)
{
    s_TargetLinear  = 0.0f;
    s_TargetAngular = 0.0f;

    if (s_IsMoving != 0U)
    {
        s_IsMoving = 0U;
        Chassis_Stop();
    }
}

/**
  * @brief  把一份手柄状态换算成底盘速度并下发
  * @param  state 手柄状态
  * @retval 无
  * @note   摇杆是连续量：左摇杆前后管线速度，右摇杆左右管角速度。
  *         X 键刹车、B 键油门是开关量，优先级高于摇杆：刹车 > 油门 > 摇杆。
  *         扳机已经让给机械臂 x/z，不再参与底盘。
  */
static void AppPad_ApplyControl(const GamepadState_T *state)
{
    float   linear;
    float   angular;
    uint8_t brake;
    uint8_t throttle;

    brake    = ((state->keys & GAMEPAD_KEY_X) != 0U) ? 1U : 0U;
    throttle = ((state->keys & GAMEPAD_KEY_B) != 0U) ? 1U : 0U;

    /* ly 减小表示前推，取负号换成「前进为正」；rx 增大表示右推，
       右转是顺时针，与逆时针为正的约定相反，同样取负号 */
    linear  = -AppPad_MapAxis(state->ly, s_MaxLinear);
    angular = -AppPad_MapAxis(state->rx, s_MaxAngular);

    /* 刹车按住时连角速度一起清零：原地拧转也算在动，
       手持遥控的第一反应是「按住 X 让车停住」，不该还留着转向 */
    if (brake != 0U)
    {
        AppPad_StopMotion();
        return;
    }

    /* 油门按住即按上限前进，不做渐进：手柄按键没有行程，
       想慢就用左摇杆，油门是给「一直往前冲」用的 */
    if (throttle != 0U)
    {
        linear = s_MaxLinear;
    }

    s_TargetLinear  = linear;
    s_TargetAngular = angular;

    if ((linear == 0.0f) && (angular == 0.0f))
    {
        AppPad_StopMotion();
        return;
    }

    Chassis_SetVelocity(linear, angular);
    s_IsMoving = 1U;
}

/**
  * @brief  把按键与扳机换算成机械臂、夹爪与前照灯动作
  * @param  state 手柄状态
  * @param  now 当前毫秒时刻
  * @retval 无
  * @note   只在遥控生效（ACTIVE）时调用。全部是「按住连续步进」而不是边沿触发：
  *         松开即停，丢一帧也不会多走一截。
  *         x/z 目标只在 Arm_MoveTo 成功后才更新：解不出来的方向停在原地，
  *         换个方向还能继续走，不会把目标累积成一个越解越远的点。
  *         后照灯刻意不在这里 —— 它由 bsp_rearlight 的 auto 模式按车速与转向自己刷，
  *         遥控再插一脚会和刹车灯、转向灯抢同一个像素。
  */
static void AppPad_ApplyArmAndLight(const GamepadState_T *state, uint32_t now)
{
    float    nextX;
    float    nextZ;
    float    wrist;
    uint8_t  gripper;
    uint8_t  gripperNext;
    uint8_t  bright;
    uint16_t keyLR;

    /* 本轮遥控第一次进来时以当前位姿为起点，之后只维护目标值 */
    if (s_ArmLoaded == 0U)
    {
        Arm_GetPose(&s_ArmX, &s_ArmZ, NULL);
        s_ArmLoaded   = 1U;
        s_ArmTick     = now;
        s_WristTick   = now;
        s_GripperTick = now;
        s_LightTick   = now;
    }

    /* ---- 末端 x / z：LT/LB 管 x，RT/RB 管 z，每 100 ms 走 1 mm ----
       1 mm 比舵机分辨率还细：弧长上 1 mm 对应零点几度，实际是按最短路径连续
       逼近目标，按住不放就是 10 mm/s。每次 Arm_MoveTo 都带 ARM_MOVE_MS(300 ms)
       平滑，新目标每 100 ms 覆盖一次，所以手感和「每 300 ms 走到位」差不多。 */
    if ((now - s_ArmTick) >= PAD_ARM_STEP_MS)
    {
        nextX = s_ArmX;
        nextZ = s_ArmZ;

        if (state->lt > PAD_TRIGGER_THRESHOLD)
        {
            nextX -= PAD_ARM_STEP_MM;
        }
        if ((state->keys & GAMEPAD_KEY_LB) != 0U)
        {
            nextX += PAD_ARM_STEP_MM;
        }
        if (state->rt > PAD_TRIGGER_THRESHOLD)
        {
            nextZ -= PAD_ARM_STEP_MM;
        }
        if ((state->keys & GAMEPAD_KEY_RB) != 0U)
        {
            nextZ += PAD_ARM_STEP_MM;
        }

        if ((nextX != s_ArmX) || (nextZ != s_ArmZ))
        {
            /* 先夹到编辑范围，省得每步都让逆解去试一个必然失败的坐标；
               夹到边界后继续按同一方向，目标不再变化，等于原地不动 */
            nextX = AppPad_ClampF(nextX, ARM_X_MIN_MM, ARM_X_MAX_MM);
            nextZ = AppPad_ClampF(nextZ, ARM_Z_MIN_MM, ARM_Z_MAX_MM);

            if (Arm_MoveTo(nextX, nextZ) == ARM_OK)
            {
                s_ArmX = nextX;
                s_ArmZ = nextZ;
            }
        }

        s_ArmTick = now;
    }

    /* ---- 爪旋转：方向键左右，基准实时取当前腕角（逆解每步都会改它） ---- */
    if ((now - s_WristTick) >= PAD_WRIST_STEP_MS)
    {
        keyLR = (uint16_t)(state->keys & (GAMEPAD_KEY_LEFT | GAMEPAD_KEY_RIGHT));
        if (keyLR != 0U)
        {
            Arm_GetAngles(NULL, NULL, &wrist);

            if ((keyLR & GAMEPAD_KEY_LEFT) != 0U)
            {
                wrist -= PAD_WRIST_STEP_DEG;
            }
            if ((keyLR & GAMEPAD_KEY_RIGHT) != 0U)
            {
                wrist += PAD_WRIST_STEP_DEG;
            }

            wrist = AppPad_ClampF(wrist, ARM_TH3_MIN, ARM_TH3_MAX);
            (void)Arm_SetWrist(wrist);
        }

        s_WristTick = now;
    }

    /* ---- 夹爪：A 松动（置 0 %）、Y 夹取（置 75 %），一步到位不做步进 ----
       夹爪只有两个稳定用途（张开到最大、夹到底），中间值没有意义；
       要停在中间只有 arm grip <百分比> 命令和菜单那条路。
       按键是按住型：按住 Y 就一直发 75 %，与当前值相同就不重复写舵机。 */
    if ((now - s_GripperTick) >= PAD_GRIPPER_STEP_MS)
    {
        if ((state->keys & (GAMEPAD_KEY_A | GAMEPAD_KEY_Y)) != 0U)
        {
            gripper     = Arm_GetGripper();
            gripperNext = gripper;

            if ((state->keys & GAMEPAD_KEY_Y) != 0U)
            {
                gripperNext = ARM_GRIPPER_MAX;
            }
            if ((state->keys & GAMEPAD_KEY_A) != 0U)
            {
                gripperNext = ARM_GRIPPER_MIN;
            }

            if (gripperNext != gripper)
            {
                Arm_SetGripper(gripperNext);
            }
        }

        s_GripperTick = now;
    }

    /* ---- 前照灯：方向键上下调亮度，0 % 即灭，两路同调 ---- */
    if ((now - s_LightTick) >= PAD_LIGHT_STEP_MS)
    {
        if ((state->keys & (GAMEPAD_KEY_UP | GAMEPAD_KEY_DOWN)) != 0U)
        {
            bright = Headlight_GetBrightness(0U);

            if ((state->keys & GAMEPAD_KEY_UP) != 0U)
            {
                bright = (uint8_t)(((bright + PAD_LIGHT_STEP_PCT) > HEADLIGHT_BRIGHTNESS_MAX)
                                        ? HEADLIGHT_BRIGHTNESS_MAX
                                        : (bright + PAD_LIGHT_STEP_PCT));
            }
            if ((state->keys & GAMEPAD_KEY_DOWN) != 0U)
            {
                bright = (uint8_t)((bright > PAD_LIGHT_STEP_PCT)
                                        ? (bright - PAD_LIGHT_STEP_PCT)
                                        : 0U);
            }

            Headlight_AllSetBrightness(bright);
        }

        s_LightTick = now;
    }
}

/**
  * @brief  初始化应用层状态
  * @param  无
  * @retval 无
  * @note   只清本层变量；接收侧由 Gamepad_Init() 负责，两者互不依赖调用顺序，
  *         但都要在 ProgramTask_Init() 之前完成
  */
void AppPad_Init(void)
{
    s_Mode          = APP_PAD_MODE_NO_LINK;
    s_LastKeys      = 0U;
    s_ArmedTick     = 0U;
    s_MaxLinear     = PAD_DEFAULT_MAX_LINEAR;
    s_MaxAngular    = PAD_DEFAULT_MAX_ANGULAR;
    s_TargetLinear  = 0.0f;
    s_TargetAngular = 0.0f;
    s_IsMoving      = 0U;
    s_NeedCenter    = 0U;

    s_ArmX        = 0.0f;
    s_ArmZ        = 0.0f;
    s_ArmLoaded   = 0U;
    s_ArmTick     = 0U;
    s_WristTick   = 0U;
    s_GripperTick = 0U;
    s_LightTick   = 0U;
}

/**
  * @brief  手柄任务主体：每 20 ms 一次
  * @param  无
  * @retval 无
  * @note   先无条件调 Gamepad_Poll()：它负责读走 COM2 的 RX FIFO（该口没有别的
  *         消费者，积满后底层不再触发回调），顺带做链路超时判定。
  *         只有遥控生效时才往底盘、舵机、前照灯下发。
  */
void AppPad_Step(void)
{
    GamepadState_T state;
    uint32_t       now;
    uint16_t       edge;

    now = HAL_GetTick();

    /* 链路维护：不管解没解锁都要做，否则 FIFO 会堵死 */
    if (Gamepad_Poll() == 0U)
    {
        s_Mode     = APP_PAD_MODE_NO_LINK;
        s_LastKeys = 0U;
        AppPad_StopMotion();
        return;
    }

    if (Gamepad_GetState(&state) == 0U)
    {
        s_Mode = APP_PAD_MODE_NO_LINK;
        AppPad_StopMotion();
        return;
    }

    /* 有数据但还没解锁：把状态从 NO_LINK 拉回 IDLE。
       少了这一步，链路明明通了，pad 仍会显示「无数据」，也无法提示待解锁。 */
    if (s_Mode == APP_PAD_MODE_NO_LINK)
    {
        s_Mode = APP_PAD_MODE_IDLE;
    }

    /* ---- 取按下边沿：15 个键都靠这一份位图判断 ---- */
    edge       = (uint16_t)(state.keys & (uint16_t)(~s_LastKeys));
    s_LastKeys = state.keys;

    /* ---- 解锁：单击 SELECT 开窗，窗口内前推左摇杆才真正接管 ---- */
    if ((edge & GAMEPAD_KEY_SELECT) != 0U)
    {
        s_ArmedTick = now;
        if (s_Mode == APP_PAD_MODE_ACTIVE)
        {
            /* 已在遥控中再按 SELECT：视为取消，交还控制权 */
            AppPad_Disable();
        }
        else
        {
            s_Mode = APP_PAD_MODE_ARMED;
        }
    }

    if ((s_Mode == APP_PAD_MODE_ARMED) && ((now - s_ArmedTick) > PAD_UNLOCK_WINDOW_MS))
    {
        s_Mode = APP_PAD_MODE_IDLE;
    }

    if ((s_Mode == APP_PAD_MODE_ARMED) && (state.ly < PAD_FORWARD_THRESHOLD))
    {
        s_Mode       = APP_PAD_MODE_ACTIVE;
        s_NeedCenter = 1U;   /* 解锁的前推动作本身就在行程上，要求先松手回中 */
    }

    /* ---- START：与 SELECT 一样立刻退出遥控并停车 ----
       B 键已经让给油门，退出改由 SELECT（生效后再按一次）与 START 承担；
       RC500 第三个横键是 HOME，BT10 不上报，等于不存在。 */
    if ((edge & GAMEPAD_KEY_START) != 0U)
    {
        AppPad_Disable();
        return;
    }

    if (s_Mode != APP_PAD_MODE_ACTIVE)
    {
        if (s_Mode == APP_PAD_MODE_IDLE)
        {
            /* 有数据但没解锁：只保证车不动 */
            AppPad_StopMotion();
        }
        return;
    }

    /* 安全闸关闭（使能开关拨 OFF 或急停锁存）时立刻交还控制权。
       留在 ACTIVE 只"不下发"是不够的：安全恢复的那一拍会按摇杆当前位置
       直接下发速度，而人这时候手往往还压在摇杆上。
       退回 IDLE 之后要重新 SELECT 解锁，多一道显式确认。 */
    if (Safety_IsMotorEnabled() == 0U)
    {
        AppPad_StopMotion();
        s_Mode       = APP_PAD_MODE_IDLE;
        s_NeedCenter = 1U;
        return;
    }

    /* 刚解锁这一拍要求摇杆回中。解锁动作就是前推左摇杆，不拦一下的话
       解锁瞬间车会按当前推杆量直接走起来，第一次上手基本接不住。 */
    if (s_NeedCenter != 0U)
    {
        if ((AppPad_AxisInDeadzone(state.ly) != 0U) &&
            (AppPad_AxisInDeadzone(state.rx) != 0U))
        {
            s_NeedCenter = 0U;
        }
        else
        {
            AppPad_StopMotion();
            return;
        }
    }

    /* 校准期间不插手，避免和标定状态机抢电机 */
    if (Chassis_IsCalibrating() != 0U)
    {
        AppPad_StopMotion();
        return;
    }

    AppPad_ApplyControl(&state);
    AppPad_ApplyArmAndLight(&state, now);
}

/**
  * @brief  取当前遥控状态
  * @param  无
  * @retval APP_PAD_MODE_* 之一
  */
AppPadMode_T AppPad_GetMode(void)
{
    return s_Mode;
}

/**
  * @brief  遥控是否正在生效
  * @param  无
  * @retval 1 生效中
  */
uint8_t AppPad_IsEnabled(void)
{
    return (uint8_t)(s_Mode == APP_PAD_MODE_ACTIVE);
}

/**
  * @brief  是否要求摇杆先回中
  * @param  无
  * @retval 1 已解锁但还没回中
  */
uint8_t AppPad_NeedCenter(void)
{
    return s_NeedCenter;
}

/**
  * @brief  退出遥控并停车
  * @param  无
  * @retval 无
  * @note   链路还在就回 IDLE（可再次解锁），链路没了回 NO_LINK。
  *         机械臂停手但保持姿势，清掉初值标记，下次解锁按那时的实际位姿重新起步。
  */
void AppPad_Disable(void)
{
    s_Mode       = (Gamepad_IsLinkAlive() != 0U) ? APP_PAD_MODE_IDLE : APP_PAD_MODE_NO_LINK;
    s_NeedCenter = 1U;
    AppPad_StopMotion();

    s_ArmLoaded = 0U;
}

/**
  * @brief  设置遥控速度上限
  * @param  linearMps 线速度上限 m/s
  * @param  angularRps 角速度上限 rad/s
  * @retval 无
  * @note   只改上限，不下发任何速度；实际下发时仍受底盘自身的限幅约束
  */
void AppPad_SetSpeedLimit(float linearMps, float angularRps)
{
    if (linearMps > 0.0f)
    {
        s_MaxLinear = linearMps;
    }

    if (angularRps > 0.0f)
    {
        s_MaxAngular = angularRps;
    }
}

/**
  * @brief  取线速度上限
  * @param  无
  * @retval m/s
  */
float AppPad_GetMaxLinear(void)
{
    return s_MaxLinear;
}

/**
  * @brief  取角速度上限
  * @param  无
  * @retval rad/s
  */
float AppPad_GetMaxAngular(void)
{
    return s_MaxAngular;
}

/**
  * @brief  取上一拍下发的线速度
  * @param  无
  * @retval m/s
  */
float AppPad_GetTargetLinear(void)
{
    return s_TargetLinear;
}

/**
  * @brief  取上一拍下发的角速度
  * @param  无
  * @retval rad/s
  */
float AppPad_GetTargetAngular(void)
{
    return s_TargetAngular;
}
