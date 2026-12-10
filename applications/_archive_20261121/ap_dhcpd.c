/*********************************
 * ESP32-C6 SoftAP 极简 DHCP/ARP 服务器（新增，修复 TX 路径）
 *
 * 背景：手机可关联 ESP32C6 热点（4-way 握手成功，见 170 轮日志
 *   M1→M2→M3→M4 + STA CONNECTED），但工程未挂 lwIP 协议栈 → 手机
 *   拿不到 IP（DHCP 无响应）→ 卡在"获取 IP 地址"约 18s 后被系统断开
 *   （reason 25/36）→ 手机显示"连接失败"。
 *
 * 本文件实现极简以太网层服务器，直接挂在 AP 数据帧 RX/TX 通路：
 *   - ARP：应答网关的 ARP 请求；
 *   - DHCP（UDP 67）：响应 DISCOVER→OFFER、REQUEST→ACK，分配
 *     10.10.0.100+（最多 AP_DHCPD_MAX_LEASES 个客户端），租约 1 天。
 *
 *   1. 不在固件 RX 回调上下文里同步调用 esp_wifi_internal_tx()——
 *      RX 回调只解析请求并把【发送请求描述符】放入 pending 槽，
 *      由独立 RT-Thread dhcpd_tx 线程轮询发送。该线程是普通任务
 *      上下文，与官方 lwIP 路径（lwIP tcpip 线程 → esp_netif_transmit
 *      → wifi_transmit → esp_wifi_internal_tx）一致。
 *   2. 改用 esp_wifi_internal_tx()（拷贝版，固件同步拷贝后立即返回），
 *      与已验证可用的 hostapd_send_eapol()（esp_wpas_glue.c）完全同款；
 *      不再使用 esp_wifi_internal_tx_by_ref() 及自定义 netstack_buf。
 *   3. 恢复 RFC 2131 标准单播 DHCP 响应（DA=客户端 MAC、flags=0、
 *      IP 目的=yiaddr），替代广播诊断版。
 *   4. 删除 g_hmac_cnt/s_tx_cacheq 固件内部符号观测与 [TXOBS] 打印。
 * 
 *   恢复最小固件观测——g_hmac_cnt[10]（AP 接口 output_do 计数，反汇编
 *   40805966 递增）提交前后对比：esp_wifi_internal_tx 同步执行 output_do，
 *   返回后计数已更新——判断帧是否真正进入固件 TX 主链。
 *********************************/

#include <rtthread.h>
#include <stdint.h>
#include <string.h>
#include "esp_private/wifi.h"

/* 固件库导出符号——g_hmac_cnt+40（[10]）为 AP 接口 output_do
   TX 计数（ieee80211_output_do 反汇编 40805966 递增） */
extern uint32_t g_hmac_cnt;

/* ====== 配置 ====== */
#define AP_DHCPD_AP_IP           0x0A0A0001u   /* 10.10.0.1   网关/AP */
#define AP_DHCPD_NETMASK         0xFFFFFF00u   /* 255.255.255.0 */
#define AP_DHCPD_LEASE_BASE      0x0A0A0064u   /* 10.10.0.100 起始 */
#define AP_DHCPD_MAX_LEASES      8
#define AP_DHCPD_LEASE_SECONDS   86400

/* ====== 以太网协议常量 ====== */
#define ETH_TYPE_ARP             0x0806
#define ETH_TYPE_IPV4            0x0800
#define ARP_OP_REQUEST           1
#define ARP_OP_REPLY             2
#define IP_PROTO_UDP             17
#define DHCP_SERVER_PORT         67
#define DHCP_CLIENT_PORT         68
#define DHCP_MAGIC               0x63825363u

/* DHCP options */
#define DHCP_OPT_MSG_TYPE        53
#define DHCP_MSG_DISCOVER        1
#define DHCP_MSG_OFFER           2
#define DHCP_MSG_REQUEST         3
#define DHCP_MSG_ACK             5
#define DHCP_OPT_SERVER_ID       54
#define DHCP_OPT_LEASE_TIME      51
#define DHCP_OPT_SUBNET_MASK     1
#define DHCP_OPT_ROUTER          3
#define DHCP_OPT_DNS             6
#define DHCP_OPT_END             255

/* ====== 发送请求类型 ====== */
typedef enum
{
    DHCPD_TX_ARP_REPLY = 1,
    DHCPD_TX_DHCP_REPLY = 2,
} dhcpd_tx_type_t;

/* RX 回调只填写该描述符；dhcpd_tx 线程随后构造并发送实际以太网帧 */
typedef struct
{
    uint8_t  type;              /* dhcpd_tx_type_t */
    uint8_t  client_mac[6];
    uint8_t  arp_spa[4];        /* ARP 请求方 IP（网络序） */
    uint32_t xid;               /* DHCP xid */
    uint32_t yiaddr;            /* 分配给客户端的 IP */
    uint8_t  dhcp_msg_type;     /* DHCP_MSG_OFFER / DHCP_MSG_ACK */
} dhcpd_tx_req_t;

/* ====== 状态 ====== */
static uint8_t  s_ap_mac[6];
static uint8_t  s_lease_mac[AP_DHCPD_MAX_LEASES][6];
static uint32_t s_lease_ip[AP_DHCPD_MAX_LEASES];
static int      s_lease_next = 0;

/* pending 单槽：单生产者（AP RX 回调）、单消费者（dhcpd_tx 线程） */
static dhcpd_tx_req_t s_pending_req;
static volatile uint8_t s_pending_used = 0;

static struct rt_thread s_dhcpd_tx_thread;
/* 2026-11-16：RMT RGB 驱动使 DRAM 溢出 1424 B（原 99.81% 无余量）。
 * dhcp_tx 线程只做 memcpy + esp_wifi_internal_tx，无深调用链，3072→1536 省 1536 B，
 * 足以容纳 RMT 增量。若现场该线程栈溢出（list_thread 看 dhcp_tx），再另想腾挪。
 * 2026-11-18：再 1536→1280（省 256 B）。这是全工程**唯一**的静态栈数组，
 * 改它才真的动 dram0_0_seg；其余用户线程栈都走 rt_thread_create() 的堆分配。 */
static rt_uint8_t s_dhcpd_tx_stack[1280];
static rt_bool_t  s_tx_inited = RT_FALSE;   /* 静态线程只允许 init 一次，见 ap_dhcpd_init() */
/* 发送缓冲：仅 dhcpd_tx 线程使用；esp_wifi_internal_tx 是拷贝版，返回后可复用 */
static uint8_t s_tx_frame[512];

/* ====== 工具 ====== */
static uint16_t rd16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }
static uint32_t rd32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}
static void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void wr32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);  p[3] = (uint8_t)v;
}

/* IP 头校验和（RFC 1071） */
static uint16_t ip_checksum(const uint8_t *data, int len)
{
    uint32_t sum = 0;
    for (int i = 0; i + 1 < len; i += 2)
    {
        sum += (uint16_t)((data[i] << 8) | data[i + 1]);
    }
    if (len & 1)
    {
        sum += (uint16_t)(data[len - 1] << 8);
    }
    while (sum >> 16)
    {
        sum = (sum & 0xFFFF) + (sum >> 16);
    }
    return (uint16_t)~sum;
}

/* 查找/分配客户端租约 */
static int dhcpd_find_lease(const uint8_t *mac)
{
    for (int i = 0; i < AP_DHCPD_MAX_LEASES; i++)
    {
        if (memcmp(s_lease_mac[i], mac, 6) == 0)
        {
            return i;
        }
    }
    return -1;
}

static int dhcpd_alloc_lease(const uint8_t *mac)
{
    int idx = s_lease_next;
    s_lease_next = (s_lease_next + 1) % AP_DHCPD_MAX_LEASES;
    memcpy(s_lease_mac[idx], mac, 6);
    s_lease_ip[idx] = AP_DHCPD_LEASE_BASE + (uint32_t)idx;
    return idx;
}

/* ====== pending 请求投递 ====== */
static void dhcpd_tx_enqueue(const dhcpd_tx_req_t *req)
{
    /* RX 回调可能运行在 WiFi 固件任务甚至中断回调上下文，这里只关中断
       做 32 字节左右的结构拷贝（不动调度器），绝不在该上下文发送或打印。 */
    rt_base_t level = rt_hw_interrupt_disable();
    memcpy(&s_pending_req, req, sizeof(*req));
    s_pending_used = 1;
    rt_hw_interrupt_enable(level);
}

/* ====== dhcpd_tx 线程 ====== */
static void dhcpd_send_arp_reply(const dhcpd_tx_req_t *req)
{
    uint8_t *f = s_tx_frame;
    uint8_t *arp;

    memcpy(f, req->client_mac, 6);
    memcpy(f + 6, s_ap_mac, 6);
    wr16(f + 12, ETH_TYPE_ARP);

    arp = f + 14;
    wr16(arp + 0, 1);                 /* htype: Ethernet */
    wr16(arp + 2, 0x0800);            /* ptype: IPv4 */
    arp[4] = 6;                       /* hlen */
    arp[5] = 4;                       /* plen */
    wr16(arp + 6, ARP_OP_REPLY);
    memcpy(arp + 8, s_ap_mac, 6);     /* sender MAC = AP */
    wr32(arp + 14, AP_DHCPD_AP_IP);   /* sender IP = 网关 */
    memcpy(arp + 18, req->client_mac, 6);
    memcpy(arp + 24, req->arp_spa, 4);/* target IP = 请求方 IP */

    int ret = esp_wifi_internal_tx(WIFI_IF_AP, f, (uint16_t)(14 + 28));
    rt_kprintf("[DHCPD] ARP reply -> %02x:%02x:%02x:%02x:%02x:%02x len=%u ret=0x%x\r\n",
               req->client_mac[0], req->client_mac[1], req->client_mac[2],
               req->client_mac[3], req->client_mac[4], req->client_mac[5],
               (unsigned)(14 + 28), (unsigned)ret);
}

static void dhcpd_send_dhcp_reply(const dhcpd_tx_req_t *req)
{
    uint8_t pkt[300];
    uint8_t *d = pkt;
    int plen;
    uint8_t *f = s_tx_frame;
    uint8_t *ip;
    uint8_t *udp;
    int ip_len;
    int total;

    /* BOOTP/DHCP 载荷 */
    d[0] = 2;                      /* BOOTREPLY */
    d[1] = 1;                      /* htype: Ethernet */
    d[2] = 6;                      /* hlen */
    d[3] = 0;                      /* hops */
    wr32(d + 4, req->xid);
    wr16(d + 8, 0);                /* secs */
    wr16(d + 10, 0);               /* flags=0：标准单播响应（RFC 2131） */
    wr32(d + 12, 0);               /* ciaddr */
    wr32(d + 16, req->yiaddr);     /* yiaddr */
    wr32(d + 20, AP_DHCPD_AP_IP);  /* siaddr */
    wr32(d + 24, 0);               /* giaddr */
    memcpy(d + 28, req->client_mac, 6);       /* chaddr */
    memset(d + 34, 0, 16 + 64 + 128);         /* chaddr 余 + sname + file */
    wr32(d + 236, DHCP_MAGIC);     /* magic cookie @236 */

    {
        uint8_t *o = d + 240;      /* options */
        *o++ = DHCP_OPT_MSG_TYPE; *o++ = 1; *o++ = req->dhcp_msg_type;
        *o++ = DHCP_OPT_SERVER_ID; *o++ = 4; wr32(o, AP_DHCPD_AP_IP); o += 4;
        *o++ = DHCP_OPT_LEASE_TIME; *o++ = 4; wr32(o, AP_DHCPD_LEASE_SECONDS); o += 4;
        *o++ = DHCP_OPT_SUBNET_MASK; *o++ = 4; wr32(o, AP_DHCPD_NETMASK); o += 4;
        *o++ = DHCP_OPT_ROUTER; *o++ = 4; wr32(o, AP_DHCPD_AP_IP); o += 4;
        *o++ = DHCP_OPT_DNS; *o++ = 4; wr32(o, AP_DHCPD_AP_IP); o += 4;
        *o++ = DHCP_OPT_END;
        plen = (int)(o - d);
    }

    /* Ethernet II 头 */
    memcpy(f, req->client_mac, 6); /* DA = 客户端 MAC（单播） */
    memcpy(f + 6, s_ap_mac, 6);
    wr16(f + 12, ETH_TYPE_IPV4);

    /* IPv4 头 */
    ip = f + 14;
    ip_len = 20 + 8 + plen;
    total = 14 + ip_len;
    if (total > (int)sizeof(s_tx_frame))
    {
        rt_kprintf("[DHCPD] TX frame too large: %u\r\n", (unsigned)total);
        return;
    }
    ip[0] = 0x45; ip[1] = 0;
    wr16(ip + 2, (uint16_t)ip_len);
    wr16(ip + 4, 0);
    wr16(ip + 6, 0x4000);          /* DF */
    ip[8] = 0x40;                  /* TTL 64 */
    ip[9] = IP_PROTO_UDP;
    wr16(ip + 10, 0);              /* checksum 占位 */
    wr32(ip + 12, AP_DHCPD_AP_IP);
    wr32(ip + 16, req->yiaddr);    /* 目的 IP = yiaddr（RFC 2131 单播） */

    /* UDP 头 */
    udp = ip + 20;
    wr16(udp + 0, DHCP_SERVER_PORT);
    wr16(udp + 2, DHCP_CLIENT_PORT);
    wr16(udp + 4, (uint16_t)(8 + plen));
    wr16(udp + 6, 0);              /* UDP checksum 0 = 合法（不校验） */
    memcpy(udp + 8, pkt, plen);
    wr16(ip + 10, ip_checksum(ip, 20));

    /* 与 hostapd_send_eapol() 同款调用：拷贝版 esp_wifi_internal_tx，
       返回后 s_tx_frame 即可复用（固件内部已拷贝）。
       提交前后读 g_hmac_cnt[10]（AP 接口 output_do 计数）——
       esp_wifi_internal_tx 同步执行 output_do，返回后计数已更新：
       - hmac 递增 → 帧进入固件 output_do 主链（post_hmac_tx 已入队）
         → 问题在 pp 管道内；
       - hmac 不递增 → 帧未进固件主链（入口检查/接口状态问题）。 */
    volatile uint32_t *ghm = (volatile uint32_t *)&g_hmac_cnt;
    uint32_t hmac0 = ghm[10];
    int ret = esp_wifi_internal_tx(WIFI_IF_AP, f, (uint16_t)total);
    uint32_t hmac1 = ghm[10];
    rt_kprintf("[DHCPD] %s -> %02x:%02x:%02x:%02x:%02x:%02x xid=%08x "
               "yiaddr=%u.%u.%u.%u len=%u tx_ret=0x%x hmac=%u->%u\r\n",
               req->dhcp_msg_type == DHCP_MSG_OFFER ? "OFFER" : "ACK",
               req->client_mac[0], req->client_mac[1], req->client_mac[2],
               req->client_mac[3], req->client_mac[4], req->client_mac[5],
               (unsigned)req->xid,
               (unsigned)((req->yiaddr >> 24) & 0xFF),
               (unsigned)((req->yiaddr >> 16) & 0xFF),
               (unsigned)((req->yiaddr >> 8) & 0xFF),
               (unsigned)(req->yiaddr & 0xFF),
               (unsigned)total, (unsigned)ret,
               (unsigned)hmac0, (unsigned)hmac1);
    if (ret != 0)
    {
        rt_kprintf("[DHCPD] TX FAIL ret=0x%x len=%u\r\n",
                   (unsigned)ret, (unsigned)total);
    }
}

static void dhcpd_tx_thread_entry(void *parameter)
{
    (void)parameter;
    rt_kprintf("[DHCPD] TX thread running (polled, copy-TX, unicast)\r\n");

    while (1)
    {
        dhcpd_tx_req_t req;
        int pending = 0;

        rt_base_t level = rt_hw_interrupt_disable();
        if (s_pending_used)
        {
            memcpy(&req, &s_pending_req, sizeof(req));
            s_pending_used = 0;
            pending = 1;
        }
        rt_hw_interrupt_enable(level);

        if (!pending)
        {
            rt_thread_mdelay(5);
            continue;
        }

        if (req.type == DHCPD_TX_ARP_REPLY)
        {
            dhcpd_send_arp_reply(&req);
        }
        else if (req.type == DHCPD_TX_DHCP_REPLY)
        {
            dhcpd_send_dhcp_reply(&req);
        }
    }
}

/* ====== 帧处理（AP RX 回调上下文，只解析 + 投递描述符） ====== */

/* ARP 请求 → 应答网关 IP */
static void dhcpd_handle_arp(const uint8_t *arp, const uint8_t *src_mac)
{
    uint16_t oper = rd16(arp + 6);

    if (oper != ARP_OP_REQUEST)
    {
        return;
    }
    /* ARP 目标协议地址是网络序（大端）——
       原 memcpy 小端拷贝导致字节反转（0x0A0A0001 → 0x01000A0A），
       与 AP_DHCPD_AP_IP 永不匹配 → ARP 应答从未触发（手机网关不可达）。 */
    uint32_t tpa = rd32(arp + 24);
    if (tpa != AP_DHCPD_AP_IP)
    {
        return;                   /* 只应答自己的 IP */
    }

    dhcpd_tx_req_t req;
    memset(&req, 0, sizeof(req));
    req.type = DHCPD_TX_ARP_REPLY;
    memcpy(req.client_mac, src_mac, 6);
    memcpy(req.arp_spa, arp + 14, 4);   /* 请求方 IP */
    dhcpd_tx_enqueue(&req);
}

/* DHCP 报文（UDP 67 载荷，BOOTP 布局） */
static void dhcpd_handle_dhcp(const uint8_t *dhcp, const uint8_t *src_mac,
                              int avail)
{
    int opt_len;
    int i;
    const uint8_t *o;
    uint8_t msg_type = 0;
    uint32_t xid;
    int idx;
    dhcpd_tx_req_t req;

    if (avail < 240 || rd32(dhcp + 236) != DHCP_MAGIC)
    {
        return;                   /* 非 DHCP 报文 */
    }

    /* xid 必须按【网络字节序（大端）】读取——
       DHCP 报文 xid 字段是 big-endian，RISC-V 主机是小端；
       原 memcpy 直接拷贝 4 字节导致字节反转（0xCAFE1889 → 0x8918FECA），
       OFFER 的 xid 与客户端 DISCOVER 不匹配 → 客户端丢弃 OFFER →
       手机始终卡"获取 IP 地址"（171 轮 ap_dhcpd 创建起即存在；
       199/200 轮板 B [RX] 收到 OFFER 但 xid=8918feca 证实反转）。 */
    xid = rd32(dhcp + 4);
    opt_len = avail - 240;
    o = dhcp + 240;
    i = 0;

    /* 扫描 options 找消息类型（53） */
    while (i < opt_len && o[0] != DHCP_OPT_END)
    {
        if (o[0] == 0)
        {
            o++;
            i++;
            continue;
        }
        if (i + 2 > opt_len)
        {
            break;
        }
        if (o[0] == DHCP_OPT_MSG_TYPE && o[1] >= 1)
        {
            msg_type = o[2];
            break;
        }
        i += 2 + o[1];
        o += 2 + o[1];
    }

    if (msg_type != DHCP_MSG_DISCOVER && msg_type != DHCP_MSG_REQUEST)
    {
        return;
    }

    idx = dhcpd_find_lease(src_mac);
    if (idx < 0)
    {
        idx = dhcpd_alloc_lease(src_mac);
    }

    memset(&req, 0, sizeof(req));
    req.type = DHCPD_TX_DHCP_REPLY;
    memcpy(req.client_mac, src_mac, 6);
    req.xid = xid;
    req.yiaddr = s_lease_ip[idx];
    req.dhcp_msg_type = (msg_type == DHCP_MSG_DISCOVER) ? DHCP_MSG_OFFER : DHCP_MSG_ACK;
    dhcpd_tx_enqueue(&req);
}

/* ====== 对外接口 ====== */

/* AP 数据帧入口：由 drv_wifi.c 的 wifi_ap_receive 调用。
   本函数只做协议解析与 pending 描述符投递，不发送、不打印、不阻塞。 */
void ap_dhcpd_rx(void *buffer, uint16_t len)
{
    const uint8_t *frame = (const uint8_t *)buffer;
    uint16_t type;

    if (len < 14)
    {
        return;
    }
    type = rd16(frame + 12);
    const uint8_t *src_mac = frame + 6;

    if (type == ETH_TYPE_ARP && len >= 14 + 28)
    {
        dhcpd_handle_arp(frame + 14, src_mac);
    }
    else if (type == ETH_TYPE_IPV4 && len >= 14 + 20 + 8)
    {
        const uint8_t *ip = frame + 14;
        if (ip[0] == 0x45 && ip[9] == IP_PROTO_UDP)
        {
            int ip_hdr_len = (ip[0] & 0x0F) * 4;
            if (ip_hdr_len < 20)
            {
                return;
            }
            const uint8_t *udp = ip + ip_hdr_len;
            if ((int)(udp - frame) + 8 > (int)len)
            {
                return;
            }
            if (rd16(udp + 2) == DHCP_SERVER_PORT)
            {
                const uint8_t *dhcp = udp + 8;
                int avail = (int)len - (int)(dhcp - frame);
                if (avail > 0)
                {
                    dhcpd_handle_dhcp(dhcp, src_mac, avail);
                }
            }
        }
    }
}

/* 初始化：记录 AP MAC + 创建 dhcpd_tx 发送线程
 *
 * 注意：本函数每次进 AP/NEXT 模式都会被调用，而 s_dhcpd_tx_thread 是静态对象，
 * rt_thread_init() 只能对同一个静态对象执行一次 —— 第二次会触发
 * rt_object_init() 的 RT_ASSERT(obj != object) 直接断言崩溃
 * （现象：wmode next / wmode ap 切换时 [AP-EVT] AP STARTED 之后立刻 assert）。
 * 因此线程只建一次，后续调用只刷新 MAC 与租约表。
 * dhcp_tx 本身是常驻轮询线程（mdelay(5) + 查 s_pending_used），与 AP 状态无关，
 * AP 停掉后继续跑没有副作用。 */
void ap_dhcpd_init(const uint8_t *ap_mac)
{
    memcpy(s_ap_mac, ap_mac, 6);
    memset(s_lease_mac, 0, sizeof(s_lease_mac));
    memset(s_lease_ip, 0, sizeof(s_lease_ip));
    s_lease_next = 0;
    s_pending_used = 0;

    if (!s_tx_inited)
    {
        rt_err_t iret = rt_thread_init(&s_dhcpd_tx_thread, "dhcp_tx",
                                       dhcpd_tx_thread_entry, RT_NULL,
                                       s_dhcpd_tx_stack,
                                       sizeof(s_dhcpd_tx_stack),
                                       10, 10);
        if (iret == RT_EOK)
        {
            rt_thread_startup(&s_dhcpd_tx_thread);
            s_tx_inited = RT_TRUE;
        }
        else
        {
            rt_kprintf("[DHCPD] TX thread init failed: %d\r\n", (int)iret);
        }
    }

    rt_kprintf("[DHCPD] AP %02x:%02x:%02x:%02x:%02x:%02x gw=%u.%u.%u.%u pool=%u.%u.%u.%u-%u\r\n",
               ap_mac[0], ap_mac[1], ap_mac[2], ap_mac[3], ap_mac[4], ap_mac[5],
               (unsigned)((AP_DHCPD_AP_IP >> 24) & 0xFF), (unsigned)((AP_DHCPD_AP_IP >> 16) & 0xFF),
               (unsigned)((AP_DHCPD_AP_IP >> 8) & 0xFF), (unsigned)(AP_DHCPD_AP_IP & 0xFF),
               (unsigned)((AP_DHCPD_LEASE_BASE >> 24) & 0xFF), (unsigned)((AP_DHCPD_LEASE_BASE >> 16) & 0xFF),
               (unsigned)((AP_DHCPD_LEASE_BASE >> 8) & 0xFF), (unsigned)(AP_DHCPD_LEASE_BASE & 0xFF),
               (unsigned)((AP_DHCPD_LEASE_BASE + AP_DHCPD_MAX_LEASES - 1) & 0xFF));
}