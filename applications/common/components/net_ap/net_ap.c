/*****************************************************************************
 *  net_ap —— AP 网络设备组件（热点 + 帧级 DHCP/ARP 服务器）
 *
 *  一、为什么 AP 与 STA 是两个组件而不是一个组件的两种模式
 *  本 BSP 的 drv_wlan_mode() 是单模式，没有 APSTA。一个固件里只能存在
 *  AP 或 STA 之一，所以它们在装配期就互斥（装配器强制检查）。
 *  好处是"STA 模式下被切到 AP"这类问题在固件里根本不存在路径，
 *  而不是靠运行时加锁拦——后者总有漏网的分支。
 *
 *  二、RX/TX 分离模型（沿用 field-verified 的做法）
 *  BSP 的 wifi_ap_receive() 在 WiFi 固件任务上下文调用 ap_dhcpd_rx()。
 *  该上下文不能发送（会重入固件 TX 链）、不能打印、不能阻塞。
 *  所以 RX 侧只解析请求并把"待发描述符"放进单槽 pending，
 *  由独立的 ap_tx 线程取出、构造帧、发送。这与官方 lwIP 路径
 *  （tcpip 线程 → esp_netif_transmit → esp_wifi_internal_tx）同构。
 *
 *  三、与旧 ap_dhcpd.c 的差异
 *  1. 线程从静态栈（1280 B 占 .bss）改为 run_task 的堆分配，
 *     静态 RAM 让出 1280 B —— DRAM 只剩 5 KB 级，这个让出很关键；
 *  2. 去掉 g_hmac_cnt 固件内部符号观测（那是移植期的诊断手段，
 *     不是功能，且它让驱动依赖固件私有布局）；
 *  3. 所有日志走 log_printf，不再裸 rt_kprintf 交错；
 *  4. 字节序/校验和改用 net_port 的公共实现，不再自备一份 rd32/wr32。
 *
 *  四、必须保留的两个历史修复（重写时最容易丢，丢了就是"手机连不上"）
 *  - ARP 目标地址必须按**网络序**读取（rd32），memcpy 小端拷贝会字节反转，
 *    与 10.10.0.1 永不匹配 → 网关不可达；
 *  - DHCP xid 必须按**网络序**读取，否则 OFFER 的 xid 与客户端 DISCOVER
 *    不匹配，客户端丢弃 OFFER → 手机卡在"获取 IP 地址"。
 *****************************************************************************/
#include <rtthread.h>
#include <rtdevice.h>
#include <string.h>

#include "esp_wifi.h"

#include "dev_net.h"
#include "net_port.h"
#include "run_log.h"
#include "run_task.h"
#include "run_time.h"

/* ---------------- 网络参数 ---------------- */
#ifndef AP_GW_IP
#define AP_GW_IP            0x0A0A0001u     /* 10.10.0.1 */
#endif
#ifndef AP_NETMASK
#define AP_NETMASK          0xFFFFFF00u     /* 255.255.255.0 */
#endif
#ifndef AP_LEASE_BASE
#define AP_LEASE_BASE       0x0A0A0064u     /* 10.10.0.100 起 */
#endif
#define AP_MAX_LEASES       8u
#define AP_LEASE_SECONDS    86400u
#define AP_CHANNEL          1

#define AP_TX_PRIO          18
#define AP_TX_STACK         1536
#define AP_TX_POLL_MS       5u

/* DHCP option */
#define DHCP_OPT_MSG_TYPE   53u
#define DHCP_MSG_DISCOVER   1u
#define DHCP_MSG_OFFER      2u
#define DHCP_MSG_REQUEST    3u
#define DHCP_MSG_ACK        5u
#define DHCP_MAGIC          0x63825363u

/* ---------------- 状态 ---------------- */
static rt_uint8_t  s_ap_mac[6];
static rt_uint8_t  s_lease_mac[AP_MAX_LEASES][6];
static rt_uint32_t s_lease_ip[AP_MAX_LEASES];
static rt_uint32_t s_lease_next;
static rt_bool_t   s_hotspot_on;

typedef enum
{
    AP_TX_ARP_REPLY = 1,
    AP_TX_DHCP_REPLY = 2,
} ap_tx_type_t;

typedef struct
{
    rt_uint8_t  type;
    rt_uint8_t  client_mac[6];
    rt_uint8_t  arp_spa[4];
    rt_uint32_t xid;
    rt_uint32_t yiaddr;
    rt_uint8_t  dhcp_type;
} ap_tx_req_t;

/* 单槽 pending：单生产者（AP RX 回调）、单消费者（ap_tx 线程）。
 * 用中断保护区保护 20 字节拷贝，不动调度器——RX 上下文可能比线程更底层。 */
static ap_tx_req_t      s_pending;
static volatile rt_uint8_t s_pending_used;

/* 发送缓冲：只由 ap_tx 线程使用。net_port_tx 内部是拷贝发送，返回即可复用。 */
static rt_uint8_t s_tx_frame[512];

/* ---------------- 租约 ---------------- */
static rt_int32_t lease_find(const rt_uint8_t *mac)
{
    rt_size_t i;

    for (i = 0u; i < AP_MAX_LEASES; i++)
    {
        if (rt_memcmp(s_lease_mac[i], mac, 6) == 0)
        {
            return (rt_int32_t)i;
        }
    }
    return -1;
}

static rt_int32_t lease_alloc(const rt_uint8_t *mac)
{
    rt_uint32_t idx = s_lease_next;

    s_lease_next = (s_lease_next + 1u) % AP_MAX_LEASES;
    rt_memcpy(s_lease_mac[idx], mac, 6);
    s_lease_ip[idx] = AP_LEASE_BASE + idx;
    return (rt_int32_t)idx;
}

/* ---------------- 待发描述符 ---------------- */
static void tx_enqueue(const ap_tx_req_t *req)
{
    rt_base_t level = rt_hw_interrupt_disable();

    rt_memcpy(&s_pending, req, sizeof(*req));
    s_pending_used = 1u;
    rt_hw_interrupt_enable(level);
}

/* ---------------- 实际发送（只在 ap_tx 线程上下文） ---------------- */
static void send_arp_reply(const ap_tx_req_t *req)
{
    rt_uint8_t *f = s_tx_frame;
    rt_uint8_t *arp = f + 14;

    rt_memcpy(f, req->client_mac, 6);
    rt_memcpy(f + 6, s_ap_mac, 6);
    net_port_wr16(f + 12, 0x0806u);

    net_port_wr16(arp + 0, 1);          /* htype */
    net_port_wr16(arp + 2, 0x0800u);    /* ptype */
    arp[4] = 6;
    arp[5] = 4;
    net_port_wr16(arp + 6, 2);          /* op = REPLY */
    rt_memcpy(arp + 8, s_ap_mac, 6);    /* SHA = AP */
    net_port_wr32(arp + 14, AP_GW_IP);  /* SPA = 网关 */
    rt_memcpy(arp + 18, req->client_mac, 6);
    rt_memcpy(arp + 24, req->arp_spa, 4);

    (void)net_port_tx(f, 14u + 28u);
}

static void send_dhcp_reply(const ap_tx_req_t *req)
{
    rt_uint8_t  pkt[300];
    rt_uint8_t *d = pkt;
    rt_uint8_t *o;
    rt_size_t   plen;
    rt_uint8_t *f = s_tx_frame;
    rt_uint8_t *ip;
    rt_uint8_t *udp;
    rt_size_t   ip_len;
    rt_size_t   total;

    /* BOOTP 固定头 */
    d[0] = 2;                           /* BOOTREPLY */
    d[1] = 1;                           /* 以太网 */
    d[2] = 6;
    d[3] = 0;
    net_port_wr32(d + 4, req->xid);
    net_port_wr16(d + 8, 0);            /* secs */
    net_port_wr16(d + 10, 0);           /* flags=0：RFC 2131 单播响应 */
    net_port_wr32(d + 12, 0);           /* ciaddr */
    net_port_wr32(d + 16, req->yiaddr); /* yiaddr */
    net_port_wr32(d + 20, AP_GW_IP);    /* siaddr */
    net_port_wr32(d + 24, 0);           /* giaddr */
    rt_memcpy(d + 28, req->client_mac, 6);
    rt_memset(d + 34, 0, 16 + 64 + 128);
    net_port_wr32(d + 236, DHCP_MAGIC);

    o = d + 240;
    *o++ = DHCP_OPT_MSG_TYPE;  *o++ = 1; *o++ = req->dhcp_type;
    *o++ = 54;                 *o++ = 4; net_port_wr32(o, AP_GW_IP);   o += 4;
    *o++ = 51;                 *o++ = 4; net_port_wr32(o, AP_LEASE_SECONDS); o += 4;
    *o++ = 1;                  *o++ = 4; net_port_wr32(o, AP_NETMASK);  o += 4;
    *o++ = 3;                  *o++ = 4; net_port_wr32(o, AP_GW_IP);    o += 4;
    *o++ = 6;                  *o++ = 4; net_port_wr32(o, AP_GW_IP);    o += 4;
    *o++ = 255;
    plen = (rt_size_t)(o - d);

    ip_len = 20u + 8u + plen;
    total  = 14u + ip_len;
    if (total > sizeof(s_tx_frame))
    {
        log_printf("[AP] tx frame too large: %u\r\n", (unsigned)total);
        return;
    }

    rt_memcpy(f, req->client_mac, 6);
    rt_memcpy(f + 6, s_ap_mac, 6);
    net_port_wr16(f + 12, 0x0800u);

    ip = f + 14;
    ip[0] = 0x45;
    ip[1] = 0;
    net_port_wr16(ip + 2, (rt_uint16_t)ip_len);
    net_port_wr16(ip + 4, 0);
    net_port_wr16(ip + 6, 0x4000u);     /* DF */
    ip[8] = 64;
    ip[9] = NET_PORT_PROTO_UDP;
    net_port_wr16(ip + 10, 0);
    net_port_wr32(ip + 12, AP_GW_IP);
    net_port_wr32(ip + 16, req->yiaddr);

    udp = ip + 20;
    net_port_wr16(udp + 0, 67);
    net_port_wr16(udp + 2, 68);
    net_port_wr16(udp + 4, (rt_uint16_t)(8u + plen));
    net_port_wr16(udp + 6, 0);          /* UDP checksum=0 对 IPv4 合法 */
    rt_memcpy(udp + 8, pkt, plen);
    net_port_wr16(ip + 10, net_port_csum(ip, 20));

    (void)net_port_tx(f, total);
}

static void ap_tx_worker(void *arg)
{
    (void)arg;

    for (;;)
    {
        ap_tx_req_t req;
        rt_bool_t   pending = RT_FALSE;
        rt_base_t   level;

        level = rt_hw_interrupt_disable();
        if (s_pending_used != 0u)
        {
            rt_memcpy(&req, &s_pending, sizeof(req));
            s_pending_used = 0u;
            pending = RT_TRUE;
        }
        rt_hw_interrupt_enable(level);

        if (pending != RT_TRUE)
        {
            run_delay_ms(AP_TX_POLL_MS);
            continue;
        }

        if (req.type == AP_TX_ARP_REPLY)
        {
            send_arp_reply(&req);
        }
        else if (req.type == AP_TX_DHCP_REPLY)
        {
            send_dhcp_reply(&req);
        }
    }
}

/* ---------------- 帧处理（AP RX 回调上下文：只解析 + 投递） ---------------- */
static void handle_arp(const rt_uint8_t *arp, const rt_uint8_t *src_mac)
{
    rt_uint32_t tpa;
    ap_tx_req_t req;

    if (net_port_rd16(arp + 6) != 1u)   /* op = REQUEST */
    {
        return;
    }

    /* 必须按网络序读：小端直拷会把 10.10.0.1 变成 1.0.10.10，
     * 与网关地址永不相等 → 从不应答 → 客户端认为网关不可达。 */
    tpa = net_port_rd32(arp + 24);
    if (tpa != AP_GW_IP)
    {
        return;
    }

    rt_memset(&req, 0, sizeof(req));
    req.type = (rt_uint8_t)AP_TX_ARP_REPLY;
    rt_memcpy(req.client_mac, src_mac, 6);
    rt_memcpy(req.arp_spa, arp + 14, 4);
    tx_enqueue(&req);
}

static void handle_dhcp(const rt_uint8_t *dhcp, rt_size_t avail,
                        const rt_uint8_t *src_mac)
{
    rt_uint8_t  msg_type = 0u;
    rt_uint32_t xid;
    rt_size_t   opt_len;
    const rt_uint8_t *o;
    rt_size_t   i;
    rt_int32_t  idx;
    ap_tx_req_t req;

    if ((avail < 240u) || (net_port_rd32(dhcp + 236) != DHCP_MAGIC))
    {
        return;
    }

    /* 同样必须网络序：xid 大小端反了，客户端会认为 OFFER 不属于自己而丢弃。 */
    xid = net_port_rd32(dhcp + 4);

    opt_len = avail - 240u;
    o = dhcp + 240;
    i = 0u;
    while ((i < opt_len) && (o[0] != 255u))
    {
        if (o[0] == 0u)
        {
            o++; i++;
            continue;
        }
        if ((i + 2u) > opt_len)
        {
            break;
        }
        if ((o[0] == DHCP_OPT_MSG_TYPE) && (o[1] >= 1u))
        {
            msg_type = o[2];
            break;
        }
        i += (rt_size_t)(2u + o[1]);
        o += (rt_size_t)(2u + o[1]);
    }

    if ((msg_type != DHCP_MSG_DISCOVER) && (msg_type != DHCP_MSG_REQUEST))
    {
        return;
    }

    idx = lease_find(src_mac);
    if (idx < 0)
    {
        idx = lease_alloc(src_mac);
    }

    rt_memset(&req, 0, sizeof(req));
    req.type      = (rt_uint8_t)AP_TX_DHCP_REPLY;
    req.xid       = xid;
    req.yiaddr    = s_lease_ip[idx];
    req.dhcp_type = (msg_type == DHCP_MSG_DISCOVER) ? (rt_uint8_t)DHCP_MSG_OFFER
                                                    : (rt_uint8_t)DHCP_MSG_ACK;
    rt_memcpy(req.client_mac, src_mac, 6);
    tx_enqueue(&req);

    log_printf("[AP] %s -> %02x:%02x:%02x:%02x:%02x:%02x\r\n",
               (msg_type == DHCP_MSG_DISCOVER) ? "OFFER" : "ACK",
               src_mac[0], src_mac[1], src_mac[2], src_mac[3], src_mac[4], src_mac[5]);
}

/* BSP 的 AP 数据帧入口（弱符号，签名由 drv_wifi.c:192 固定） */
void ap_dhcpd_rx(void *buffer, uint16_t len)
{
    const rt_uint8_t *frame = (const rt_uint8_t *)buffer;
    const rt_uint8_t *src_mac;
    rt_uint16_t etype;
    const rt_uint8_t *ip;
    rt_uint16_t hl;
    const rt_uint8_t *udp;
    rt_size_t   avail;

    if ((buffer == RT_NULL) || (len < 14u))
    {
        return;
    }

    etype   = net_port_rd16(frame + 12);
    src_mac = frame + 6;

    if (etype == 0x0806u)
    {
        if (len >= 14u + 28u)
        {
            handle_arp(frame + 14, src_mac);
        }
        return;
    }

    if ((etype != 0x0800u) || (len < 14u + 20u + 8u))
    {
        return;
    }

    ip = frame + 14;
    if ((ip[0] != 0x45u) || (ip[9] != NET_PORT_PROTO_UDP))
    {
        return;
    }

    hl = (rt_uint16_t)((ip[0] & 0x0Fu) * 4u);
    if ((hl < 20u) || ((rt_size_t)(14u + hl + 8u) > (rt_size_t)len))
    {
        return;
    }

    udp = ip + hl;
    if (net_port_rd16(udp + 2) != 67u)  /* dport = DHCP 服务器 */
    {
        return;
    }

    avail = (rt_size_t)len - (rt_size_t)(udp + 8 - frame);
    handle_dhcp(udp + 8, avail, src_mac);
}

/* ---------------- netdev_ops ---------------- */
static rt_err_t ap_op_init(dev_handle_t *d)
{
    static const task_cfg_t s_cfg =
    {
        "ap_tx", ap_tx_worker, RT_NULL, AP_TX_PRIO, AP_TX_STACK, 10
    };

    (void)d;

    if (net_port_init(WIFI_IF_AP) != RT_EOK)
    {
        return -RT_ERROR;
    }

    (void)net_port_get_mac(s_ap_mac);

    /* 线程只建一次。重复 init 会因 run_task 的同名检查返回 -RT_EBUSY，
     * 这里忽略该返回值——第二次进入 AP 不需要第二套发送线程。 */
    (void)task_start(&s_cfg);

    return RT_EOK;
}

static rt_err_t ap_op_open(dev_handle_t *d, const char *ssid, const char *pwd)
{
    struct rt_wlan_info info;
    rt_device_t         dev;
    rt_size_t           n;

    (void)d;

    if ((ssid == RT_NULL) || (ssid[0] == '\0'))
    {
        return -RT_EINVAL;
    }

    dev = rt_device_find(RT_WLAN_DEVICE_AP_NAME);
    if (dev == RT_NULL)
    {
        return -RT_ERROR;
    }

    rt_memset(&s_lease_mac, 0, sizeof(s_lease_mac));
    rt_memset(&s_lease_ip, 0, sizeof(s_lease_ip));
    s_lease_next   = 0u;
    s_pending_used = 0u;

    rt_wlan_set_mode(dev->parent.name, RT_WLAN_AP);

    rt_memset(&info, 0, sizeof(info));
    n = rt_strlen(ssid);
    if (n > RT_WLAN_SSID_MAX_LENGTH)
    {
        n = RT_WLAN_SSID_MAX_LENGTH;
    }
    info.ssid.len = (rt_uint8_t)n;
    rt_memcpy(info.ssid.val, ssid, n);
    info.channel  = AP_CHANNEL;
    info.security = ((pwd != RT_NULL) && (rt_strlen(pwd) >= 8u))
                    ? SECURITY_WPA2_AES_PSK : SECURITY_OPEN;

    if (rt_wlan_dev_ap_start((struct rt_wlan_device *)dev, &info,
                             (pwd != RT_NULL) ? pwd : "",
                             (pwd != RT_NULL) ? (int)rt_strlen(pwd) : 0) != RT_EOK)
    {
        return -RT_ERROR;
    }

    (void)net_port_get_mac(s_ap_mac);   /* 起热点后 MAC 才确定 */
    s_hotspot_on = RT_TRUE;

    log_printf("[AP] hotspot \"%s\" up, gw=%u.%u.%u.%u\r\n", ssid,
               (unsigned)((AP_GW_IP >> 24) & 0xFF), (unsigned)((AP_GW_IP >> 16) & 0xFF),
               (unsigned)((AP_GW_IP >> 8) & 0xFF),  (unsigned)(AP_GW_IP & 0xFF));
    return RT_EOK;
}

static rt_err_t ap_op_close(dev_handle_t *d)
{
    rt_device_t dev;

    (void)d;

    dev = rt_device_find(RT_WLAN_DEVICE_AP_NAME);
    if (dev != RT_NULL)
    {
        (void)rt_wlan_dev_ap_stop((struct rt_wlan_device *)dev);
    }
    s_hotspot_on = RT_FALSE;
    return RT_EOK;
}

static rt_err_t ap_op_status(dev_handle_t *d, net_status_t *out)
{
    (void)d;

    if (out == RT_NULL)
    {
        return -RT_EINVAL;
    }

    out->state = (s_hotspot_on == RT_TRUE) ? NET_UP : NET_DOWN;
    out->ip    = (s_hotspot_on == RT_TRUE) ? AP_GW_IP : 0u;
    out->rssi  = 0;                     /* AP 没有"信号强度"这个概念 */
    return RT_EOK;
}

static const netdev_ops_t s_ap_ops =
{
    ap_op_init,
    ap_op_open,
    ap_op_close,
    ap_op_status,
    RT_NULL,                            /* AP 没有"重连"语义 */
};

const dev_handle_t dev_ap = { "ap", &s_ap_ops, RT_NULL };
