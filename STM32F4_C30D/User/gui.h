#ifndef __GUI_H
#define __GUI_H

#include "bsp_system.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * OLED 菜单系统（APP 层）
 *
 * 一、分工
 *    gui.c      框架：按键队列、导航栈、菜单滚动、标题栏/列表/进度条绘制工具
 *    gui_page.c 业务：页面表、菜单项表、各页面绘制与按键处理、参数表
 *
 * 二、布局（128x64，8x16 字号）
 *    标题栏  y = 0..15  反白，左侧中文页名，右侧 "选中项/总数"
 *    列表行  y = 16/32/48  每行 16 像素，选中行反白
 *    64 像素只放得下三行列表，超过三行自动滚动（选中项始终在可视区）。
 *
 * 三、按键
 *    UP / DOWN   菜单页移动选择，编辑页加减数值，状态页切换同类页面
 *    ENTER       进入子页 / 开始编辑 / 提交编辑 / 执行动作
 *    BACK(MODE)  返回上一级，编辑页等于放弃修改
 *    HOME(MODE 长按)  清栈回到主菜单，任何页面都能一键脱身
 *
 * 四、页面流转
 *    BOOT（开机画面）-> HOME（主界面）-> MAIN（主菜单）-> 各功能页
 *    从任何页面长按 MODE 都直接回 HOME，等于手机的 Home 键。
 *
 * 五、刷新
 *    GUI_Step() 由 Display_Task 每 100 ms 调用一次。静态页只在按键后重绘；
 *    实时页（姿态、距离、标定进度）用 tickRefresh 标记，每两拍重绘一次。
 */

/* ---------------- 布局常量 ---------------- */

#define GUI_ROW_HEIGHT          16U  /* 一行 8x16 字的高度 */
#define GUI_ROW_COUNT           3U   /* 标题栏之外能放下的行数 */
#define GUI_TITLE_HEIGHT        16U  /* 反白标题栏高度 */

#define GUI_STACK_DEPTH         6U   /* 导航栈深度 */
#define GUI_KEY_QUEUE_SIZE      8U   /* 按键队列深度 */

/*
 * 实时页面重绘分频。
 * 软件 SPI 刷满一屏 1024 字节，耗时随主频变化，100 ms 一拍直接重绘偏紧；
 * 两拍（200 ms）一次既能看清数值变化，又不会挤占主循环。
 */
#define GUI_TICK_REFRESH_DIV    2U

/* ---------------- 页面编号 ---------------- */

/*
 * 顺序即 s_Pages[] 的下标，新增页面只需在这里加一项并补一条表项，
 * 未填写的表项会退化成空页（title == NULL），不会越界。
 */
typedef enum __GUI_PageId_T
{
    GUI_PAGE_NONE = 0,        /* 空页，用作"不跳转"的标记 */

    GUI_PAGE_BOOT,            /* 开机画面，1.5 秒或任意键后进主界面 */

    GUI_PAGE_HOME,            /* 主界面：版本、电池、姿态；ENTER 进菜单 */

    GUI_PAGE_MAIN,            /* 主菜单 */

    GUI_PAGE_STATUS_IMU,      /* 状态监视：姿态角 */
    GUI_PAGE_STATUS_DIST,     /* 状态监视：前后距离 */
    GUI_PAGE_STATUS_CHASSIS,  /* 状态监视：底盘速度与里程 */

    GUI_PAGE_PARAM_MENU,      /* 参数设置菜单 */
    GUI_PAGE_PARAM_DEADZONE,  /* 死区标定值 */
    GUI_PAGE_PARAM_SPEED,     /* 速度环与里程计 */
    GUI_PAGE_PARAM_OUTPUT,    /* 输出与方向 */
    GUI_PAGE_PARAM_EDIT,      /* 通用数值编辑页，arg 为参数表下标 */

    GUI_PAGE_CALIB_MENU,      /* 标定菜单 */
    GUI_PAGE_CALIB_IMU,       /* 陀螺零偏校准 */
    GUI_PAGE_CALIB_CHASSIS,   /* 底盘速度环标定 */
    GUI_PAGE_CALIB_MAG,       /* 磁力计状态与探测 */

    GUI_PAGE_ARM_MENU,        /* 机械臂菜单 */
    GUI_PAGE_ARM_XZ,          /* 末端 x/z 坐标，arg 0=X 1=Z */
    GUI_PAGE_ARM_GRIPPER,     /* 爪子开合 */
    GUI_PAGE_ARM_SPIN,        /* 爪子旋转（腕关节 ID4） */
    GUI_PAGE_ARM_ACTION,      /* 回中，带二次确认 */

    GUI_PAGE_SYS_MENU,        /* 系统信息菜单 */
    GUI_PAGE_SYS_ABOUT,       /* 版本与时钟 */
    GUI_PAGE_SYS_STORAGE,     /* 参数存储 */
    GUI_PAGE_SYS_PAD,         /* 遥控状态 */
    GUI_PAGE_BEEP,            /* 蜂鸣器开关 */

    GUI_PAGE_CONFIRM,         /* 通用二次确认页，arg 为动作编号 */

    GUI_PAGE_COUNT
} GUI_PageId_T;

/* ---------------- 按键语义 ---------------- */

/*
 * 与物理按键解耦：App_KeyPoll() 负责把 Key_Is*() 翻译成这五个语义，
 * 菜单内部只认语义，不直接碰按键驱动。
 */
typedef enum __GUI_Key_T
{
    GUI_KEY_NONE = 0,
    GUI_KEY_UP,     /* 上移 / 加值 */
    GUI_KEY_DOWN,   /* 下移 / 减值 */
    GUI_KEY_ENTER,  /* 确认 */
    GUI_KEY_BACK,   /* 返回上一级 */
    GUI_KEY_HOME    /* 回主菜单 */
} GUI_Key_T;

/* ---------------- 页面表结构 ---------------- */

/*
 * 菜单项。items 非空的页面由框架统一绘制与滚屏，页面自己不用写 draw/key。
 */
typedef struct __GUI_Item_T
{
    const char *label;  /* 菜单项文字，允许中文 */
    uint16_t    page;   /* 目标页面；GUI_PAGE_NONE 表示本页自行处理 */
    uint16_t    arg;    /* 跳转参数：编辑页的下标、确认页的动作编号等 */
} GUI_Item_T;

/*
 * 页面定义。
 *
 * items != NULL      菜单页：框架负责绘制、滚屏、跳转，draw/key 必须为 NULL
 * items == NULL      自定义页：draw/key 由页面自己实现
 *
 * tick      每拍调用一次，适合做"条件满足就自动跳页"这类事
 * tickRefresh 置 1 的页面每 GUI_TICK_REFRESH_DIV 拍强制重绘一次
 */
typedef struct __GUI_PageDef_T
{
    const char       *title;        /* 标题栏文字，允许中文 */
    const GUI_Item_T *items;        /* 菜单项表，NULL 表示自定义页 */
    uint8_t           itemCount;    /* 菜单项个数 */
    uint8_t           tickRefresh;  /* 1 = 按分频强制重绘 */
    void            (*enter)(uint16_t arg);
    void            (*leave)(void);
    void            (*tick)(void);
    void            (*draw)(void);
    uint8_t         (*key)(GUI_Key_T key);
} GUI_PageDef_T;

/* ---------------- 对外接口 ---------------- */

/**
 * @brief  OLED 菜单框架初始化：建立初始页面（开机画面）
 * @param  无
 * @retval 无
 */
void GUI_Init(void);                     /* 建初始页面，之后由 GUI_Step 推进 */
/**
 * @brief  OLED 菜单周期任务（Display_Task 每 100 ms 调用）
 * @param  无
 * @retval 无
 */
void GUI_Step(void);                     /* Display_Task 每 100 ms 调用一次 */
/**
 * @brief  投递一个按键语义事件到菜单（由 App_KeyPoll 调用）
 * @param  key: 按键语义枚举
 * @retval 无
 */
void GUI_KeyPost(GUI_Key_T key);         /* App_KeyPoll() 投递按键事件 */
/**
 * @brief  标记立即重绘一次，供异步事件刷新界面
 * @param  无
 * @retval 无
 */
void GUI_Invalidate(void);               /* 立即重绘一次，供异步事件使用 */

/* ---------------- 页面内部使用的导航与绘制工具 ---------------- */

/**
 * @brief  压栈进入子页
 * @param  page: 目标页编号
 * @param  arg: 页面参数
 * @retval 无
 */
void GUI_Goto(uint16_t page, uint16_t arg);    /* 压栈进入子页 */
/**
 * @brief  原地换页，不改变导航栈深度
 * @param  page: 目标页编号
 * @param  arg: 页面参数
 * @retval 无
 */
void GUI_Replace(uint16_t page, uint16_t arg); /* 原地换页，不改变栈深 */
/**
 * @brief  弹栈返回上一级，栈空时无动作
 * @param  无
 * @retval 无
 */
void GUI_Back(void);                           /* 弹栈返回，栈空时无动作 */
/**
 * @brief  清空导航栈直接回主菜单
 * @param  无
 * @retval 无
 */
void GUI_GotoHome(void);                       /* 清栈回主菜单 */

/**
 * @brief  绘制反白标题栏，info 右对齐
 * @param  title: 标题文字
 * @param  info: 右侧信息文字
 * @retval 无
 */
void GUI_DrawTitle(const char *title, const char *info); /* 反白标题栏，info 右对齐 */
/**
 * @brief  绘制一行列表文字
 * @param  row: 行号（0~2）
 * @param  text: 行文字
 * @param  highlight: 1 反白选中
 * @retval 无
 */
void GUI_DrawRow(uint8_t row, const char *text, uint8_t highlight);
/**
 * @brief  填充矩形区域（on=1 点亮像素）
 * @param  x,y: 左上角坐标
 * @param  width,height: 宽高
 * @param  on: 1 点亮 / 0 熄灭
 * @retval 无
 */
void GUI_FillRect(int16_t x, int16_t y, uint8_t width, uint8_t height, uint8_t on);
/**
 * @brief  绘制矩形边框
 * @param  x,y: 左上角坐标
 * @param  width,height: 宽高
 * @retval 无
 */
void GUI_DrawBorder(int16_t x, int16_t y, uint8_t width, uint8_t height);
/**
 * @brief  绘制百分比进度条
 * @param  x,y: 左上角坐标
 * @param  width,height: 宽高
 * @param  percent: 百分比 0~100
 * @retval 无
 */
void GUI_DrawBar(int16_t x, int16_t y, uint8_t width, uint8_t height, uint8_t percent);
/**
 * @brief  绘制电池图标（不占中文字模）
 * @param  x,y: 左上角坐标
 * @param  percent: 电量百分比 0~100
 * @retval 无
 */
void GUI_DrawBatteryIcon(int16_t x, int16_t y, uint8_t percent);
/**
 * @brief  绘制 WiFi 信号图标（不占中文字模）
 * @param  x,y: 左上角坐标
 * @param  level: 信号格数 0~4
 * @retval 无
 */
void GUI_DrawWifiIcon(int16_t x, int16_t y, uint8_t level);

/**
 * @brief  把浮点数格式化到缓冲区（定点小数位）
 * @param  dst: 输出缓冲
 * @param  size: 缓冲大小
 * @param  value: 数值
 * @param  decimals: 小数位数
 * @retval 无
 */
void GUI_FmtFloat(char *dst, uint32_t size, float value, uint8_t decimals);
/**
 * @brief  把整数按指定宽度格式化到缓冲区
 * @param  dst: 输出缓冲
 * @param  size: 缓冲大小
 * @param  value: 数值
 * @param  width: 最小宽度（不足补空格）
 * @retval 无
 */
void GUI_FmtInt(char *dst, uint32_t size, int32_t value, uint8_t width);

#ifdef __cplusplus
}
#endif

#endif /* __GUI_H */
