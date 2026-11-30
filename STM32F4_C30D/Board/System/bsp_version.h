#ifndef __BSP_VERSION_H
#define __BSP_VERSION_H

/*
 * 固件版本号
 *
 * 改动规则：功能新增挪 MINOR，缺陷修复挪 PATCH，主版本号在接口或参数区
 * 布局不兼容时才动（动 MAJOR 记得同时改 PARAM_VERSION 并想好迁移）。
 *
 * 三处显示必须同时跟上，改完搜一遍 BSP_VERSION_STR 确认：
 *   1. 串口 `ver` 命令
 *   2. OLED 主界面标题栏右侧
 *   3. OLED "系统信息 -> 关于" 页标题栏右侧
 */

#define BSP_VERSION_MAJOR   1
#define BSP_VERSION_MINOR   0
#define BSP_VERSION_PATCH   0

/* 拼好的字符串。改上面三个数之后记得同步这里，两处不一致时以这里为准 */
#define BSP_VERSION_STR     "V1.0.0"

#endif /* __BSP_VERSION_H */
