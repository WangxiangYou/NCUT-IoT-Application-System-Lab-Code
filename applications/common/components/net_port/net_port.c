/*****************************************************************************
 *  net_port —— 实现
 *
 *  设计说明见 net_port.h 顶部。这里只记录实现上的三个决定：
 *
 *  1. 分发顺序：ARP -> IP(UDP/TCP)。ARP 帧的以太网类型是 0x0806，不解析 IP，
 *     天然与 IP 分离；不做 ARP 缓存，缓存属于消费者（net_sta 只关心网关）。
 *
 *  2. 不做 IP 地址过滤。消费者各自知道自己的地址（net_sta 知道本机 IP，
 *     mqtt_client 知道 broker IP），在这里再做一次等于把两份真相放在两个地方。
 *     历史教训：mqtt_main.c 曾因 `dst_ip == 0xFFFFFFFF` 过滤掉单播 DHCP OFFER，
 *     导致 5 轮 DISCOVER 无响应。
 *
 *  3. 帧长度全部按传入 len 截断。不要把 IP 头里的 total_length 当真——
 *     部分驱动会给出带填充的短帧（最小以太网帧 60 字节），按 IP 长度读越界。
 *****************************************************************************/
#include <rtthread.h>
#include <rtdevice.h>
#include <string.h>

#include "esp_wifi.h"
/* esp_wifi_internal_tx 不在公开的 esp_wifi.h 里，声明在 esp_private/wifi.h。
 * 这是 kb/facts/capabilities.md 记录的"ops->wlan_send_raw_frame 缺失"
 * 导致的必要破例：帧级发送没有官方 RT-Thread 接口可用。 */
#include "esp_private/wifi.h"

#include "net_port.h"
#include "run_log.h"

/* 以太网类型 */
#define ETH_TYPE_IP     0x0800u
#define ETH_TYPE_ARP    0x0806u

#define NET_PORT_RX_MAX     4u

typedef struct
{
    const char *tag;
    rt_uint8_t  proto;
    rt_uint16_t dport;
    net_port_ip_fn fn;
} net_port_slot_t;

static rt_uint8_t      s_wifi_if = WIFI_IF_STA;
static rt_bool_t       s_inited  = RT_FALSE;
static net_port_slot_t s_rx[NET_PORT_RX_MAX];
static net_port_arp_fn s_arp_fn  = RT_NULL;
static const char     *s_arp_tag = RT_NULL;
static net_l3_t        s_l3;

void net_port_set_l3(const net_l3_t *l3)
{
    if (l3 == RT_NULL)
    {
        return;
    }
    rt_memcpy(&s_l3, l3, sizeof(s_l3));
}

/* 远端 MAC 解析请求/结果，独立于 L3 保存：net_sta 调用 net_port_set_l3()
 * 整体覆盖 L3 时不会抹掉这里的请求。 */
static rt_uint32_t s_peer_req_ip;
static rt_uint8_t  s_peer_mac[6];
static rt_bool_t   s_peer_mac_ok;

/* 远端 MAC 解析请求：只记录"想解析谁"，真正发 ARP 由网络设备（net_sta）
 * 在它的 tick 里做。net_port 不认识 ARP 帧格式，也不能自己发——那样会
 * 与 net_sta 的 ARP 状态机抢夺同一个 s_arp_fn 回调。 */
void net_port_request_peer(rt_uint32_t ip)
{
    s_peer_req_ip = ip;                 /* 0 = 取消请求 */
    s_peer_mac_ok = RT_FALSE;
    rt_memset(s_peer_mac, 0, sizeof(s_peer_mac));
}

rt_uint32_t net_port_get_peer_req(void)
{
    return s_peer_req_ip;
}

void net_port_set_peer_mac(const rt_uint8_t *mac)
{
    if (mac == RT_NULL)
    {
        return;
    }
    rt_memcpy(s_peer_mac, mac, 6u);
    s_peer_mac_ok = RT_TRUE;
}

rt_bool_t net_port_get_peer_mac(rt_uint32_t ip, rt_uint8_t *out)
{
    if ((out == RT_NULL) || (s_peer_mac_ok != RT_TRUE) || (s_peer_req_ip != ip))
    {
        return RT_FALSE;
    }
    rt_memcpy(out, s_peer_mac, 6u);
    return RT_TRUE;
}

rt_err_t net_port_get_l3(net_l3_t *out)
{
    if (out == RT_NULL)
    {
        return -RT_EINVAL;
    }
    rt_memcpy(out, &s_l3, sizeof(*out));

    /* 地址没拿到就明确报错，不要返回全 0 让调用方以为"IP 是 0.0.0.0"。 */
    if (s_l3.ip == 0u)
    {
        return -RT_ERROR;
    }
    return RT_EOK;
}

rt_err_t net_port_init(rt_uint8_t wifi_if)
{
    if (s_inited == RT_TRUE)
    {
        return RT_EOK;
    }

    s_wifi_if = wifi_if;
    rt_memset(s_rx, 0, sizeof(s_rx));
    s_arp_fn  = RT_NULL;
    s_arp_tag = RT_NULL;
    s_inited  = RT_TRUE;

    log_printf("[NETP] port init, if=%u\r\n", (unsigned)wifi_if);
    return RT_EOK;
}

rt_err_t net_port_rx_register(rt_uint8_t proto, rt_uint16_t dport,
                              const char *tag, net_port_ip_fn fn)
{
    rt_size_t i;
    rt_size_t free_slot = NET_PORT_RX_MAX;

    if (fn == RT_NULL)
    {
        return -RT_EINVAL;
    }

    for (i = 0u; i < NET_PORT_RX_MAX; i++)
    {
        if ((s_rx[i].fn == fn) && (s_rx[i].proto == proto))
        {
            return RT_EOK;      /* 幂等：重复注册不占新槽 */
        }
        if ((s_rx[i].fn == RT_NULL) && (free_slot == NET_PORT_RX_MAX))
        {
            free_slot = i;
        }
    }

    if (free_slot == NET_PORT_RX_MAX)
    {
        /* 不静默丢弃：表满必须让装配方立刻看见，否则现象是"注册了收不到"。 */
        log_printf("[NETP] rx table full, reject %s\r\n",
                   (tag != RT_NULL) ? tag : "?");
        return -RT_EFULL;
    }

    s_rx[free_slot].tag   = tag;
    s_rx[free_slot].proto = proto;
    s_rx[free_slot].dport = dport;
    s_rx[free_slot].fn    = fn;

    log_printf("[NETP] rx register: %s proto=%u dport=%u\r\n",
               (tag != RT_NULL) ? tag : "?", (unsigned)proto, (unsigned)dport);
    return RT_EOK;
}

rt_err_t net_port_arp_register(const char *tag, net_port_arp_fn fn)
{
    if (fn == RT_NULL)
    {
        return -RT_EINVAL;
    }
    s_arp_fn  = fn;
    s_arp_tag = tag;
    return RT_EOK;
}

/* BSP 的弱符号入口。签名由 drivers/drv_wifi.c:159 的调用方式固定：
 * void (*)(void *buffer, uint16_t len)。改成别的签名会静默不匹配。 */
void sta_netif_rx(void *buffer, uint16_t len)
{
    const rt_uint8_t *f = (const rt_uint8_t *)buffer;
    const rt_uint8_t *ip;
    rt_uint16_t etype;
    rt_uint16_t hl;
    rt_uint16_t dport = 0u;
    rt_uint8_t  proto;
    rt_size_t   i;

    if ((buffer == RT_NULL) || (len < 14u))
    {
        return;
    }

    etype = (rt_uint16_t)((f[12] << 8) | f[13]);

    if (etype == ETH_TYPE_ARP)
    {
        if ((s_arp_fn != RT_NULL) && (len > 14u))
        {
            (void)s_arp_fn(f + 14, (rt_size_t)(len - 14u));
        }
        return;
    }

    if ((etype != ETH_TYPE_IP) || (len < 34u))
    {
        return;
    }

    ip = f + 14;
    hl = (rt_uint16_t)((ip[0] & 0x0Fu) * 4u);
    if ((hl < 20u) || ((rt_size_t)(14u + hl) > (rt_size_t)len))
    {
        return;
    }

    proto = ip[9];

    if (((proto == NET_PORT_PROTO_TCP) || (proto == NET_PORT_PROTO_UDP)) &&
        ((rt_size_t)(14u + hl + 4u) <= (rt_size_t)len))
    {
        dport = (rt_uint16_t)((ip[hl + 2] << 8) | ip[hl + 3]);
    }

    for (i = 0u; i < NET_PORT_RX_MAX; i++)
    {
        if ((s_rx[i].fn == RT_NULL) || (s_rx[i].proto != proto))
        {
            continue;
        }
        if ((s_rx[i].dport != NET_PORT_ANY_PORT) && (s_rx[i].dport != dport))
        {
            continue;
        }
        (void)s_rx[i].fn(ip, (rt_size_t)(len - 14u));
        return;
    }
}

rt_err_t net_port_tx(const rt_uint8_t *frame, rt_size_t len)
{
    if ((frame == RT_NULL) || (len == 0u) || (len > 0xFFFFu))
    {
        return -RT_EINVAL;
    }

    if (esp_wifi_internal_tx(s_wifi_if, (void *)frame, (uint16_t)len) != ESP_OK)
    {
        return -RT_ERROR;
    }
    return RT_EOK;
}

rt_err_t net_port_get_mac(rt_uint8_t mac[6])
{
    if (mac == RT_NULL)
    {
        return -RT_EINVAL;
    }
    if (esp_wifi_get_mac(s_wifi_if, mac) != ESP_OK)
    {
        return -RT_ERROR;
    }
    return RT_EOK;
}

/* ==================== 字节序与校验和 ==================== */

rt_uint16_t net_port_rd16(const rt_uint8_t *p)
{
    return (rt_uint16_t)(((rt_uint16_t)p[0] << 8) | (rt_uint16_t)p[1]);
}

rt_uint32_t net_port_rd32(const rt_uint8_t *p)
{
    return ((rt_uint32_t)p[0] << 24) | ((rt_uint32_t)p[1] << 16) |
           ((rt_uint32_t)p[2] << 8)  | (rt_uint32_t)p[3];
}

void net_port_wr16(rt_uint8_t *p, rt_uint16_t v)
{
    p[0] = (rt_uint8_t)(v >> 8);
    p[1] = (rt_uint8_t)v;
}

void net_port_wr32(rt_uint8_t *p, rt_uint32_t v)
{
    p[0] = (rt_uint8_t)(v >> 24);
    p[1] = (rt_uint8_t)(v >> 16);
    p[2] = (rt_uint8_t)(v >> 8);
    p[3] = (rt_uint8_t)v;
}

/* 反码和：逐 16 位累加，奇数长度补一个高位字节，最后回卷取反。 */
static rt_uint32_t csum_fold(rt_uint32_t sum)
{
    while (sum >> 16)
    {
        sum = (sum & 0xFFFFu) + (sum >> 16);
    }
    return sum;
}

rt_uint16_t net_port_csum(const rt_uint8_t *data, rt_size_t len)
{
    rt_uint32_t sum = 0u;
    rt_size_t   i;

    for (i = 0u; i + 1u < len; i += 2u)
    {
        sum += (rt_uint32_t)(((rt_uint16_t)data[i] << 8) | data[i + 1u]);
    }
    if ((len & 1u) != 0u)
    {
        sum += (rt_uint32_t)((rt_uint16_t)data[len - 1u] << 8);
    }

    return (rt_uint16_t)(~csum_fold(sum) & 0xFFFFu);
}

rt_uint16_t net_port_csum_l4(const rt_uint8_t *ip, const rt_uint8_t *l4,
                             rt_size_t l4_len, rt_uint8_t proto)
{
    rt_uint32_t sum = 0u;
    rt_size_t   i;

    if ((ip == RT_NULL) || (l4 == RT_NULL))
    {
        return 0u;
    }

    /* 伪头：源 IP(4) + 目的 IP(4) + 协议(1，补 0 成全 16 位) + L4 长度 */
    sum += net_port_rd16(ip + 12);
    sum += net_port_rd16(ip + 14);
    sum += net_port_rd16(ip + 16);
    sum += net_port_rd16(ip + 18);
    sum += (rt_uint32_t)proto;
    sum += (rt_uint32_t)(l4_len & 0xFFFFu);

    for (i = 0u; i + 1u < l4_len; i += 2u)
    {
        sum += (rt_uint32_t)(((rt_uint16_t)l4[i] << 8) | l4[i + 1u]);
    }
    if ((l4_len & 1u) != 0u)
    {
        sum += (rt_uint32_t)((rt_uint16_t)l4[l4_len - 1u] << 8);
    }

    return (rt_uint16_t)(~csum_fold(sum) & 0xFFFFu);
}
