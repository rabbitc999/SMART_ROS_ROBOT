/**
  * @file    gui.c
  * @brief   OLED 菜单框架：按键队列、导航栈、菜单滚动、绘制工具
  * @note    页面内容与业务全部在 gui_page.c，本文件只做与业务无关的框架，
  *          新增页面不需要改这里。
  *
  *          刷新节奏：GUI_Step() 由 Display_Task 每 100 ms 调一次。
  *          静态页只在按键后重绘；实时页用 tickRefresh 标记，每两拍重绘一次。
  */

#include <stdio.h>
#include <string.h>

#include "gui.h"
#include "gui_page.h"
#include "bsp_oled.h"
#include "bsp_beep.h"
#include "bsp_param.h"

/* ---------------- 内部类型 ---------------- */

/*
 * 菜单滚动位置。每个菜单页一份，返回上级时保留原来的选中项，
 * 免得来回跳一次就得重新找。
 */
typedef struct __GUI_MenuState_T
{
    uint8_t select;  /* 当前选中项下标 */
    uint8_t start;   /* 列表首行对应哪一项 */
    uint8_t valid;   /* 0 表示还没进过这一页 */
} GUI_MenuState_T;

/* ---------------- 运行时状态 ---------------- */

static GUI_MenuState_T s_Menu[GUI_PAGE_COUNT];

static uint16_t s_CurPage = GUI_PAGE_NONE;
static uint16_t s_Stack[GUI_STACK_DEPTH];
static uint8_t  s_Depth   = 0U;

/* 按键环形队列：头 + 个数，不用尾指针，少一个回绕边界要照顾 */
static GUI_Key_T s_KeyQueue[GUI_KEY_QUEUE_SIZE];
static uint8_t   s_KeyHead  = 0U;
static uint8_t   s_KeyCount = 0U;

static uint8_t s_Dirty = 1U;  /* 1 = 下一拍必须重绘 */
static uint8_t s_Tick  = 0U;  /* 刷新分频计数 */

/* ---------------- 按键队列 ---------------- */

/**
  * @brief  投递一个按键语义
  * @param  key 语义值，GUI_KEY_NONE 会被忽略
  * @retval 无
  * @note   队列满时丢弃新事件而不是覆盖旧的：连击刷屏时宁可少加几格，
  *         也不能把更早的"确认"吃掉，否则会出现按了没反应。
  */
void GUI_KeyPost(GUI_Key_T key)
{
    uint8_t tail;

    if (key == GUI_KEY_NONE)
    {
        return;
    }

    if (s_KeyCount >= GUI_KEY_QUEUE_SIZE)
    {
        return;
    }

    tail = (uint8_t)((s_KeyHead + s_KeyCount) % GUI_KEY_QUEUE_SIZE);
    s_KeyQueue[tail] = key;
    s_KeyCount++;
}

/**
  * @brief  取出一个按键语义
  * @param  key 输出缓冲
  * @retval 1 取到，0 队列为空
  */
static uint8_t GUI_KeyPop(GUI_Key_T *key)
{
    if ((key == NULL) || (s_KeyCount == 0U))
    {
        return 0U;
    }

    *key = s_KeyQueue[s_KeyHead];
    s_KeyHead = (uint8_t)((s_KeyHead + 1U) % GUI_KEY_QUEUE_SIZE);
    s_KeyCount--;

    return 1U;
}

/* ---------------- 页面查找与跳转 ---------------- */

/**
  * @brief  按编号取页面定义
  * @param  page 页面编号
  * @retval 页面定义指针；编号越界或表项全空时返回 NULL
  * @note   全空表项的判据是三个入口都为 NULL，新增页面忘记填表时
  *         不会跑到野指针上，只是显示一张空屏。
  */
static const GUI_PageDef_T *GUI_Page(uint16_t page)
{
    const GUI_PageDef_T *def;

    if (page >= (uint16_t)GUI_PAGE_COUNT)
    {
        return NULL;
    }

    def = &g_GuiPages[page];

    if ((def->title == NULL) && (def->items == NULL) && (def->draw == NULL))
    {
        return NULL;
    }

    return def;
}

/**
  * @brief  切到指定页面并调用其 enter 回调
  * @param  page 目标页面编号
  * @param  arg 页面参数
  * @retval 无
  * @note   不碰导航栈，压栈由 GUI_Goto() / GUI_Replace() 决定。
  */
static void GUI_EnterPage(uint16_t page, uint16_t arg)
{
    const GUI_PageDef_T *def = GUI_Page(page);
    GUI_MenuState_T     *st;

    s_CurPage = page;

    if ((def != NULL) && (def->enter != NULL))
    {
        def->enter(arg);
    }

    /* 菜单页第一次进来时把选中项归零，之后一直保留 */
    if ((def != NULL) && (def->items != NULL))
    {
        st = &s_Menu[page];
        if (st->valid == 0U)
        {
            st->select = 0U;
            st->start  = 0U;
            st->valid  = 1U;
        }
    }

    s_Dirty = 1U;
}

/**
  * @brief  离开当前页面并调用其 leave 回调
  * @retval 无
  */
static void GUI_LeavePage(void)
{
    const GUI_PageDef_T *def = GUI_Page(s_CurPage);

    if ((def != NULL) && (def->leave != NULL))
    {
        def->leave();
    }
}

/**
  * @brief  压栈进入子页
  * @param  page 目标页面
  * @param  arg 页面参数
  * @retval 无
  * @note   栈满时不再压栈但仍会进入，返回时会退到更早的页面，不会卡死。
  */
void GUI_Goto(uint16_t page, uint16_t arg)
{
    if (GUI_Page(page) == NULL)
    {
        return;
    }

    GUI_LeavePage();

    if (s_Depth < GUI_STACK_DEPTH)
    {
        s_Stack[s_Depth] = s_CurPage;
        s_Depth++;
    }

    GUI_EnterPage(page, arg);
}

/**
  * @brief  原地换页，不改变导航栈深度
  * @param  page 目标页面
  * @param  arg 页面参数
  * @retval 无
  * @note   状态监视的三个子页之间用 UP/DOWN 横切，走这个入口，
  *         否则来回切几次就把栈撑满了。
  */
void GUI_Replace(uint16_t page, uint16_t arg)
{
    if (GUI_Page(page) == NULL)
    {
        return;
    }

    GUI_LeavePage();
    GUI_EnterPage(page, arg);
}

/**
  * @brief  弹栈返回上一级
  * @retval 无
  * @note   栈空说明已经在主菜单，什么都不做。
  */
void GUI_Back(void)
{
    if (s_Depth == 0U)
    {
        return;
    }

    GUI_LeavePage();
    s_Depth--;
    GUI_EnterPage(s_Stack[s_Depth], 0U);
}

/**
  * @brief  清栈回到主界面
  * @retval 无
  * @note   任何页面长按 MODE 都能走这条路，等于手机的 Home 键；
  *         标定页这类需要收尾的，清理放在各自的 leave 里。
  */
void GUI_GotoHome(void)
{
    if ((s_CurPage == (uint16_t)GUI_PAGE_HOME) && (s_Depth == 0U))
    {
        s_Dirty = 1U;
        return;
    }

    GUI_LeavePage();
    s_Depth = 0U;
    GUI_EnterPage(GUI_PAGE_HOME, 0U);
}

/**
  * @brief  立即重绘一次
  * @retval 无
  */
void GUI_Invalidate(void)
{
    s_Dirty = 1U;
}

/* ---------------- 绘制工具 ---------------- */

/**
  * @brief  按 8x16 字号估算字符串像素宽度
  * @param  str 字符串，允许中文
  * @retval 像素宽度
  * @note   ASCII 占 8 列，GB2312 双字节汉字占 16 列，与 OLED_ShowStringEx 一致。
  */
static uint16_t GUI_TextWidth(const char *str)
{
    uint16_t width = 0U;

    if (str == NULL)
    {
        return 0U;
    }

    while (*str != '\0')
    {
        if ((uint8_t)(*str) < 0x80U)
        {
            width = (uint16_t)(width + 8U);
            str++;
        }
        else
        {
            width = (uint16_t)(width + 16U);
            str += 2;
        }
    }

    return width;
}

/**
  * @brief  画反白标题栏
  * @param  title 左侧页名，允许中文
  * @param  info  右侧信息（如 "2/6"），传 NULL 表示不显示
  * @retval 无
  * @note   先在黑底上把字画白，再整块反色，等价于黑字白底；
  *         最后把标题栏最底一行熄掉，与下面的列表留出分隔。
  */
void GUI_DrawTitle(const char *title, const char *info)
{
    int16_t x;

    if (title != NULL)
    {
        OLED_ShowStringEx(3, 0, title, OLED_FONT_8X16);
    }

    if (info != NULL)
    {
        x = (int16_t)((int16_t)OLED_WIDTH - 3 - (int16_t)GUI_TextWidth(info));
        if (x > 3)
        {
            OLED_ShowStringEx(x, 0, info, OLED_FONT_8X16);
        }
    }

    OLED_ReverseArea(0, 0, OLED_WIDTH, GUI_TITLE_HEIGHT);

    OLED_DrawLine(0, (int16_t)(GUI_TITLE_HEIGHT - 1U),
                  (int16_t)(OLED_WIDTH - 1U), (int16_t)(GUI_TITLE_HEIGHT - 1U), 0U);
}

/**
  * @brief  画一行列表项
  * @param  row 行号 0~GUI_ROW_COUNT-1
  * @param  text 文字，允许中文
  * @param  highlight 1 = 反白显示（当前选中）
  * @retval 无
  * @note   反白区从 x=4 起、宽 120，左边留出 4 像素黑边，
  *         这样紧贴标题栏的第一行不会和反白的标题栏连成一片。
  */
void GUI_DrawRow(uint8_t row, const char *text, uint8_t highlight)
{
    int16_t y = (int16_t)(GUI_TITLE_HEIGHT + (uint16_t)row * GUI_ROW_HEIGHT);

    if (text != NULL)
    {
        OLED_ShowStringEx(6, y, text, OLED_FONT_8X16);
    }

    if (highlight != 0U)
    {
        OLED_ReverseArea(4, y, (uint8_t)(OLED_WIDTH - 8U), GUI_ROW_HEIGHT);
    }
}

/**
  * @brief  填充一块矩形
  * @param  x y 左上角
  * @param  width height 尺寸
  * @param  on 1 = 点亮，0 = 熄灭
  * @retval 无
  * @note   OLED_DrawRectangle() 的 fill 参数是"点亮/熄灭"而不是"实心/空心"，
  *         fill=0 时走的是描边分支且画的是熄灭点，擦不掉实心块，所以这里自带一份。
  */
void GUI_FillRect(int16_t x, int16_t y, uint8_t width, uint8_t height, uint8_t on)
{
    int16_t row;

    if ((width == 0U) || (height == 0U))
    {
        return;
    }

    for (row = y; row < (int16_t)(y + (int16_t)height); row++)
    {
        OLED_DrawLine(x, row, (int16_t)(x + (int16_t)width - 1), row, on);
    }
}

/**
  * @brief  画矩形边框
  * @param  x y 左上角
  * @param  width height 尺寸
  * @retval 无
  */
void GUI_DrawBorder(int16_t x, int16_t y, uint8_t width, uint8_t height)
{
    int16_t right;
    int16_t bottom;

    if ((width == 0U) || (height == 0U))
    {
        return;
    }

    right  = (int16_t)(x + (int16_t)width - 1);
    bottom = (int16_t)(y + (int16_t)height - 1);

    OLED_DrawLine(x, y, right, y, 1U);
    OLED_DrawLine(x, bottom, right, bottom, 1U);
    OLED_DrawLine(x, y, x, bottom, 1U);
    OLED_DrawLine(right, y, right, bottom, 1U);
}

/**
  * @brief  画百分比进度条
  * @param  x y 左上角
  * @param  width height 外框尺寸
  * @param  percent 0~100，超出自动截断
  * @retval 无
  */
void GUI_DrawBar(int16_t x, int16_t y, uint8_t width, uint8_t height, uint8_t percent)
{
    uint8_t inner;

    if ((width <= 2U) || (height <= 2U))
    {
        return;
    }

    if (percent > 100U)
    {
        percent = 100U;
    }

    inner = (uint8_t)(width - 2U);

    GUI_DrawBorder(x, y, width, height);
    GUI_FillRect((int16_t)(x + 1), (int16_t)(y + 1), inner, (uint8_t)(height - 2U), 0U);

    if (percent > 0U)
    {
        GUI_FillRect((int16_t)(x + 1), (int16_t)(y + 1),
                     (uint8_t)((uint16_t)inner * (uint16_t)percent / 100U),
                     (uint8_t)(height - 2U), 1U);
    }
}

/**
  * @brief  画电池图标
  * @param  x y 左上角
  * @param  percent 电量百分比 0~100
  * @retval 无
  * @note   12x8 外框 + 右侧 2x4 正极，内部按比例填充。总占 14x8，
  *         主界面按 6x8 字号排版时正好卡在两段文字之间。
  */
void GUI_DrawBatteryIcon(int16_t x, int16_t y, uint8_t percent)
{
    uint8_t inner;

    if (percent > 100U)
    {
        percent = 100U;
    }

    GUI_DrawBorder(x, y, 12U, 6U);
    GUI_FillRect((int16_t)(x + 12), (int16_t)(y + 2), 3U, 2U, 1U);

    GUI_FillRect((int16_t)(x + 1), (int16_t)(y + 1), 10U, 4U, 0U);

    inner = (uint8_t)((uint16_t)10U * (uint16_t)percent / 100U);
    if (inner > 0U)
    {
        GUI_FillRect((int16_t)(x + 1), (int16_t)(y + 1), inner, 4U, 1U);
    }
}

/**
  * @brief  画 WiFi 信号强度图标
  * @param  x y 左上角
  * @param  level 亮几格，0~4
  * @retval 无
  * @note   四根递增的竖条，高 2/4/6/8，间距 3，总占 11x8。
  *         不亮的格子也照画（只是灭掉），这样强度变化时图标不会左右跳。
  */
void GUI_DrawWifiIcon(int16_t x, int16_t y, uint8_t level)
{
    uint8_t i;
    uint8_t height;

    if (level > 4U)
    {
        level = 4U;
    }

    for (i = 0U; i < 4U; i++)
    {
        height = (uint8_t)(2U + i * 2U);

        GUI_FillRect((int16_t)(x + (int16_t)i * 3), (int16_t)(y + 8 - height), 2U, height,
                     (i < level) ? 1U : 0U);
    }
}

/**
  * @brief  把浮点数格式化成定点字符串
  * @param  dst 输出缓冲
  * @param  size 缓冲大小
  * @param  value 数值
  * @param  decimals 小数位数 0~4
  * @retval 无
  * @note   裸机没有链接浮点 printf（体积太大），全工程禁止 "%.1f"，
  *         显示浮点一律走这里手工插小数点。
  */
void GUI_FmtFloat(char *dst, uint32_t size, float value, uint8_t decimals)
{
    uint32_t scale = 1U;
    uint8_t  i;
    uint8_t  neg = 0U;
    int32_t  scaled;

    if ((dst == NULL) || (size == 0U))
    {
        return;
    }

    if (decimals > 4U)
    {
        decimals = 4U;
    }

    for (i = 0U; i < decimals; i++)
    {
        scale *= 10U;
    }

    if (value >= 0.0f)
    {
        scaled = (int32_t)(value * (float)scale + 0.5f);
    }
    else
    {
        scaled = (int32_t)(value * (float)scale - 0.5f);
    }

    if (scaled < 0)
    {
        neg    = 1U;
        scaled = -scaled;
    }

    if (decimals == 0U)
    {
        (void)snprintf(dst, size, "%s%ld", (neg != 0U) ? "-" : "", (long)scaled);
        return;
    }

    (void)snprintf(dst, size, "%s%ld.%0*ld",
                   (neg != 0U) ? "-" : "",
                   (long)(scaled / (int32_t)scale),
                   (int)decimals,
                   (long)(scaled % (int32_t)scale));
}

/**
  * @brief  格式化整数，左侧补空格到固定宽度
  * @param  dst 输出缓冲
  * @param  size 缓冲大小
  * @param  value 数值
  * @param  width 最小宽度
  * @retval 无
  */
void GUI_FmtInt(char *dst, uint32_t size, int32_t value, uint8_t width)
{
    if ((dst == NULL) || (size == 0U))
    {
        return;
    }

    (void)snprintf(dst, size, "%*ld", (int)width, (long)value);
}

/* ---------------- 菜单页的框架行为 ---------------- */

/**
  * @brief  修正滚动窗口，保证选中项落在可视的三行之内
  * @param  page 菜单页编号
  * @retval 无
  */
static void GUI_ScrollFix(uint16_t page)
{
    GUI_MenuState_T *st = &s_Menu[page];
    uint8_t          count = g_GuiPages[page].itemCount;
    uint8_t          maxStart;

    if (count == 0U)
    {
        return;
    }

    maxStart = (count > GUI_ROW_COUNT) ? (uint8_t)(count - GUI_ROW_COUNT) : 0U;

    if (st->select < st->start)
    {
        st->start = st->select;
    }

    if (st->select >= (uint8_t)(st->start + GUI_ROW_COUNT))
    {
        st->start = (uint8_t)(st->select - (GUI_ROW_COUNT - 1U));
    }

    if (st->start > maxStart)
    {
        st->start = maxStart;
    }
}

/**
  * @brief  菜单页的按键处理
  * @param  page 菜单页编号
  * @param  key 按键语义
  * @retval 1 需要重绘，0 无动作
  */
static uint8_t GUI_MenuKey(uint16_t page, GUI_Key_T key)
{
    const GUI_PageDef_T *def = &g_GuiPages[page];
    GUI_MenuState_T     *st  = &s_Menu[page];
    const GUI_Item_T    *item;
    uint8_t              count = def->itemCount;

    if (count == 0U)
    {
        return 0U;
    }

    switch (key)
    {
        case GUI_KEY_UP:
            st->select = (st->select == 0U) ? (uint8_t)(count - 1U) : (uint8_t)(st->select - 1U);
            break;

        case GUI_KEY_DOWN:
            st->select = (uint8_t)(((uint8_t)(st->select + 1U) >= count) ? 0U : (uint8_t)(st->select + 1U));
            break;

        case GUI_KEY_ENTER:
            item = &def->items[st->select];
            if (item->page != (uint16_t)GUI_PAGE_NONE)
            {
                GUI_Goto(item->page, item->arg);
            }
            return 1U;

        case GUI_KEY_BACK:
            GUI_Back();
            return 1U;

        default:
            return 0U;
    }

    GUI_ScrollFix(page);

    return 1U;
}

/**
  * @brief  画一个菜单页
  * @param  page 菜单页编号
  * @retval 无
  * @note   标题栏右侧显示"选中项/总数"，代替滚动条：64 像素高只放得下三行，
  *         画滚动条既占宽度又看不清比例。
  */
static void GUI_DrawMenu(uint16_t page)
{
    const GUI_PageDef_T *def = &g_GuiPages[page];
    const GUI_MenuState_T *st = &s_Menu[page];
    char     info[10];
    uint8_t  i;
    uint8_t  line;

    (void)snprintf(info, sizeof(info), "%u/%u",
                   (unsigned)(st->select + 1U), (unsigned)def->itemCount);

    GUI_DrawTitle(def->title, info);

    for (i = 0U; i < GUI_ROW_COUNT; i++)
    {
        line = (uint8_t)(st->start + i);
        if (line >= def->itemCount)
        {
            break;
        }

        GUI_DrawRow(i, def->items[line].label, (line == st->select) ? 1U : 0U);
    }
}

/* ---------------- 按键分发 ---------------- */

/**
  * @brief  操作反馈音
  * @param  cycles 响几声
  * @retval 无
  * @note   参数区把蜂鸣器关掉时这里一律不响，不要在菜单里强行 Beep_Enable()，
  *         那会让 `param` 里的 beepEnable 形同虚设。
  */
static void GUI_BeepFeedback(uint32_t cycles)
{
    if (Param_Get()->beepEnable == 0U)
    {
        return;
    }

    Beep_Enable();
    Beep_Play(30U, 40U, cycles);
}

/**
  * @brief  把按键语义分发给当前页面
  * @param  key 按键语义
  * @retval 1 需要重绘，0 无动作
  * @note   HOME 在所有页面统一处理，页面自己不用管"怎么回主菜单"。
  */
static uint8_t GUI_Dispatch(GUI_Key_T key)
{
    const GUI_PageDef_T *def;

    if (key == GUI_KEY_HOME)
    {
        GUI_GotoHome();
        GUI_BeepFeedback(2U);
        return 1U;
    }

    def = GUI_Page(s_CurPage);
    if (def == NULL)
    {
        return 0U;
    }

    if (def->items != NULL)
    {
        if (GUI_MenuKey(s_CurPage, key) == 0U)
        {
            return 0U;
        }
    }
    else if (def->key != NULL)
    {
        if (def->key(key) == 0U)
        {
            return 0U;
        }
    }
    else if (key == GUI_KEY_BACK)
    {
        /* 没有按键回调的只读页（关于、遥控、磁力计）默认支持返回，
           免得每个纯展示页都要写一个只有一行的 key 函数 */
        GUI_Back();
    }
    else
    {
        return 0U;
    }

    /* 返回不响，其余按键给一声短提示；连击时 Beep_Play 会自己合并，不会叠成一串 */
    if (key != GUI_KEY_BACK)
    {
        GUI_BeepFeedback(1U);
    }

    return 1U;
}

/* ---------------- 对外主循环 ---------------- */

/**
  * @brief  初始化菜单系统
  * @retval 无
  * @note   上电先停在开机画面，由它的 tick 在 1.5 秒后自动跳主菜单。
  */
void GUI_Init(void)
{
    (void)memset(s_Menu, 0, sizeof(s_Menu));

    s_Depth    = 0U;
    s_KeyHead  = 0U;
    s_KeyCount = 0U;
    s_Tick     = 0U;

    s_CurPage = GUI_PAGE_NONE;
    GUI_EnterPage(GUI_PAGE_BOOT, 0U);
}

/**
  * @brief  推进菜单：消费按键、跑页面 tick、按需重绘并刷屏
  * @retval 无
  * @note   重绘判据三选一：按键处理过、页面 tick 要求每拍刷新、外部显式 invalidate。
  */
void GUI_Step(void)
{
    const GUI_PageDef_T *def;
    GUI_Key_T            key;
    uint8_t              redraw = 0U;

    while (GUI_KeyPop(&key) != 0U)
    {
        if (GUI_Dispatch(key) != 0U)
        {
            redraw = 1U;
        }
    }

    s_Tick++;

    /* tick 有可能自己跳页，跳完要重新取当前页的定义 */
    def = GUI_Page(s_CurPage);
    if ((def != NULL) && (def->tick != NULL))
    {
        def->tick();
        def = GUI_Page(s_CurPage);
    }

    if ((def != NULL) && (def->tickRefresh != 0U) &&
        ((uint8_t)(s_Tick % GUI_TICK_REFRESH_DIV) == 0U))
    {
        redraw = 1U;
    }

    if ((redraw == 0U) && (s_Dirty == 0U))
    {
        return;
    }

    s_Dirty = 0U;

    OLED_Clear();

    def = GUI_Page(s_CurPage);
    if (def != NULL)
    {
        if (def->items != NULL)
        {
            GUI_DrawMenu(s_CurPage);
        }
        else if (def->draw != NULL)
        {
            def->draw();
        }
    }

    OLED_Update();
}
