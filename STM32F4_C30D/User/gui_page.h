#ifndef __GUI_PAGE_H
#define __GUI_PAGE_H

#include "gui.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * 页面表，下标就是 GUI_PageId_T 的枚举值。
 * gui.c 只认这张表，页面怎么实现、有几个页面都不影响框架。
 */
extern const GUI_PageDef_T g_GuiPages[GUI_PAGE_COUNT];

/*
 * 二次确认页要执行的动作编号。
 * 只有"后果不可逆"或"会让机械部件掉力"的操作才走确认页，
 * 普通参数修改、页面跳转一律不走，免得每步都要按两次键。
 */
typedef enum __GUI_Action_T
{
    GUI_ACT_NONE = 0,
    GUI_ACT_ARM_RELAX,   /* 全部卸力：舵机掉力，机械臂会自由下落 */
    GUI_ACT_PARAM_RESET  /* 参数恢复默认：只改 RAM，还要另外保存 */
} GUI_Action_T;

#ifdef __cplusplus
}
#endif

#endif /* __GUI_PAGE_H */
