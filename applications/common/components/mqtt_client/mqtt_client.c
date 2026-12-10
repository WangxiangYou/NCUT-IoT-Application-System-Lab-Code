/*****************************************************************************
 *  mqtt_client —— 帧级 MQTT 客户端（无 lwIP、无 socket）
 *
 *  一、这段代码的来历（动它之前必读）
 *  DHCP/ARP/TCP/MQTT 全部手写，是这个 BSP 没有 lwIP 的必然结果
 *  （kb/facts/capabilities.md：四组 WiFi 宏被刻意禁用）。
 *  其中有多处是**只有现场才能发现的修复**，注释里都标了原因。
 *  重构时这些语义必须原样保留，任何一条丢了都表现为"连不上"或"偶发断线"，
 *  而编译 0 error 完全看不出来。
 *
 *  二、与旧 mqtt_main.c 的关系
 *  协议部分（帧构造、状态机、重传）逐行搬来，只改三处：
 *    1. 发送从 esp_wifi_internal_tx 改为 net_port_tx（不再认识 esp_wifi）；
 *    2. 本机 IP / 网关 MAC 从 net_port_get_l3() 取（不再自己维护 DHCP 结果）；
 *    3. 收帧从"独占 sta_netif_rx"改为"向 net_port 注册 TCP 消费者"。
 *  业务（传感器采集、上报周期、msh 命令下发）留在 app，不再进本组件。
 *
 *  三、为什么本地端口每次重连都 +0x100
 *  服务器侧旧连接的 4 元组（src ip:port, dst ip:port）会残留一段时间。
 *  复用同一端口重连时，broker 可能把新连接的包按旧连接处理，
 *  表现为"TCP 连上了但 CONNACK 永远不来"——这正是诊断里 rx_mismatch 的来源。
 *****************************************************************************/
#include <rtthread.h>
#include <string.h>

#include "svc_mqtt.h"
#include "net_port.h"
#include "run_log.h"
#include "run_time.h"

/* ---------------- 协议常量 ---------------- */
#define MQTT_PROTO_NAME     "MQTT"
#define MQTT_PROTO_LEVEL    4u          /* 3.1.1 */
#define TCP_FLAG_FIN        0x01u
#define TCP_FLAG_SYN        0x02u
#define TCP_FLAG_PSH        0x08u
#define TCP_FLAG_ACK        0x10u

#define MQTT_SYN_WAIT_MS    8000
#define MQTT_CONNACK_WAIT_MS 5000
#define MQTT_PUB_ACK_WAIT_MS 3000
#define MQTT_PUB_RETRY       5

/* 连续建连失败达到该次数时提示 broker IP 可能已变 */
#define MQTT_IP_STALE_AFTER  3

typedef enum
{
    MQTT_DOWN = 0,
    MQTT_UP,
} mqtt_link_t;

static mqtt_cfg_t   s_cfg;
static mqtt_link_t  s_link = MQTT_DOWN;
static mqtt_down_fn s_down_cb = RT_NULL;

/* TCP 会话状态 */
static rt_uint32_t s_my_seq;
static rt_uint32_t s_srv_seq;
static rt_uint32_t s_srv_ack;
static rt_uint16_t s_local_port = 0x9C40u;   /* 40000 起，每次重连 +0x100 */

/* 收帧事件标志（由 tcp_rx 在收帧上下文置位，主流程轮询） */
static volatile rt_uint8_t s_f_synack;
static volatile rt_uint8_t s_f_connack;
static volatile rt_uint8_t s_f_ack;
static volatile rt_uint8_t s_f_pingresp;
static volatile rt_uint8_t s_f_suback;
static volatile rt_uint8_t s_suback_rc;   /* 最近一次 SUBACK 的 return code（0x00/0x01/0x02 成功，0x80 失败） */

static rt_uint32_t s_ack_pending;       /* 待回累积 ACK 的确认号 */
static rt_uint32_t s_last_activity_ms;
static rt_uint32_t s_last_ping_ms;      /* PINGREQ 上次发出时刻（心跳用） */
static rt_uint32_t s_next_connect_ms;
static rt_uint16_t s_backoff_ms;
static rt_uint8_t  s_connect_fails;
static rt_uint8_t  s_pub_fails;

/* 诊断 */
static volatile rt_uint32_t s_rx_tcp_cnt;
static volatile rt_uint32_t s_rx_mismatch_cnt;

/* 下行 */
static char s_down_topic[96];   /* ThingsPanel 订阅主题最长 66 B（含 device_number UUID） */
static char s_down_buf[128];

/* 下行订阅主题。默认 ThingsCloud；应用可在 mqtt_init 后覆盖为其它平台
 * （ThingsPanel 用 devices/command/<uuid>/+ 与 devices/attributes/set/<uuid>/+）。 */
static char s_cmd_sub_topic[88] = "command/send/+";
static char s_att_sub_topic[88] = "attributes/push";
static volatile rt_uint8_t s_down_flag;

/* ======================== 报文构造 ======================== */
static rt_size_t build_tcp_frame(rt_uint8_t *f, rt_uint8_t flags,
                                 rt_uint32_t seq, rt_uint32_t ack,
                                 const void *payload, rt_size_t plen)
{
    net_l3_t   l3;
    rt_size_t  tcp_len = 20u + plen;
    rt_size_t  total   = 14u + 20u + tcp_len;
    rt_uint8_t *ip;
    rt_uint8_t *tcp;
    rt_uint8_t dst_mac[6];
    rt_uint32_t mask;

    if (net_port_get_l3(&l3) != RT_EOK)
    {
        return 0u;
    }

    /* 同网段直连用远端 MAC，跨网段走网关。
     * 判断依据：本机 IP 与 broker IP 在同一 /24 子网（本工程所有网络都是 /24）。
     * 这样公网 broker 仍走网关，PC 上的本地平台能直连。 */
    mask = 0xFFFFFF00u;
    if (((l3.ip & mask) == (s_cfg.server_ip & mask)) &&
        (net_port_get_peer_mac(s_cfg.server_ip, dst_mac) == RT_TRUE))
    {
        rt_memcpy(f, dst_mac, 6);
    }
    else
    {
        rt_memcpy(f, l3.gw_mac, 6);      /* 跨网段：DA = 网关，由它转发 */
    }
    rt_memcpy(f + 6, l3.gw_mac, 6);     /* 先占位，下面用本机 MAC 覆盖 */
    (void)net_port_get_mac(f + 6);
    net_port_wr16(f + 12, 0x0800u);

    ip = f + 14;
    ip[0] = 0x45;
    ip[1] = 0;
    net_port_wr16(ip + 2, (rt_uint16_t)(20u + tcp_len));
    net_port_wr16(ip + 4, 0);
    net_port_wr16(ip + 6, 0x4000u);
    ip[8] = 64;
    ip[9] = NET_PORT_PROTO_TCP;
    net_port_wr16(ip + 10, 0);
    net_port_wr32(ip + 12, l3.ip);
    net_port_wr32(ip + 16, s_cfg.server_ip);
    net_port_wr16(ip + 10, net_port_csum(ip, 20));

    tcp = ip + 20;
    net_port_wr16(tcp + 0, s_local_port);
    net_port_wr16(tcp + 2, s_cfg.server_port);
    net_port_wr32(tcp + 4, seq);
    net_port_wr32(tcp + 8, ack);
    tcp[12] = 0x50;                     /* data offset = 5，无选项 */
    tcp[13] = flags;
    net_port_wr16(tcp + 14, 0x2000u);   /* 窗口 8192 */
    net_port_wr16(tcp + 16, 0);
    net_port_wr16(tcp + 18, 0);
    if ((payload != RT_NULL) && (plen > 0u))
    {
        rt_memcpy(tcp + 20, payload, plen);
    }
    net_port_wr16(tcp + 16, net_port_csum_l4(ip, tcp, tcp_len, NET_PORT_PROTO_TCP));

    return total;
}

static rt_size_t build_mqtt_connect(rt_uint8_t *buf)
{
    rt_uint8_t  var[128];
    rt_size_t   vlen = 0u;
    rt_size_t   n;
    rt_uint8_t  flags = 0x02u;          /* bit1 = clean session */

    var[vlen++] = 0u;
    var[vlen++] = 4u;
    rt_memcpy(var + vlen, MQTT_PROTO_NAME, 4u);
    vlen += 4u;
    var[vlen++] = MQTT_PROTO_LEVEL;

    if (s_cfg.username != RT_NULL)
    {
        flags |= 0x80u;
    }
    if (s_cfg.password != RT_NULL)
    {
        flags |= 0x40u;
    }
    var[vlen++] = flags;
    net_port_wr16(var + vlen, s_cfg.keepalive_s);
    vlen += 2u;

    /* clientId 附加本地端口后缀（s_local_port 每次重连 +0x100），仅用于让每次
     * 会话在 broker 侧可区分，便于日志排查。
     *
     * 注意：**它不解决 CONNACK rc=5**。ThingsCloud 官方文档明确：平台按
     * username(AccessToken) + password(ProjectKey) 识别设备，"即便 clientId
     * 使用不同的字符串，平台仍将这些连接视为同一个设备"。rc=5 的真正原因是
     * AccessToken 失效（见 EXPERIMENT_NOTES 坑 60），不是会话冲突。
     * 保留后缀无害（平台允许任意 clientId），但不要指望它修复鉴权问题。 */
    {
        static const char hex_digits[] = "0123456789abcdef";
        const char *base = (s_cfg.client_id != RT_NULL) ? s_cfg.client_id : "c6";
        char cid[40];
        rt_size_t base_len = rt_strlen(base);
        rt_uint16_t p = s_local_port;

        if (base_len > (sizeof(cid) - 6u))
        {
            base_len = sizeof(cid) - 6u;
        }
        rt_memcpy(cid, base, base_len);
        cid[base_len]      = '_';
        cid[base_len + 1u] = hex_digits[(p >> 12) & 0xFu];
        cid[base_len + 2u] = hex_digits[(p >> 8) & 0xFu];
        cid[base_len + 3u] = hex_digits[(p >> 4) & 0xFu];
        cid[base_len + 4u] = hex_digits[p & 0xFu];
        n = base_len + 5u;

        var[vlen++] = (rt_uint8_t)(n >> 8);
        var[vlen++] = (rt_uint8_t)n;
        rt_memcpy(var + vlen, cid, n);
        vlen += n;
    }

    if (s_cfg.username != RT_NULL)
    {
        n = rt_strlen(s_cfg.username);
        var[vlen++] = (rt_uint8_t)(n >> 8);
        var[vlen++] = (rt_uint8_t)n;
        rt_memcpy(var + vlen, s_cfg.username, n);
        vlen += n;
    }
    if (s_cfg.password != RT_NULL)
    {
        n = rt_strlen(s_cfg.password);
        var[vlen++] = (rt_uint8_t)(n >> 8);
        var[vlen++] = (rt_uint8_t)n;
        rt_memcpy(var + vlen, s_cfg.password, n);
        vlen += n;
    }

    buf[0] = 0x10;                      /* CONNECT */
    /* 剩余长度按 MQTT 变长编码；本工程的 clientid+认证总是 < 128，
     * 超大时这里会截断——但那样报文本来就超过单帧能力，属于配置错误。 */
    buf[1] = (rt_uint8_t)(vlen & 0x7Fu);
    rt_memcpy(buf + 2, var, vlen);
    return 2u + vlen;
}

static rt_size_t build_mqtt_publish(rt_uint8_t *buf, const char *topic,
                                    const char *payload)
{
    rt_uint8_t var[160];
    rt_size_t  vlen = 0u;
    rt_size_t  tlen = rt_strlen(topic);
    rt_size_t  plen = rt_strlen(payload);

    var[vlen++] = (rt_uint8_t)(tlen >> 8);
    var[vlen++] = (rt_uint8_t)tlen;
    rt_memcpy(var + vlen, topic, tlen);
    vlen += tlen;
    rt_memcpy(var + vlen, payload, plen);
    vlen += plen;

    /* QoS0：ThingsCloud 接入层对 QoS1 上报不回 PUBACK，实测最终断连。 */
    buf[0] = 0x30;
    buf[1] = (rt_uint8_t)(vlen & 0x7Fu);
    rt_memcpy(buf + 2, var, vlen);
    return 2u + vlen;
}

/* ======================== 发送与等待 ======================== */
static rt_bool_t wait_flag(volatile rt_uint8_t *flag, rt_uint32_t timeout_ms)
{
    rt_uint32_t t0 = run_ms();

    while (*flag == 0u)
    {
        if (run_elapsed(t0, timeout_ms) == RT_TRUE)
        {
            return RT_FALSE;
        }
        run_delay_ms(20u);
    }
    return RT_TRUE;
}

/* 发一帧并等确认。重传必须用相同序号——每次循环都递增会让服务器视为乱序丢弃，
 * 这是旧实现踩过的坑（注释保留在原处）。 */
static rt_err_t tcp_send_wait(rt_uint8_t flags, const void *payload, rt_size_t plen,
                             volatile rt_uint8_t *ack_flag, rt_uint32_t timeout_ms,
                             rt_uint32_t attempts)
{
    rt_uint8_t f[192];
    rt_uint32_t seq = s_my_seq;
    rt_uint32_t i;

    for (i = 0u; i < attempts; i++)
    {
        rt_size_t total;

        s_my_seq = seq;
        total = build_tcp_frame(f, flags, s_my_seq, s_srv_seq, payload, plen);
        if (total == 0u)
        {
            return -RT_EIO;
        }
        (void)net_port_tx(f, total);

        if (wait_flag(ack_flag, timeout_ms) == RT_TRUE)
        {
            if ((payload != RT_NULL) && (plen > 0u))
            {
                s_my_seq += (rt_uint32_t)plen;
            }
            return RT_EOK;
        }
    }
    return -RT_ETIMEOUT;
}

/* 上行 ARP 广播刷新热点缓存：热点省电会扣住【长连接期间】的下行单播确认
 * （TCP ACK），上行广播能促使它立刻投递积压帧（228.17 现场定案）。
 * 组件化迁移时此调用曾丢失，表现为"前几条 publish 成功，之后全部 ACK 超时"。
 * 帧用 net_port 的数据面工具自行构造，不依赖 net_sta 的私有 ARP 函数。 */
static void arp_broadcast_refresh(void)
{
    net_l3_t   l3;
    rt_uint8_t f[42];
    rt_uint8_t mac[6];
    rt_uint8_t *arp;

    if ((net_port_get_l3(&l3) != RT_EOK) || (net_port_get_mac(mac) != RT_EOK))
    {
        return;
    }

    rt_memset(f, 0xFF, 6u);             /* DA = 广播 */
    rt_memcpy(f + 6, mac, 6);           /* SA = 本机 MAC */
    net_port_wr16(f + 12, 0x0806u);     /* EtherType = ARP */

    arp = f + 14;
    net_port_wr16(arp + 0, 1u);         /* htype = Ethernet */
    net_port_wr16(arp + 2, 0x0800u);    /* ptype = IPv4 */
    arp[4] = 6u;                        /* hlen */
    arp[5] = 4u;                        /* plen */
    net_port_wr16(arp + 6, 1u);         /* op = REQUEST */
    rt_memcpy(arp + 8, mac, 6);         /* SHA */
    net_port_wr32(arp + 14, l3.ip);     /* SPA = 本机 IP（网络序） */
    rt_memset(arp + 18, 0, 6u);         /* THA */
    net_port_wr32(arp + 24, l3.gw);     /* TPA = 网关 IP */

    (void)net_port_tx(f, sizeof(f));
}

/* ======================== 收帧（net_port 分发） ======================== */
static void handle_downlink(const rt_uint8_t *data, rt_size_t dlen)
{
    rt_size_t hdr = 1u;
    rt_size_t rl = 0u;
    rt_size_t mul = 1u;
    rt_size_t i;

    /* PUBLISH 固定头 0x3x，剩下是变长剩余长度 */
    if ((data[0] & 0xF0u) != 0x30u)
    {
        log_printf("[DIAG] non-publish pkt type=0x%02X dlen=%u\r\n",
                   (unsigned)data[0], (unsigned)dlen);
        return;
    }
    log_printf("[DIAG] PUBLISH dlen=%u first=0x%02X\r\n",
               (unsigned)dlen, (unsigned)data[0]);

    for (i = 1u; (i < 5u) && (i < dlen); i++)
    {
        rl += (rt_size_t)(data[i] & 0x7Fu) * mul;
        mul *= 128u;
        if ((data[i] & 0x80u) == 0u)
        {
            hdr = i + 1u;
            break;
        }
    }

    if ((hdr + 2u) > dlen)
    {
        return;
    }

    {
        rt_size_t tl = ((rt_size_t)data[hdr] << 8) | data[hdr + 1u];
        rt_size_t plen;

        log_printf("[DIAG] PUBLISH hdr=%u tl=%u dlen=%u\r\n",
                   (unsigned)hdr, (unsigned)tl, (unsigned)dlen);
        if ((tl == 0u) || (tl >= sizeof(s_down_topic)))
        {
            log_printf("[DIAG] drop: bad tl\r\n");
            return;
        }
        if ((hdr + 2u + tl) > dlen)
        {
            log_printf("[DIAG] drop: tl exceeds dlen\r\n");
            return;
        }
        plen = dlen - (hdr + 2u + tl);
        if (plen >= sizeof(s_down_buf))
        {
            plen = sizeof(s_down_buf) - 1u;
        }

        rt_memcpy(s_down_topic, data + hdr + 2u, tl);
        s_down_topic[tl] = '\0';
        rt_memcpy(s_down_buf, data + hdr + 2u + tl, plen);
        s_down_buf[plen] = '\0';
        s_down_flag = 1u;
        /* 坑 73：整行 (28 + topic 89 + payload 50) 超过 LOG_LINE_MAX(128)，
         * 会被截断且丢掉 \r\n，下一行输出接在同一行上，串口看起来像乱码。
         * 这里只打 msgid 尾段，行长稳定在 100 字符以内。 */
        {
            const char *mid = s_down_topic;
            const char *q   = s_down_topic;

            while (*q != '\0')
            {
                if (*q == '/')
                {
                    mid = q + 1;
                }
                q++;
            }
            log_printf("[DIAG] down mid=%.8s len=%u payload=%s\r\n",
                       mid, (unsigned)plen, s_down_buf);
        }
    }
}

static rt_bool_t tcp_rx(const rt_uint8_t *ip, rt_size_t ip_len)
{
    const rt_uint8_t *tcp;
    rt_uint16_t hl;
    rt_uint16_t sport;
    rt_uint16_t dport;
    rt_uint8_t  fl;
    rt_uint32_t seq;
    rt_uint32_t ack;
    rt_uint32_t src;
    rt_size_t   thl;
    rt_size_t   dlen;
    rt_size_t   off;

    hl = (rt_uint16_t)((ip[0] & 0x0Fu) * 4u);
    if ((hl < 20u) || ((rt_size_t)(hl + 20u) > ip_len))
    {
        return RT_FALSE;
    }

    tcp   = ip + hl;
    sport = net_port_rd16(tcp + 0);
    dport = net_port_rd16(tcp + 2);
    src   = net_port_rd32(ip + 12);

    /* [DIAG] 一次性下行诊断：打印每个进入 tcp_rx 的 TCP 帧的四元组与标志。
     * 用于定位"SUBACK 能收、PUBLISH 收不到"——若帧在这里就没进来或被丢，
     * 一眼可辨。定位完成后删除这几行。 */
    log_printf("[DIAG] tcp sport=%u dport=%u local=%u fl=0x%02X len=%u\r\n",
               (unsigned)sport, (unsigned)dport, (unsigned)s_local_port,
               (unsigned)tcp[13], (unsigned)ip_len);

    if (sport != s_cfg.server_port)
    {
        return RT_FALSE;
    }
    if (dport != s_local_port)
    {
        /* IP 对、端口对不上：典型的"重连换端口后 broker 仍按旧四元组回包"。
         * 计数而不是静默丢弃，否则排查时看不到任何线索。 */
        s_rx_mismatch_cnt++;
        return RT_FALSE;
    }

    s_rx_tcp_cnt++;

    fl  = tcp[13];
    seq = net_port_rd32(tcp + 4);
    ack = net_port_rd32(tcp + 8);

    thl = (rt_size_t)((tcp[12] >> 4) * 4u);
    off = (rt_size_t)(tcp + thl - ip);
    dlen = (off <= ip_len) ? (ip_len - off) : 0u;

    s_last_activity_ms = run_ms();

    if (((fl & (TCP_FLAG_SYN | TCP_FLAG_ACK)) == (TCP_FLAG_SYN | TCP_FLAG_ACK)))
    {
        s_srv_seq = seq + 1u;
        s_srv_ack = ack;
        s_f_synack = 1u;
        (void)src;
        return RT_TRUE;
    }

    if ((fl & TCP_FLAG_ACK) == 0u)
    {
        return RT_FALSE;
    }

    s_srv_ack = ack;

    if ((fl & TCP_FLAG_PSH) != 0u)
    {
        const rt_uint8_t *data = tcp + thl;

        /* CONNACK：0x20, len=2, ack_flags, return_code。
         * 判断成功必须看 return_code（data[3]），看 ack_flags 会把失败当成功。 */
        if ((dlen >= 4u) && (data[0] == 0x20u) && (data[1] == 2u))
        {
            if (data[3] == 0u)
            {
                s_f_connack = 1u;
            }
            else
            {
                log_printf("[MQTT] CONNACK refused rc=%u\r\n", (unsigned)data[3]);
            }
        }
        else if ((dlen >= 2u) && (data[0] == 0xD0u))
        {
            s_f_pingresp = 1u;
        }
        else if ((dlen >= 2u) && (data[0] == 0x90u))
        {
            /* SUBACK = 0x90 | rem | pid_hi | pid_lo | rc，最短 5 字节。
             * rc 必须记下来：0x80 表示 broker 拒绝该订阅，届时下行永远收不到，
             * 只置标志会让"平台发了但设备没反应"无从判断。 */
            s_suback_rc = (dlen >= 5u) ? data[dlen - 1u] : 0xFFu;
            s_f_suback  = 1u;
        }
        else if ((dlen >= 1u) && ((data[0] & 0xF0u) == 0x30u))
        {
            handle_downlink(data, dlen);
        }

        s_f_ack = 1u;
    }
    else
    {
        s_f_ack = 1u;
    }

    /* 推进服务器序号并登记待回 ACK。FIN 也消耗一个序号，
     * 漏了 +1 会导致服务器持续重传 FIN。 */
    {
        rt_uint32_t end = seq + (rt_uint32_t)dlen;
        if ((fl & TCP_FLAG_FIN) != 0u)
        {
            end += 1u;
        }
        if (end > s_srv_seq)
        {
            s_srv_seq = end;
        }
    }
    s_ack_pending = s_srv_seq;

    return RT_TRUE;
}

/* ======================== 会话建立 ======================== */
static rt_err_t tcp_connect(void)
{
    rt_uint8_t f[64];
    rt_size_t  total;
    rt_uint32_t t0;
    rt_uint8_t  arp_stage;
    /* 等 SYN-ACK 时刷热点缓存的三个时间点（旧 mqtt_main.c 228.17 定案） */
    static const rt_uint32_t arp_after[] = { 1500u, 3500u, 6000u };

    s_f_synack = 0u;
    total = build_tcp_frame(f, TCP_FLAG_SYN, s_my_seq, 0u, RT_NULL, 0u);
    if (total == 0u)
    {
        return -RT_EIO;
    }
    (void)net_port_tx(f, total);

    /* 等 SYN-ACK 期间刷热点缓存：下行 SYN-ACK 会被热点省电扣住，
     * 上行广播（ARP）促使它投递积压帧。旧 mqtt_main.c 在 1.5/3.5/6 s
     * 各发一次（228.17 现场定案），组件化时丢失，导致建连阶段 SYN-ACK
     * 等不到、MQTT 反复 connect fail。服务器 SYN-ACK 有 1/3/6 s 重传，
     * 配合这三个刷新点在 8 s 窗口内必收到。 */
    t0 = run_ms();
    arp_stage = 0u;
    while ((s_f_synack == 0u) && (run_elapsed(t0, MQTT_SYN_WAIT_MS) != RT_TRUE))
    {
        if ((arp_stage < 3u) && (run_elapsed(t0, arp_after[arp_stage]) == RT_TRUE))
        {
            arp_broadcast_refresh();
            arp_stage++;
        }
        run_delay_ms(20u);
    }
    if (s_f_synack == 0u)
    {
        return -RT_ETIMEOUT;
    }

    s_my_seq = s_srv_ack;
    total = build_tcp_frame(f, TCP_FLAG_ACK, s_my_seq, s_srv_seq, RT_NULL, 0u);
    if (total == 0u)
    {
        return -RT_EIO;
    }
    (void)net_port_tx(f, total);

    return RT_EOK;
}

static rt_err_t mqtt_subscribe_internal(const char *topic, rt_uint16_t pid)
{
    rt_uint8_t sp[96];
    rt_size_t  slen = 0u;
    rt_size_t  tl = rt_strlen(topic);
    rt_size_t  rem;
    rt_err_t   ret;

    if ((tl == 0u) || (tl > 88u))   /* 88 足够容纳 ThingsPanel 含 UUID 的订阅主题（实测最长 66） */
    {
        return -RT_EINVAL;
    }

    rem = 2u + (2u + tl + 1u);
    sp[slen++] = 0x82u;                     /* SUBSCRIBE（QoS0 上报场景，固定头） */
    sp[slen++] = (rt_uint8_t)rem;
    sp[slen++] = (rt_uint8_t)(pid >> 8);    /* packet id：多主题订阅必须互不相同 */
    sp[slen++] = (rt_uint8_t)pid;
    sp[slen++] = (rt_uint8_t)(tl >> 8);
    sp[slen++] = (rt_uint8_t)tl;
    rt_memcpy(sp + slen, topic, tl);
    slen += tl;
    sp[slen++] = 0x00u;                     /* 请求 QoS0 */

    s_f_suback  = 0u;
    s_suback_rc = 0xFFu;
    ret = tcp_send_wait(TCP_FLAG_PSH | TCP_FLAG_ACK, sp, slen,
                        &s_f_suback, MQTT_CONNACK_WAIT_MS, 2u);
    if (ret != RT_EOK)
    {
        log_printf("[MQTT] SUBACK timeout topic=\"%s\" - downlink dead\r\n", topic);
        return ret;
    }
    if (s_suback_rc == 0xFFu)
    {
        log_printf("[MQTT] SUBACK malformed topic=\"%s\"\r\n", topic);
        return -RT_EIO;
    }
    if (s_suback_rc == 0x80u)
    {
        log_printf("[MQTT] SUBACK rc=0x80 topic=\"%s\" REJECTED by broker\r\n", topic);
        return -RT_ERROR;
    }
    log_printf("[MQTT] SUBACK rc=0x%02X topic=\"%s\"\r\n",
               (unsigned)s_suback_rc, topic);
    return RT_EOK;
}

rt_err_t mqtt_connect(void)
{
    rt_uint8_t mq[100];
    rt_size_t  mlen;

    s_local_port = (rt_uint16_t)(s_local_port + 0x100u);
    s_my_seq += 0x10000u;

    /* 同网段直连（本地 ThingsPanel）需要远端 MAC，先发起 ARP 解析并等待。
     * 跨网段不影响：net_sta 只在同网段时才会用到 peer 结果，网关 MAC 始终可用。 */
    {
        net_l3_t l3;

        if ((net_port_get_l3(&l3) == RT_EOK) &&
            ((l3.ip & 0xFFFFFF00u) == (s_cfg.server_ip & 0xFFFFFF00u)))
        {
            rt_uint32_t t0 = run_ms();
            rt_uint8_t  dummy[6];

            net_port_request_peer(s_cfg.server_ip);
            while ((run_elapsed(t0, 2000u) != RT_TRUE) &&
                   (net_port_get_peer_mac(s_cfg.server_ip, dummy) != RT_TRUE))
            {
                run_delay_ms(20u);
            }
            if (net_port_get_peer_mac(s_cfg.server_ip, dummy) != RT_TRUE)
            {
                log_printf("[MQTT] WARN: peer ARP timeout for local broker\r\n");
            }
        }
    }

    if (tcp_connect() != RT_EOK)
    {
        return -RT_ETIMEOUT;
    }

    mlen = build_mqtt_connect(mq);
    s_f_connack = 0u;
    if (tcp_send_wait(TCP_FLAG_PSH | TCP_FLAG_ACK, mq, mlen,
                      &s_f_connack, MQTT_CONNACK_WAIT_MS, 1u) != RT_EOK)
    {
        return -RT_ETIMEOUT;
    }

    s_link             = MQTT_UP;
    s_last_activity_ms = run_ms();
    s_last_ping_ms     = s_last_activity_ms;
    s_backoff_ms       = 0u;
    s_connect_fails    = 0u;
    s_pub_fails        = 0u;

    if (s_down_cb != RT_NULL)
    {
        /* 两条下行通道必须分别订阅：命令与属性下发在平台上是不同主题，
         * 少订一条就表现为"平台发了但设备毫无反应"（不是解析失败）。 */
        rt_err_t e_cmd = mqtt_subscribe_internal(s_cmd_sub_topic, 0x0001u);
        rt_err_t e_att = mqtt_subscribe_internal(s_att_sub_topic, 0x0002u);

        if ((e_cmd == RT_EOK) && (e_att == RT_EOK))
        {
            log_printf("[MQTT] subscribed: \"%s\" + \"%s\"\r\n",
                       s_cmd_sub_topic, s_att_sub_topic);
        }
        else
        {
            /* 订阅失败不中断连接（上行仍可用），但必须显式告警：
             * 此时平台下行一定收不到，别再去平台侧猜。 */
            log_printf("[MQTT] WARN subscribe failed (cmd=%d attrs=%d) - downlink will NOT work\r\n",
                       (int)e_cmd, (int)e_att);
        }
    }

    log_printf("[MQTT] up (port %u, keepalive %u s)\r\n",
               (unsigned)s_local_port, (unsigned)s_cfg.keepalive_s);
    return RT_EOK;
}

rt_err_t mqtt_publish_ex(const char *topic, const char *payload,
                         rt_uint32_t retry, rt_uint32_t ack_wait_ms)
{
    rt_uint8_t mq[176];
    rt_size_t  mlen;
    rt_uint32_t i;

    if ((topic == RT_NULL) || (payload == RT_NULL))
    {
        return -RT_EINVAL;
    }
    if (s_link != MQTT_UP)
    {
        return -RT_ERROR;
    }

    if (retry == 0u)
    {
        retry = 1u;
    }
    if (ack_wait_ms == 0u)
    {
        ack_wait_ms = 1u;
    }

    mlen = build_mqtt_publish(mq, topic, payload);

    /* 每次重试前先发一次 ARP 广播：AP 省电会扣住长连接期间的下行确认，
     * 上行广播能促使 AP 立刻投递积压帧。这是 228.17 现场定位的修复。 */
    for (i = 0u; i < retry; i++)
    {
        s_f_ack = 0u;
        arp_broadcast_refresh();        /* 上行广播 → 热点投递积压的下行 ACK */
        if (tcp_send_wait(TCP_FLAG_PSH | TCP_FLAG_ACK, mq, mlen,
                          &s_f_ack, ack_wait_ms, 1u) == RT_EOK)
        {
            s_pub_fails = 0u;
            return RT_EOK;
        }
        s_pub_fails++;
    }

    return -RT_ETIMEOUT;
}

rt_err_t mqtt_publish(const char *topic, const char *payload)
{
    return mqtt_publish_ex(topic, payload, MQTT_PUB_RETRY, MQTT_PUB_ACK_WAIT_MS);
}

rt_err_t mqtt_publish_nb(const char *topic, const char *payload)
{
    rt_uint8_t mq[176];
    rt_uint8_t f[256];
    rt_size_t  mlen;
    rt_size_t  total;

    if ((topic == RT_NULL) || (payload == RT_NULL))
    {
        return -RT_EINVAL;
    }
    if (s_link != MQTT_UP)
    {
        return -RT_ERROR;
    }

    mlen = build_mqtt_publish(mq, topic, payload);
    if (mlen == 0u)
    {
        return -RT_EINVAL;
    }

    /* 与阻塞版一致：发一帧 ARP 广播促使热点投递积压的下行 ACK，
     * 但本函数不等待它，广播帧本身不阻塞。 */
    arp_broadcast_refresh();

    total = build_tcp_frame(f, TCP_FLAG_PSH | TCP_FLAG_ACK, s_my_seq,
                            s_srv_seq, mq, mlen);
    if (total == 0u)
    {
        return -RT_EINVAL;
    }
    if (net_port_tx(f, total) != RT_EOK)
    {
        return -RT_ERROR;
    }

    s_my_seq += mlen;   /* 发出即推进：不等 ACK，丢包由应用层补传兜底 */
    return RT_EOK;
}

void mqtt_mark_down(void)
{
    if (s_link == MQTT_UP)
    {
        s_link = MQTT_DOWN;
        log_printf("[MQTT] down: link lost, session invalidated\r\n");
    }
}

rt_err_t mqtt_poll(void)
{
    /* 回累积 ACK：收到服务器数据必须在主循环里回确认，
     * 不能在收帧上下文发送（那里不能进固件 TX 链）。 */
    if (s_ack_pending != 0u)
    {
        rt_uint8_t af[54];
        rt_size_t  total = build_tcp_frame(af, TCP_FLAG_ACK, s_my_seq,
                                           s_ack_pending, RT_NULL, 0u);
        if (total > 0u)
        {
            (void)net_port_tx(af, total);
        }
        s_ack_pending = 0u;
    }

    /* 下行回调 */
    if (s_down_flag != 0u)
    {
        s_down_flag = 0u;
        if (s_down_cb != RT_NULL)
        {
            s_down_cb(s_down_topic, s_down_buf);
        }
    }

    if (s_link != MQTT_UP)
    {
        return -RT_ERROR;
    }

    /* 保活：按 ThingsPanel 规范实现标准 MQTT 心跳。
     * 每 keepalive 周期发一个 PINGREQ（0xC0 0x00），broker 回 PINGRESP；
     * 收到任何服务器数据（含 PINGRESP）都会刷新 s_last_activity_ms。
     * 连续 2 个周期无任何响应才判定断开——比"发完立刻等 PINGRESP"宽容，
     * 避免下行 ACK 偶发丢失时误杀连接（10:53 下行黑洞的教训）。 */
    if (s_cfg.keepalive_s != 0u)
    {
        rt_uint32_t period = (rt_uint32_t)s_cfg.keepalive_s * 1000u;

        /* 到点发 PINGREQ：距上次心跳 >= keepalive 且期间无服务器数据。
         * 有数据时 s_last_activity 会被刷新，等效于重新计时，省掉无谓 PING。 */
        if ((run_elapsed(s_last_ping_ms, period) == RT_TRUE) &&
            (run_elapsed(s_last_activity_ms, period) == RT_TRUE))
        {
            rt_uint8_t ping[2];
            ping[0] = 0xC0u;             /* PINGREQ */
            ping[1] = 0x00u;             /* remaining length = 0 */
            s_f_pingresp = 0u;
            if (tcp_send_wait(TCP_FLAG_PSH | TCP_FLAG_ACK, ping, 2u,
                              &s_f_pingresp, 2000u, 1u) == RT_EOK)
            {
                s_last_ping_ms = run_ms();
            }
            else
            {
                /* PING 的 TCP ACK 没等到，但 PINGRESP 可能稍后才到；
                 * 不立即判死，交给下面的 2 周期超时统一处理。 */
                s_last_ping_ms = run_ms();
                log_printf("[MQTT] PINGREQ no ack, will recheck\r\n");
            }
        }

        if (run_elapsed(s_last_activity_ms, period * 2u) == RT_TRUE)
        {
            s_link = MQTT_DOWN;
            log_printf("[MQTT] idle %u ms, link lost\r\n",
                       (unsigned)(run_ms() - s_last_activity_ms));
            return -RT_ERROR;
        }
    }

    return RT_EOK;
}

rt_bool_t mqtt_is_up(void)
{
    return (s_link == MQTT_UP) ? RT_TRUE : RT_FALSE;
}

rt_err_t mqtt_set_downlink_cb(mqtt_down_fn cb)
{
    s_down_cb = cb;
    return RT_EOK;
}

rt_err_t mqtt_set_subscribe_topics(const char *cmd_topic, const char *att_topic)
{
    if ((cmd_topic == RT_NULL) || (att_topic == RT_NULL))
    {
        return -RT_EINVAL;
    }
    if ((rt_strlen(cmd_topic) >= sizeof(s_cmd_sub_topic)) ||
        (rt_strlen(att_topic) >= sizeof(s_att_sub_topic)))
    {
        return -RT_EINVAL;                  /* 主题过长，拒绝截断 */
    }
    rt_strncpy(s_cmd_sub_topic, cmd_topic, sizeof(s_cmd_sub_topic) - 1u);
    rt_strncpy(s_att_sub_topic, att_topic, sizeof(s_att_sub_topic) - 1u);
    s_cmd_sub_topic[sizeof(s_cmd_sub_topic) - 1u] = '\0';
    s_att_sub_topic[sizeof(s_att_sub_topic) - 1u] = '\0';
    return RT_EOK;
}

rt_err_t mqtt_init(const mqtt_cfg_t *cfg)
{
    if (cfg == RT_NULL)
    {
        return -RT_EINVAL;
    }

    rt_memcpy(&s_cfg, cfg, sizeof(s_cfg));

    /* 静态客户端的字符串是指针，调用方必须保证生命周期
     * （用字面量或静态数组，不要传栈上缓冲）。 */
    s_link             = MQTT_DOWN;
    s_my_seq           = 0x10000000u;
    s_srv_seq          = 0u;
    s_srv_ack          = 0u;
    s_ack_pending      = 0u;
    s_last_activity_ms = 0u;
    s_next_connect_ms  = 0u;
    s_backoff_ms       = 0u;
    s_connect_fails    = 0u;
    s_pub_fails        = 0u;
    s_down_flag        = 0u;

    if (net_port_rx_register(NET_PORT_PROTO_TCP, NET_PORT_ANY_PORT,
                             "mqtt", tcp_rx) != RT_EOK)
    {
        return -RT_EFULL;
    }

    return RT_EOK;
}

void mqtt_get_diag(mqtt_diag_t *out)
{
    if (out == RT_NULL)
    {
        return;
    }
    out->rx_tcp        = s_rx_tcp_cnt;
    out->rx_mismatch   = s_rx_mismatch_cnt;
    out->connect_fails = s_connect_fails;
}
