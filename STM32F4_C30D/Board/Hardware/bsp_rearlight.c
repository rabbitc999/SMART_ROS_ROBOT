#include "bsp_rearlight.h"
#include "bsp_ws2812.h"
#include "bsp_chassis.h"
#include "bsp_safety.h"

/*
 * 尾灯（PC7 两颗 WS2812）。两种模式，模式本身存参数区，断电可保持：
 *
 *   OFF     常灭。
 *   AUTO    照搬 H743 工程 Car_LightStateMachine()：
 *           转向（|w| > 0.45 rad/s）打黄灯，倒车（v <= -0.09 m/s）亮红灯，
 *           两者同时出现时转向侧黄、另一侧红；400ms 亮 / 400ms 灭。
 *           急停锁存时两颗常红不闪，当危险警示灯用。
 *   CUSTOM  串口给定的颜色常亮，适合做氛围灯或固定标识。
 *
 * 亮度是独立的一层（0~100%），乘在颜色上，两种模式都受它控制。
 * 上电默认亮度 0，也就是「默认 0% 不亮」，要亮先用 light rear bright 抬起来。
 *
 * 注意：WS2812_WriteAll() 是 DWT 忙等逐位翻转，发送期间关全局中断约 220us，
 * 而 TIM7 节拍只有 1ms —— 所以这里必须去重：颜色没变就不重发。
 * 闪烁模式下每秒最多 2~3 次，不会把底盘节拍顶乱；千万别每拍无条件 WriteAll。
 */

#define REAR_LIGHT_STATE_OFF    0U
#define REAR_LIGHT_STATE_ON     1U

/* 配色与 H743 工程一致：0xFFFF00 黄、0xFF0000 红 */
static const uint8_t s_Yellow[3] = { 255U, 255U,   0U };
static const uint8_t s_Red[3]    = { 255U,   0U,   0U };
static const uint8_t s_Black[3]  = {   0U,   0U,   0U };

/* ---------------- 内部状态 ---------------- */

static RearLightMode_T s_Mode      = REAR_LIGHT_MODE_OFF;
static uint8_t         s_Bright    = 0U;
static uint8_t         s_Color[3]  = { 255U, 0U, 0U };
static uint8_t         s_State     = REAR_LIGHT_STATE_OFF;
static uint8_t         s_BlinkTick = 0U;

/* 上一次真正发出去的颜色，用于避免重复刷新 */
static uint8_t s_Sent[WS2812_PIXEL_NUM][3];
static uint8_t s_SentValid = 0U;

/* ---------------- 内部函数 ---------------- */

/**
  * @brief  按当前亮度百分比缩放一个颜色分量
  * @param  value 原始分量 0~255
  * @retval 缩放后的分量
  */
static uint8_t RearLight_Dim(uint8_t value)
{
    return (uint8_t)(((uint16_t)value * (uint16_t)s_Bright) / 100U);
}

/**
  * @brief  把一组颜色真正刷到 WS2812 上
  * @param  left 左灯 RGB 原始值（未乘亮度）
  * @param  right 右灯 RGB 原始值（未乘亮度）
  * @retval 无
  * @note   颜色与上次相同则直接返回，避免无谓的 220us 关中断；
  *         亮度在这里统一乘进去，调用方只管给「最亮时的颜色」。
  */
static void RearLight_Emit(const uint8_t left[3], const uint8_t right[3])
{
    uint8_t want[WS2812_PIXEL_NUM][3];
    uint8_t changed = (s_SentValid != 0U) ? 0U : 1U;
    uint8_t i;
    uint8_t j;

    want[REAR_LIGHT_LEFT_ID][0]  = RearLight_Dim(left[0]);
    want[REAR_LIGHT_LEFT_ID][1]  = RearLight_Dim(left[1]);
    want[REAR_LIGHT_LEFT_ID][2]  = RearLight_Dim(left[2]);
    want[REAR_LIGHT_RIGHT_ID][0] = RearLight_Dim(right[0]);
    want[REAR_LIGHT_RIGHT_ID][1] = RearLight_Dim(right[1]);
    want[REAR_LIGHT_RIGHT_ID][2] = RearLight_Dim(right[2]);

    for (i = 0U; i < (uint8_t)WS2812_PIXEL_NUM; i++)
    {
        for (j = 0U; j < 3U; j++)
        {
            if (s_Sent[i][j] != want[i][j])
            {
                changed = 1U;
            }
        }
    }

    if (changed == 0U)
    {
        return;
    }

    for (i = 0U; i < (uint8_t)WS2812_PIXEL_NUM; i++)
    {
        WS2812_SetPixel(i, want[i][0], want[i][1], want[i][2]);
        for (j = 0U; j < 3U; j++)
        {
            s_Sent[i][j] = want[i][j];
        }
    }

    s_SentValid = 1U;
    WS2812_WriteAll();
}

/* ---------------- 对外接口 ---------------- */

/**
  * @brief  初始化尾灯
  * @param  无
  * @retval 无
  * @note   依赖 WS2812_Init() 已完成（数据线 PC7 与 DWT 延时）。
  *         初始化后两颗灯全灭、模式为常灭、亮度 0，等 Param_Apply() 下发参数。
  */
void RearLight_Init(void)
{
    s_Mode      = REAR_LIGHT_MODE_OFF;
    s_Bright    = 0U;
    s_Color[0]  = 255U;
    s_Color[1]  = 0U;
    s_Color[2]  = 0U;
    s_State     = REAR_LIGHT_STATE_OFF;
    s_BlinkTick = 0U;
    s_SentValid = 0U;

    Memory_Set(s_Sent, 0U, sizeof(s_Sent));

    WS2812_Clear();

    s_SentValid = 1U; /* 刚清过屏，缓存里就是全 0 */
}

/**
  * @brief  尾灯自动模式状态机，20ms 调用一次
  * @param  无
  * @retval 无
  * @note   转向/倒车取的是底盘目标速度而不是实测速度：刹车灯要跟着指令亮，
  *         不能等车真的走起来才亮。目标速度为 0 时立即灭灯并复位闪烁相位。
  */
void RearLight_Tick(void)
{
    const uint8_t *left  = s_Black;
    const uint8_t *right = s_Black;
    float          linear;
    float          angular;
    int8_t         turnDir;
    uint8_t        back;

    if (s_Mode == REAR_LIGHT_MODE_OFF)
    {
        s_State     = REAR_LIGHT_STATE_OFF;
        s_BlinkTick = 0U;
        RearLight_Emit(s_Black, s_Black);
        return;
    }

    if (s_Mode == REAR_LIGHT_MODE_CUSTOM)
    {
        RearLight_Emit(s_Color, s_Color);
        return;
    }

    /* ---- 自动模式 ---- */

    /* 急停锁存：两颗常红不闪，比闪烁更醒目，也不受亮度以外的东西影响 */
    if (Safety_IsEstopped() != 0U)
    {
        s_State     = REAR_LIGHT_STATE_ON;
        s_BlinkTick = 0U;
        RearLight_Emit(s_Red, s_Red);
        return;
    }

    angular = Chassis_GetTargetAngular();
    linear  = Chassis_GetTargetLinear();

    if (angular > REAR_LIGHT_TURN_RPS)
    {
        turnDir = 1;          /* 逆时针，左转 */
    }
    else if (angular < -REAR_LIGHT_TURN_RPS)
    {
        turnDir = -1;         /* 顺时针，右转 */
    }
    else
    {
        turnDir = 0;
    }

    back = (linear <= REAR_LIGHT_BACK_MPS) ? 1U : 0U;

    /* 既不转向也不倒车：立即熄灭，闪烁相位归零，下次触发从灭开始 */
    if ((turnDir == 0) && (back == 0U))
    {
        s_State     = REAR_LIGHT_STATE_OFF;
        s_BlinkTick = 0U;
        RearLight_Emit(s_Black, s_Black);
        return;
    }

    s_BlinkTick++;
    if (s_BlinkTick >= REAR_LIGHT_BLINK_TICKS)
    {
        s_BlinkTick = 0U;
        s_State = (s_State == REAR_LIGHT_STATE_ON) ? REAR_LIGHT_STATE_OFF : REAR_LIGHT_STATE_ON;
    }

    if (s_State != REAR_LIGHT_STATE_ON)
    {
        RearLight_Emit(s_Black, s_Black);
        return;
    }

    if (turnDir > 0)
    {
        left  = s_Yellow;
        right = (back != 0U) ? s_Red : s_Black;
    }
    else if (turnDir < 0)
    {
        right = s_Yellow;
        left  = (back != 0U) ? s_Red : s_Black;
    }
    else
    {
        left  = s_Red;
        right = s_Red;
    }

    RearLight_Emit(left, right);
}

/**
  * @brief  设置尾灯模式
  * @param  mode 目标模式
  * @retval 无
  * @note   立即按新模式刷新一次，不用等下一个 20ms 节拍；越界值忽略。
  */
void RearLight_SetMode(RearLightMode_T mode)
{
    if ((uint8_t)mode > (uint8_t)REAR_LIGHT_MODE_CUSTOM)
    {
        return;
    }

    s_Mode      = mode;
    s_State     = REAR_LIGHT_STATE_OFF;
    s_BlinkTick = 0U;

    RearLight_Tick();
}

/**
  * @brief  获取后照灯当前工作模式
  * @return 当前工作模式
  */
RearLightMode_T RearLight_GetMode(void)
{
    return s_Mode;
}

/**
  * @brief  设置尾灯亮度
  * @param  percent 0~100，大于 100 按 100 处理
  * @retval 无
  * @note   亮度乘在颜色上，0 等于全灭；改完立即刷新。
  */
void RearLight_SetBrightness(uint8_t percent)
{
    if (percent > REAR_LIGHT_BRIGHT_MAX)
    {
        percent = REAR_LIGHT_BRIGHT_MAX;
    }

    s_Bright = percent;

    RearLight_Tick();
}

/**
  * @brief  获取后照灯亮度百分比
  * @return 亮度百分比，0~100
  */
uint8_t RearLight_GetBrightness(void)
{
    return s_Bright;
}

/**
  * @brief  设置自定义模式的颜色
  * @param  r/g/b 各分量 0~255（最亮时的颜色，实际亮度再乘百分比）
  * @retval 无
  * @note   只改颜色，不自动切模式；切模式请用 RearLight_SetMode()。
  */
void RearLight_SetColor(uint8_t r, uint8_t g, uint8_t b)
{
    s_Color[0] = r;
    s_Color[1] = g;
    s_Color[2] = b;

    RearLight_Tick();
}

/**
  * @brief  读取当前颜色分量
  * @param  r 输出：红色分量
  * @param  g 输出：绿色分量
  * @param  b 输出：蓝色分量
  * @return 无返回值
  */
void RearLight_GetColor(uint8_t *r, uint8_t *g, uint8_t *b)
{
    if ((r == NULL) || (g == NULL) || (b == NULL))
    {
        return;
    }

    *r = s_Color[0];
    *g = s_Color[1];
    *b = s_Color[2];
}

/**
  * @brief  把后照灯模式转换为中文名称
  * @param  mode 目标模式
  * @return 模式对应的名称字符串
  */
const char *RearLight_ModeName(RearLightMode_T mode)
{
    switch (mode)
    {
        case REAR_LIGHT_MODE_OFF:
            return "off";

        case REAR_LIGHT_MODE_AUTO:
            return "auto";

        case REAR_LIGHT_MODE_CUSTOM:
            return "custom";

        default:
            return "?";
    }
}

/**
  * @brief  解析模式名
  * @param  text 待解析文本，off / auto / custom，不区分大小写
  * @param  mode 解析结果输出
  * @retval 1-解析成功，0-不认识
  */
uint8_t RearLight_ParseMode(const char *text, RearLightMode_T *mode)
{
    static const char *const names[3] = { "off", "auto", "custom" };
    uint8_t i;

    if ((text == NULL) || (mode == NULL))
    {
        return 0U;
    }

    for (i = 0U; i < 3U; i++)
    {
        if (String_CompareWithoutCase(text, names[i], 8U) == 0)
        {
            *mode = (RearLightMode_T)i;
            return 1U;
        }
    }

    return 0U;
}
