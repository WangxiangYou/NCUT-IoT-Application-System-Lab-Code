/*****************************************************************************
 *  net_sta —— STA 网络设备组件
 *
 *  一、职责边界（这是与旧 wifi_if 最大的区别）
 *  本组件负责"从一无所知到能收发 IP 包"的全过程：
 *      rt_wlan 关联 -> DHCP 取地址 -> ARP 解析网关 -> NET_UP
 *  上层（mqtt_client）拿到的 net_status_t 里 ip/rssi 都是真实值，
 *  不需要自己再实现一遍 DHCP。旧实现把 DHCP 放在 MQTT 应用里，
 *  导致"网络设备"这个概念是残缺的——连了 Wi-Fi 却不知道自己的 IP。
 *
 *  二、为什么不做 AP/NEXT
 *  AP 与配网是另外的组件（net_ap / net_prov）。本 BSP 的 drv_wlan_mode()
 *  是单模式（无 APSTA），一个固件里只能有一个。装配器在清单层面强制互斥，
 *  所以这里根本不需要"模式切换"这套状态机，也就不存在
 *  "STA 模式被切换到 AP" 这类问题。
 *
 *  三、线程与事件
 *  rt_wlan 的事件回调跑在 ESP-IDF 系统任务里，不能打印、不能阻塞、不能写 NVS。
 *  回调只置两个 volatile 标志，worker 线程（优先级 16）每 100 ms 消费一次。
 *  这是 DECISIONS.md D-015「重连只有一个执行点」的延续。
 *
 *  四、重连策略
 *  指数退避 1/2/4/8/16 s，封顶 16 s 后持续重试（不回退到别的模式——
 *  也没有别的模式可回）。旧实现在第 5 次失败后自动回 AP，对纯 STA 固件
 *  来说等于"永久掉线"，这里明确不这么做。
 *****************************************************************************/
#include <rtthread.h>
#include <rtdevice.h>
#include <string.h>

/* esp_wifi 私有类型与省电/RSSI 接口。这是 kb/facts/capabilities.md 记录的
 * 必要破例：RT-Thread 的 ops 里 get_rssi / set_ps 是空桩，只能直接调厂商 API。
 * 破例只在本 .c 内，net_port 之外不传给任何人。 */
#include "esp_wifi.h"

#include "dev_net.h"
#include "net_port.h"
#include "run_log.h"
#include "run_task.h"
#include "run_time.h"

/* ---------------- 可调参数 ---------------- */
#ifndef STA_WORKER_PRIO
#define STA_WORKER_PRIO       16
#endif
#ifndef STA_WORKER_STACK
#define STA_WORKER_STACK      2048
#endif
#ifndef STA_TICK_MS
#define STA_TICK_MS           100u
#endif

#define STA_DHCP_XID          0xCAFE1889u
#define STA_DHCP_RETRY_MS     2000u
#define STA_DHCP_MAX_TRIES    5u
#define STA_ARP_RETRY_MS      1000u
#define STA_ARP_MAX_TRIES     3u
#define STA_LINK_TIMEOUT_MS   15000u
#define STA_BACKOFF_MAX_MS    16000u

/* DHCP 阶段：等 OFFER 还是等 ACK。两者共用 s_dhcp_tries 计时。 */
#define DHCP_STAGE_OFFER      0u
#define DHCP_STAGE_ACK        1u

typedef enum
{
    STA_IDLE = 0,       /* 未连接，等退避到点 */
    STA_LINKING,        /* 已发起关联，等 L2 事件 */
    STA_DHCP,           /* L2 通，取地址中 */
    STA_ARP,            /* 有地址，解析网关 MAC */
    STA_UP,             /* 可收发 */
} sta_state_t;

static sta_state_t s_state    = STA_IDLE;
static rt_bool_t   s_want_up  = RT_FALSE;   /* 用户是否要求保持连接 */

static char s_ssid[33];
static char s_pwd[65];

static rt_uint8_t  s_mac[6];
static rt_uint32_t s_ip;
static rt_uint32_t s_gw;
static rt_uint8_t  s_gw_mac[6];
static rt_bool_t   s_gw_mac_ok;

static rt_uint32_t s_offer_ip;
static rt_uint32_t s_server_ip;
static rt_uint8_t  s_dhcp_stage;
static rt_uint8_t  s_dhcp_tries;
static rt_uint8_t  s_arp_tries;
static rt_uint32_t s_peer_arp_ms;       /* 同网段 peer ARP 的重试时刻 */
static rt_uint8_t  s_backoff_step;

static rt_uint32_t s_phase_ms;      /* 当前阶段开始时刻 */
static rt_uint32_t s_next_try_ms;   /* 下次尝试时刻 */

/* 回调 -> worker 的事件标志。只能由 IDF 任务写、worker 清。 */
static volatile rt_bool_t s_ev_l2_up;
static volatile rt_bool_t s_ev_l2_down;

/* ---------------- 事件回调（IDF 系统任务上下文：只置位） ---------------- */
static void on_sta_connected(int event, struct rt_wlan_buff *buff, void *param)
{
    (void)event; (void)buff; (void)param;
    s_ev_l2_up = RT_TRUE;
}

static void on_sta_disconnected(int event, struct rt_wlan_buff *buff, void *param)
{
    (void)event; (void)buff; (void)param;
    s_ev_l2_down = RT_TRUE;
}

static void on_sta_fail(int event, struct rt_wlan_buff *buff, void *param)
{
    (void)event; (void)buff; (void)param;
    s_ev_l2_down = RT_TRUE;
}

/* ---------------- DHCP 报文 ---------------- */
static rt_size_t build_dhcp(rt_uint8_t *dhcp, rt_uint8_t msg_type,
                            rt_uint32_t xid, rt_uint32_t req_ip,
                            rt_uint32_t server_ip)
{
    rt_uint8_t *o;

    dhcp[0] = 1;                        /* BOOTREQUEST */
    dhcp[1] = 1;                        /* 以太网 */
    dhcp[2] = 6;                        /* 硬件地址长度 */
    dhcp[3] = 0;
    net_port_wr32(dhcp + 4, xid);
    net_port_wr16(dhcp + 8, 0);         /* secs */
    net_port_wr16(dhcp + 10, 0);        /* flags = 单播 */
    net_port_wr32(dhcp + 12, 0);        /* ciaddr */
    net_port_wr32(dhcp + 16, 0);        /* yiaddr */
    net_port_wr32(dhcp + 20, 0);        /* siaddr */
    net_port_wr32(dhcp + 24, 0);        /* giaddr */
    rt_memcpy(dhcp + 28, s_mac, 6);     /* chaddr */
    rt_memset(dhcp + 34, 0, 16 + 64 + 128);
    net_port_wr32(dhcp + 236, 0x63825363u);   /* magic cookie */

    o = dhcp + 240;
    *o++ = 53; *o++ = 1; *o++ = msg_type;

    if (msg_type == 3u)                 /* REQUEST */
    {
        *o++ = 50; *o++ = 4; net_port_wr32(o, req_ip);     o += 4;
        *o++ = 54; *o++ = 4; net_port_wr32(o, server_ip);  o += 4;
    }
    else                                /* DISCOVER：请求子网掩码/路由/DNS/域名 */
    {
        *o++ = 55; *o++ = 4; *o++ = 1; *o++ = 3; *o++ = 6; *o++ = 15;
    }
    *o++ = 255;

    return (rt_size_t)(o - dhcp);
}

static rt_err_t send_dhcp(rt_uint8_t msg_type, rt_uint32_t req_ip,
                          rt_uint32_t server_ip)
{
    rt_uint8_t frame[14 + 20 + 8 + 300];
    rt_uint8_t dhcp[300];
    rt_size_t  plen;
    rt_size_t  udp_len;
    rt_size_t  total;
    rt_uint8_t *ip;
    rt_uint8_t *udp;

    plen    = build_dhcp(dhcp, msg_type, STA_DHCP_XID, req_ip, server_ip);
    udp_len = 8u + plen;
    total   = 14u + 20u + udp_len;

    rt_memset(frame, 0xFF, 6);          /* DA = 广播 */
    rt_memcpy(frame + 6, s_mac, 6);
    net_port_wr16(frame + 12, 0x0800u);

    ip = frame + 14;
    ip[0] = 0x45;
    ip[1] = 0;
    net_port_wr16(ip + 2, (rt_uint16_t)(20u + udp_len));
    net_port_wr16(ip + 4, 0);
    net_port_wr16(ip + 6, 0x4000u);     /* DF */
    ip[8] = 64;                         /* TTL */
    ip[9] = NET_PORT_PROTO_UDP;
    net_port_wr16(ip + 10, 0);
    net_port_wr32(ip + 12, 0);          /* src 0.0.0.0（还没有地址） */
    net_port_wr32(ip + 16, 0xFFFFFFFFu);
    net_port_wr16(ip + 10, net_port_csum(ip, 20));

    udp = ip + 20;
    net_port_wr16(udp + 0, 68);
    net_port_wr16(udp + 2, 67);
    net_port_wr16(udp + 4, (rt_uint16_t)udp_len);
    net_port_wr16(udp + 6, 0);
    rt_memcpy(udp + 8, dhcp, plen);
    {
        /* 计算结果 0 要填 0xFFFF：部分网关拒绝 checksum=0 的 DHCP 报文。 */
        rt_uint16_t c = net_port_csum_l4(ip, udp, udp_len, NET_PORT_PROTO_UDP);
        net_port_wr16(udp + 6, (c != 0u) ? c : 0xFFFFu);
    }

    return net_port_tx(frame, total);
}

/* ---------------- ARP 请求（解析网关 MAC） ---------------- */
static rt_err_t send_arp_request(rt_uint32_t target_ip)
{
    rt_uint8_t  frame[42];
    rt_uint8_t *arp = frame + 14;

    rt_memset(frame, 0xFF, 6);
    rt_memcpy(frame + 6, s_mac, 6);
    net_port_wr16(frame + 12, 0x0806u);

    net_port_wr16(arp + 0, 1);          /* htype = 以太网 */
    net_port_wr16(arp + 2, 0x0800u);    /* ptype = IPv4 */
    arp[4] = 6;
    arp[5] = 4;
    net_port_wr16(arp + 6, 1);          /* op = REQUEST */
    rt_memcpy(arp + 8, s_mac, 6);       /* SHA */
    net_port_wr32(arp + 14, s_ip);      /* SPA */
    rt_memset(arp + 18, 0, 6);          /* THA */
    net_port_wr32(arp + 24, target_ip); /* TPA */

    return net_port_tx(frame, sizeof(frame));
}

/* ---------------- 帧处理（net_port 分发过来） ---------------- */
static rt_bool_t dhcp_rx(const rt_uint8_t *ip, rt_size_t ip_len)
{
    const rt_uint8_t *udp;
    const rt_uint8_t *dhcp;
    rt_uint16_t hl;
    rt_uint32_t xid;
    rt_uint32_t yi;
    rt_uint32_t router = 0;
    rt_uint32_t server_id = 0;
    rt_uint8_t  mt = 0;
    rt_size_t   opt_len;
    const rt_uint8_t *o;
    rt_size_t   i;

    (void)ip_len;

    hl = (rt_uint16_t)((ip[0] & 0x0Fu) * 4u);
    if (hl < 20u)
    {
        return RT_FALSE;
    }
    udp = ip + hl;

    /* 按**源端口** 67 识别服务器报文。用它而不是目的端口 68：
     * 部分路由器会对广播 DISCOVER 回**单播** OFFER，但源端口一定还是 67。
     * 历史实现按 dport==67 过滤，永远不匹配（服务器→客户端 dport 是 68）。 */
    if (net_port_rd16(udp + 0) != 67u)
    {
        return RT_FALSE;
    }

    dhcp = udp + 8;
    xid  = net_port_rd32(dhcp + 4);
    if (xid != STA_DHCP_XID)
    {
        return RT_FALSE;                /* 不是我这一轮的应答 */
    }
    yi = net_port_rd32(dhcp + 16);

    opt_len = 300u;                     /* 由 ip_len 收敛，见下 */
    if (ip_len > (rt_size_t)((dhcp - ip) + 240u))
    {
        opt_len = ip_len - (rt_size_t)(dhcp - ip) - 240u;
    }
    else
    {
        return RT_FALSE;
    }

    o = dhcp + 240;
    i = 0;
    while ((i + 1u < opt_len) && (o[0] != 255u))
    {
        if (o[0] == 0u)
        {
            o++; i++;
            continue;
        }
        if ((o[0] == 53u) && (o[1] >= 1u))
        {
            mt = o[2];
        }
        if ((o[0] == 3u) && (o[1] >= 4u))
        {
            router = net_port_rd32(o + 2);
        }
        if ((o[0] == 54u) && (o[1] >= 4u))
        {
            server_id = net_port_rd32(o + 2);
        }
        i += (rt_size_t)(2u + o[1]);
        o += (rt_size_t)(2u + o[1]);
    }

    if ((mt == 2u) && (s_dhcp_stage == DHCP_STAGE_OFFER))
    {
        s_offer_ip = yi;
        if (router != 0u)
        {
            s_gw = router;
        }
        if (server_id != 0u)
        {
            s_server_ip = server_id;
        }
        s_dhcp_stage = DHCP_STAGE_ACK;
        s_dhcp_tries = 0u;
        (void)send_dhcp(3u, s_offer_ip, s_server_ip);   /* REQUEST */
        return RT_TRUE;
    }

    if (mt == 5u)
    {
        s_ip = yi;
        if (router != 0u)
        {
            s_gw = router;
        }
        if (s_gw == 0u)
        {
            /* 没拿到 option 3 时退化为 .1：比"永远解析不到网关"好，
             * 且 ARP 失败会显式报错，不会静默。 */
            s_gw = (s_ip & 0xFFFFFF00u) | 1u;
        }
        log_printf("[NET] DHCP ACK ip=%u.%u.%u.%u gw=%u.%u.%u.%u\r\n",
                   (unsigned)((s_ip >> 24) & 0xFF), (unsigned)((s_ip >> 16) & 0xFF),
                   (unsigned)((s_ip >> 8) & 0xFF),  (unsigned)(s_ip & 0xFF),
                   (unsigned)((s_gw >> 24) & 0xFF), (unsigned)((s_gw >> 16) & 0xFF),
                   (unsigned)((s_gw >> 8) & 0xFF),  (unsigned)(s_gw & 0xFF));

        s_state      = STA_ARP;
        s_phase_ms   = run_ms();
        s_arp_tries  = 0u;
        (void)send_arp_request(s_gw);
        return RT_TRUE;
    }

    return RT_FALSE;
}

static rt_bool_t arp_rx(const rt_uint8_t *arp, rt_size_t arp_len)
{
    rt_uint32_t spa;
    rt_uint32_t tpa;

    if (arp_len < 28u)
    {
        return RT_FALSE;
    }
    if (net_port_rd16(arp + 6) != 2u)   /* op = REPLY */
    {
        return RT_FALSE;
    }

    spa = net_port_rd32(arp + 14);
    tpa = net_port_rd32(arp + 24);

    /* 校验发送方：网关，或上层请求的同网段远端主机；目标必须是我们自己。
     * 少了 tpa 校验，局域网里任何一台机器的 ARP 应答都会被当成网关。 */
    if (tpa != s_ip)
    {
        return RT_FALSE;
    }

    if (spa == s_gw)
    {
        rt_memcpy(s_gw_mac, arp + 8, 6);
        s_gw_mac_ok = RT_TRUE;
        log_printf("[NET] gateway mac %02x:%02x:%02x:%02x:%02x:%02x\r\n",
                   s_gw_mac[0], s_gw_mac[1], s_gw_mac[2],
                   s_gw_mac[3], s_gw_mac[4], s_gw_mac[5]);
        return RT_TRUE;
    }

    if (spa == net_port_get_peer_req())
    {
        net_port_set_peer_mac(arp + 8);
        log_printf("[NET] peer mac %02x:%02x:%02x:%02x:%02x:%02x\r\n",
                   arp[8], arp[9], arp[10], arp[11], arp[12], arp[13]);
        return RT_TRUE;
    }

    return RT_FALSE;
}

/* ---------------- 状态推进 ---------------- */
static void sta_fail(const char *why)
{
    rt_uint32_t wait;
    net_l3_t    l3;

    log_printf("[NET] down: %s, retry in ", why);

    s_state      = STA_IDLE;
    s_gw_mac_ok  = RT_FALSE;
    s_ip         = 0u;
    s_dhcp_stage = DHCP_STAGE_OFFER;

    /* 立刻作废 L3：链路已断，协议客户端若继续用旧 IP/网关 MAC 组帧，
     * 发出的包必然石沉大海，还会被误判成 broker 的问题。 */
    rt_memset(&l3, 0, sizeof(l3));
    net_port_set_l3(&l3);
    net_port_request_peer(0u);          /* 作废同网段 peer 解析结果 */

    if (s_backoff_step < 4u)
    {
        s_backoff_step++;
    }
    wait = 1000u << (s_backoff_step - 1u);   /* 1/2/4/8/16 s */
    if (wait > STA_BACKOFF_MAX_MS)
    {
        wait = STA_BACKOFF_MAX_MS;
    }
    s_next_try_ms = run_ms() + wait;

    log_printf("%u ms\r\n", (unsigned)wait);
}

static rt_err_t sta_connect_now(void)
{
    log_printf("[NET] connecting to \"%s\" ...\r\n", s_ssid);

    s_state      = STA_LINKING;
    s_phase_ms   = run_ms();
    s_ev_l2_up   = RT_FALSE;
    s_ev_l2_down = RT_FALSE;

    if (rt_wlan_connect(s_ssid, s_pwd) != RT_EOK)
    {
        /* 扫描阶段就失败时框架不发事件（坑 52），必须在这里主动推进，
         * 否则会停在本状态等到超时，用户看到的是"卡住不动"。 */
        sta_fail("connect call failed");
        return -RT_ERROR;
    }
    return RT_EOK;
}

static void sta_on_l2_up(void)
{
    if (s_state != STA_LINKING)
    {
        return;
    }

    log_printf("[NET] L2 up, dhcp start\r\n");

    (void)net_port_get_mac(s_mac);

    /* 补设省电：sta_op_init() 早于 esp_wifi_start，彼时 WiFi 可能未就绪
     * （0x3001）导致 set_ps 失败。关联成功后硬件必然 ready，这里再设一次，
     * 兑现 init 处注释的承诺。省电开启会让 AP 缓存下行单播（DHCP ACK / TCP
     * ACK），是此前"连上却收不到 ACK"类问题的根源。 */
    (void)esp_wifi_set_ps(WIFI_PS_NONE);

    s_state      = STA_DHCP;
    s_dhcp_stage = DHCP_STAGE_OFFER;
    s_dhcp_tries = 0u;
    s_phase_ms   = run_ms();

    (void)send_dhcp(1u, 0u, 0u);        /* DISCOVER */
}

static void sta_tick(void)
{
    switch (s_state)
    {
    case STA_IDLE:
        if ((s_want_up == RT_TRUE) &&
            ((rt_int32_t)(run_ms() - s_next_try_ms) >= 0))
        {
            (void)sta_connect_now();
        }
        break;

    case STA_LINKING:
        if (run_elapsed(s_phase_ms, STA_LINK_TIMEOUT_MS) == RT_TRUE)
        {
            sta_fail("link timeout");
        }
        break;

    case STA_DHCP:
        if (run_elapsed(s_phase_ms, STA_DHCP_RETRY_MS) == RT_TRUE)
        {
            s_phase_ms = run_ms();
            s_dhcp_tries++;
            if (s_dhcp_tries >= STA_DHCP_MAX_TRIES)
            {
                sta_fail("dhcp timeout");
            }
            else if (s_dhcp_stage == DHCP_STAGE_OFFER)
            {
                (void)send_dhcp(1u, 0u, 0u);
            }
            else
            {
                (void)send_dhcp(3u, s_offer_ip, s_server_ip);
            }
        }
        break;

    case STA_ARP:
        if (run_elapsed(s_phase_ms, STA_ARP_RETRY_MS) == RT_TRUE)
        {
            s_phase_ms = run_ms();
            s_arp_tries++;
            if (s_arp_tries >= STA_ARP_MAX_TRIES)
            {
                sta_fail("arp timeout");
            }
            else
            {
                (void)send_arp_request(s_gw);
            }
        }
        break;

    case STA_UP:
        /* 掉线由事件切回 IDLE；这里不做周期探测，
         * 上层（mqtt_client）的 keepalive 本身就能发现链路已死。
         *
         * 同网段直连：上层请求的远端 IP 需要解析器 MAC。每 1 s 发一次 ARP，
         * 收到应答后 arp_rx 会写入 net_port，这里检测请求仍然有效就停发。 */
        {
            rt_uint32_t peer = net_port_get_peer_req();
            rt_uint8_t  dummy[6];

            if ((peer != 0u) &&
                (net_port_get_peer_mac(peer, dummy) != RT_TRUE) &&
                (run_elapsed(s_peer_arp_ms, STA_ARP_RETRY_MS) == RT_TRUE))
            {
                s_peer_arp_ms = run_ms();
                (void)send_arp_request(peer);
            }
        }
        break;

    default:
        s_state = STA_IDLE;
        break;
    }
}

static void sta_worker(void *arg)
{
    (void)arg;

    for (;;)
    {
        run_delay_ms(STA_TICK_MS);

        if (s_ev_l2_up == RT_TRUE)
        {
            s_ev_l2_up = RT_FALSE;
            sta_on_l2_up();
        }
        if (s_ev_l2_down == RT_TRUE)
        {
            s_ev_l2_down = RT_FALSE;
            if ((s_state != STA_IDLE) && (s_want_up == RT_TRUE))
            {
                sta_fail("link lost");
            }
        }

        sta_tick();

        /* ARP 成功即进入可用状态。放在 tick 之后，保证同一轮里
         * 刚拿到的网关 MAC 能立即生效。 */
        if ((s_state == STA_ARP) && (s_gw_mac_ok == RT_TRUE))
        {
            net_l3_t l3;

            s_state        = STA_UP;
            s_backoff_step = 0u;

            /* 把 L3 信息交给 net_port：协议客户端（mqtt_client）靠它组帧，
             * 不需要认识 net_sta。 */
            l3.ip         = s_ip;
            l3.gw         = s_gw;
            l3.gw_mac_ok  = RT_TRUE;
            rt_memcpy(l3.gw_mac, s_gw_mac, sizeof(l3.gw_mac));
            net_port_set_l3(&l3);

            log_printf("[NET] up, ip=%u.%u.%u.%u\r\n",
                       (unsigned)((s_ip >> 24) & 0xFF), (unsigned)((s_ip >> 16) & 0xFF),
                       (unsigned)((s_ip >> 8) & 0xFF),  (unsigned)(s_ip & 0xFF));
        }
    }
}

/* ---------------- netdev_ops ---------------- */
static rt_err_t sta_op_init(dev_handle_t *d)
{
    static const task_cfg_t s_cfg =
    {
        "net_sta", sta_worker, RT_NULL, STA_WORKER_PRIO, STA_WORKER_STACK, 10
    };
    rt_device_t dev;

    (void)d;

    /* 必须先把 wlan0 设为 STATION：框架的 rt_wlan_connect()/scan() 都先查
     * _sta_is_null()，而 _sta_mgnt.device 只在 rt_wlan_set_mode(STATION) 时
     * 赋值（dev_wlan_mgnt.c）。漏掉这句时 rt_wlan_connect() 同步返回
     * -RT_EIO，表现为 "connect call failed" 且不产生扫描/关联/任何 reason。
     * 旧 wifi_drv.c 有此调用，组件化迁移时丢失；net_ap 侧保留在 net_ap.c。 */
    dev = rt_device_find(RT_WLAN_DEVICE_STA_NAME);
    if (dev == RT_NULL)
    {
        return -RT_ERROR;
    }
    if (rt_wlan_set_mode(dev->parent.name, RT_WLAN_STATION) != RT_EOK)
    {
        return -RT_ERROR;
    }

    if (net_port_init(WIFI_IF_STA) != RT_EOK)
    {
        return -RT_ERROR;
    }
    if (net_port_rx_register(NET_PORT_PROTO_UDP, 68u, "dhcp", dhcp_rx) != RT_EOK)
    {
        return -RT_ERROR;
    }
    if (net_port_arp_register("arp", arp_rx) != RT_EOK)
    {
        return -RT_ERROR;
    }

    rt_wlan_register_event_handler(RT_WLAN_EVT_STA_CONNECTED,      on_sta_connected,    RT_NULL);
    rt_wlan_register_event_handler(RT_WLAN_EVT_STA_DISCONNECTED,   on_sta_disconnected, RT_NULL);
    rt_wlan_register_event_handler(RT_WLAN_EVT_STA_CONNECTED_FAIL, on_sta_fail,         RT_NULL);

    /* 省电必须关：省电模式会缓存下行单播帧，DHCP OFFER/ACK 首当其冲。
     * 上电时 WiFi 可能还没就绪（0x3001），失败不算错，连接后再补一次。 */
    (void)esp_wifi_set_ps(WIFI_PS_NONE);

    return task_start(&s_cfg);
}

static rt_err_t sta_op_open(dev_handle_t *d, const char *ssid, const char *pwd)
{
    (void)d;

    if ((ssid == RT_NULL) || (ssid[0] == '\0'))
    {
        return -RT_EINVAL;
    }

    rt_strncpy(s_ssid, ssid, sizeof(s_ssid) - 1u);
    s_ssid[sizeof(s_ssid) - 1u] = '\0';
    rt_strncpy(s_pwd, (pwd != RT_NULL) ? pwd : "", sizeof(s_pwd) - 1u);
    s_pwd[sizeof(s_pwd) - 1u] = '\0';

    /* 重新 open 一律先断开：否则底层会认为"已在连接中"而什么都不做，
     * 表现为换了凭证却不生效（旧 wifi_if 的真实缺陷）。 */
    if (rt_wlan_is_ready() == RT_TRUE)
    {
        (void)rt_wlan_disconnect();
    }

    s_backoff_step = 0u;
    s_want_up      = RT_TRUE;
    s_ev_l2_down   = RT_FALSE;

    /* 立即在调用方上下文发起，避免最多 100 ms 的 tick 延迟；
     * 失败也不返回错误——退避重连会接管，调用方不该因此中断业务。 */
    if (sta_connect_now() != RT_EOK)
    {
        log_printf("[NET] first connect attempt failed, will retry\r\n");
    }
    return RT_EOK;
}

static rt_err_t sta_op_close(dev_handle_t *d)
{
    (void)d;

    s_want_up    = RT_FALSE;
    s_state      = STA_IDLE;
    s_ev_l2_up   = RT_FALSE;
    s_ev_l2_down = RT_FALSE;
    s_ip         = 0u;
    s_gw_mac_ok  = RT_FALSE;

    (void)rt_wlan_disconnect();
    return RT_EOK;
}

static rt_err_t sta_op_status(dev_handle_t *d, net_status_t *out)
{
    (void)d;

    if (out == RT_NULL)
    {
        return -RT_EINVAL;
    }

    switch (s_state)
    {
    case STA_UP:       out->state = NET_UP;         break;
    case STA_IDLE:     out->state = NET_DOWN;       break;
    default:           out->state = NET_CONNECTING; break;
    }

    out->ip   = (out->state == NET_UP) ? s_ip : 0u;
    out->rssi = 0;
    if (out->state != NET_DOWN)
    {
        rt_int32_t rssi = 0;
        if (esp_wifi_sta_get_rssi(&rssi) == ESP_OK)
        {
            out->rssi = rssi;
        }
    }
    return RT_EOK;
}

static rt_err_t sta_op_reconnect(dev_handle_t *d)
{
    (void)d;

    if (s_ssid[0] == '\0')
    {
        return -RT_EINVAL;
    }

    s_want_up      = RT_TRUE;
    s_backoff_step = 0u;
    s_next_try_ms  = run_ms();

    if (rt_wlan_is_ready() == RT_TRUE)
    {
        (void)rt_wlan_disconnect();
    }
    s_state = STA_IDLE;
    return RT_EOK;
}

static const netdev_ops_t s_sta_ops =
{
    sta_op_init,
    sta_op_open,
    sta_op_close,
    sta_op_status,
    sta_op_reconnect,
};

const dev_handle_t dev_sta = { "sta", &s_sta_ops, RT_NULL };
