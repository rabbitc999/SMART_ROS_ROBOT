/**
  * @file    net_link.c
  * @brief   上位机链路状态的占位实现：IP 与 WiFi 信号强度
  * @note    目前没有真实数据源，由 `net` 命令写入。接口约定见 net_link.h。
  */

#include <string.h>

#include "net_link.h"

/* 默认值直接写在定义里，不另设 Init：上电就是 127.0.0.1，不需要谁来初始化 */
static char    s_Ip[NET_LINK_IP_MAX_LEN] = NET_LINK_IP_DEFAULT;
static int16_t s_RssiDbm   = 0;
static uint8_t s_RssiValid = 0U;

/**
  * @brief  校验并写入点分十进制 IPv4 地址
  * @param  text 形如 "192.168.1.50" 的字符串
  * @retval 1 格式合法且已写入，0 拒绝（原值保持不变）
  * @note   严格要求四段、每段 1~3 位、0~255、无前导空段。
  *         命令层拿到的是字符串，直接 strcpy 会把 "abc" 也存进去，
  *         主界面就会显示一个不存在的地址，所以这里逐字符校验。
  */
uint8_t NetLink_SetIp(const char *text)
{
    const char *p = text;
    uint16_t    value  = 0U;
    uint8_t     digits = 0U;
    uint8_t     dots   = 0U;

    if (text == NULL)
    {
        return 0U;
    }

    if (strlen(text) > (NET_LINK_IP_MAX_LEN - 1U))
    {
        return 0U;
    }

    while (*p != '\0')
    {
        if ((*p >= '0') && (*p <= '9'))
        {
            value = (uint16_t)(value * 10U + (uint16_t)(*p - '0'));
            digits++;

            if ((value > 255U) || (digits > 3U))
            {
                return 0U;
            }
        }
        else if (*p == '.')
        {
            if (digits == 0U)
            {
                return 0U;   /* "1..2" 或 ".1.2.3" */
            }

            dots++;
            if (dots > 3U)
            {
                return 0U;   /* 超过四段 */
            }

            value  = 0U;
            digits = 0U;
        }
        else
        {
            return 0U;       /* 非数字非点 */
        }

        p++;
    }

    /* 必须正好四段，且最后一段非空 */
    if ((dots != 3U) || (digits == 0U))
    {
        return 0U;
    }

    (void)strncpy(s_Ip, text, NET_LINK_IP_MAX_LEN - 1U);
    s_Ip[NET_LINK_IP_MAX_LEN - 1U] = '\0';

    return 1U;
}

/**
  * @brief  取当前 IP
  * @retval 字符串首地址，恒非 NULL
  */
const char *NetLink_GetIp(void)
{
    return s_Ip;
}

/**
  * @brief  设置信号强度
  * @param  dbm 信号强度，负值；传 0 或正数表示"没有数据"
  * @retval 无
  * @note   真实 RSSI 一定小于 0，所以非负值统一当作清除，
  *         免得主界面出现 "+5 dBm 100%" 这种不可能的组合。
  */
void NetLink_SetRssi(int16_t dbm)
{
    if (dbm >= 0)
    {
        s_RssiDbm   = 0;
        s_RssiValid = 0U;
        return;
    }

    if (dbm < -120)
    {
        dbm = -120;
    }

    s_RssiDbm   = dbm;
    s_RssiValid = 1U;
}

/**
  * @brief  取信号强度原始值
  * @retval dBm，无数据时为 0
  */
int16_t NetLink_GetRssi(void)
{
    return s_RssiDbm;
}

/**
  * @brief  是否有有效信号读数
  * @retval 1 有，0 无
  */
uint8_t NetLink_HasRssi(void)
{
    return s_RssiValid;
}

/**
  * @brief  把 dBm 折算成百分比
  * @retval 0~100
  * @note   -50 及以上算 100%，-90 及以下算 0%，中间线性。
  *         这个区间是 WiFi 客户端上报 RSSI 的常见区间，够主界面表达强弱。
  */
uint8_t NetLink_GetRssiPercent(void)
{
    if (s_RssiValid == 0U)
    {
        return 0U;
    }

    if (s_RssiDbm >= NET_LINK_RSSI_FULL)
    {
        return 100U;
    }

    if (s_RssiDbm <= NET_LINK_RSSI_NONE)
    {
        return 0U;
    }

    return (uint8_t)(((int32_t)s_RssiDbm - NET_LINK_RSSI_NONE) * 100 /
                     (NET_LINK_RSSI_FULL - NET_LINK_RSSI_NONE));
}

/**
  * @brief  把百分比折算成四格图标等级
  * @retval 0~4，0 表示一格都不亮
  */
uint8_t NetLink_GetRssiLevel(void)
{
    uint8_t percent = NetLink_GetRssiPercent();

    if (percent == 0U)
    {
        return 0U;
    }

    if (percent >= 75U)
    {
        return 4U;
    }

    if (percent >= 50U)
    {
        return 3U;
    }

    if (percent >= 25U)
    {
        return 2U;
    }

    return 1U;
}
