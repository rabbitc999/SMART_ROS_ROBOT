#ifndef __NET_LINK_H
#define __NET_LINK_H

#include "bsp_system.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * 上位机链路状态（占位模块）
 *
 * 板子上还没有 WiFi 模块，主界面要显示的"连接 IP"和"WiFi 信号强度"暂时没有
 * 真实数据源，所以先放在这里由命令填写：
 *
 *   net                     查看当前 IP 与信号
 *   net ip <a.b.c.d>        设置 IP，上电默认 127.0.0.1
 *   net rssi <-120~-1>      设置信号强度 dBm；发 0 表示"没有数据"，主界面显示 --
 *
 * 等接上 ESP8266 / ESP32 或者上位机开始回传状态，只需要在 NetLink_ 这套接口
 * 背后换成真实值，GUI 一行都不用改。这也是为什么这里单独开一个模块，
 * 而不是把两个变量塞进 cmd_user_string.c。
 *
 * 这些值只在 RAM 里，掉电回默认。链路信息本来就是每次上电重新协商的，
 * 存 Flash 反而会让界面显示一个早就不成立的旧 IP。
 */

#define NET_LINK_IP_MAX_LEN     16U     /* "255.255.255.255" + 结束符 */
#define NET_LINK_IP_DEFAULT     "127.0.0.1"

/* 信号强度显示区间：-50 dBm 以上算满格，-90 以下算没信号 */
#define NET_LINK_RSSI_FULL      (-50)
#define NET_LINK_RSSI_NONE      (-90)

/**
 * @brief  设置上位机 IP（逐段校验四段 0~255）
 * @param  text: 点分十进制字符串
 * @retval 1 格式合法已写入；0 拒绝（原值不动）
 */
uint8_t     NetLink_SetIp(const char *text);  /* 1 = 格式合法已写入，0 = 拒绝 */
/**
 * @brief  读取当前 IP 字符串
 * @retval IP 字符串指针
 */
const char *NetLink_GetIp(void);

/**
 * @brief  设置 WiFi 信号强度（dBm）
 * @param  dbm: 负数有效；0 或正数表示清除读数
 * @retval 无
 */
void        NetLink_SetRssi(int16_t dbm);     /* 0 或正数表示清除 */
/**
 * @brief  读取当前信号强度 dBm
 * @retval dBm 值；无有效读数返回 0
 */
int16_t     NetLink_GetRssi(void);
/**
 * @brief  是否存在有效信号强度读数
 * @retval 1 有；0 无
 */
uint8_t     NetLink_HasRssi(void);            /* 1 = 有有效读数 */
/**
 * @brief  把 dBm 线性映射成百分比（-90→0，-50→100）
 * @retval 百分比 0~100
 */
uint8_t     NetLink_GetRssiPercent(void);     /* 0~100 */
/**
 * @brief  把 dBm 映射成信号格数供图标显示
 * @retval 格数 0~4
 */
uint8_t     NetLink_GetRssiLevel(void);       /* 0~4，给图标用 */

#ifdef __cplusplus
}
#endif

#endif /* __NET_LINK_H */
