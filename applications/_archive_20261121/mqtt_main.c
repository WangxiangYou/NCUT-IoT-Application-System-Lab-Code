/*********************************
 * ESP32-C6 RT-Thread 帧级 MQTT 应用（实验五：ThingsCloud 上云）
 *
 * 2026-11-21 重构版（见 实验五对齐清单.md）：
 *   基于 common 框架，STA 连接走 wifi_if 接口；帧级协议栈
 *   （无 lwIP/socket，DHCP→ARP→TCP→MQTT）沿用已现场验证的实现。
 *
 * 上报内容（用户传感器，与手册不同）：
 *   1. 光敏 lux → 属性主题 "attributes"：{"visible_light":<lux>}，QoS0，5s 周期；
 *      LDR = GPIO5 / ADC1_CH5，走 common/driver/drv_ldr.c。
 *   2. PIR 边沿 → 事件主题 "event/report/1000"：
 *      {"method":"motionDetected","params":{"pir":1|0}}；
 *      PIR = GPIO21，走 common/driver/drv_hcsr501.c，有人/无人变化时各报一次。
 *
 * 连接参数来自用户 mqtt信息.txt：
 *   broker gz-5-mqtt.iot-api.com:1883，IP 0x6A3796ED（硬编码，见 Q4 风险），
 *   username=AccessToken，password=ProjectKey。
 *
 * 收包：实现全局弱符号 sta_netif_rx()，由 BSP drv_wifi.c 的 wifi_sta_receive
 *       自动分发（每接口只有一个 rxcb，切勿自行 esp_wifi_internal_reg_rxcb）。
 * 发包：esp_wifi_internal_tx(WIFI_IF_STA, ...)。
 *********************************/

#include <rtthread.h>
#include <rtdevice.h>
#include <string.h>
#include "esp_wifi.h"
#include "esp_private/wifi.h"   /* esp_wifi_internal_tx / esp_wifi_internal_reg_rxcb */
#include "wsn_drivers.h"        /* common 驱动总表: drv_ldr / drv_hcsr501 / wifi_if */
#include "wifi_if.h"            /* wifi_if_init / wifi_if_sta_connect / wifi_if_status */
#include "wifi_cfg.h"           /* WIFI_STA_SSID / WIFI_STA_PASSWORD（手机热点） */

/* ====== 配置（与 实验五对齐清单.md 一致） ====== */
/* WiFi：手机热点，复用工程已有凭证（勿在此重复定义） */
#define MQTT_SSID           WIFI_STA_SSID
#define MQTT_PASSWORD       WIFI_STA_PASSWORD
/* ThingsCloud MQTT broker：域名 gz-5-mqtt.iot-api.com 的 A 记录
   106.55.150.237 -> 0x6A3796ED（2026-11-21 nslookup 交叉验证） */
#define MQTT_SERVER_IP       0x6A3796EDu
#define MQTT_SERVER_PORT     1883
#define MQTT_CLIENT_ID       "esp32c6"
#define MQTT_BROKER_USERNAME "2yzom3eqc2f2k3an"   /* AccessToken */
#define MQTT_BROKER_PASSWORD "QU2sSlYLhC"         /* ProjectKey */

/* 上报主题与周期 */
#define MQTT_ATTR_TOPIC      "attributes"          /* 属性上报（visible_light） */
#define MQTT_EVT_TOPIC       "event/report/1000"   /* 事件上报（motionDetected） */
#define MQTT_CMD_TOPIC       "command/send/+"
#define MQTT_EVT_METHOD      "motionDetected"
#define PUBLISH_PERIOD_MS    5000
#define MQTT_KEEPALIVE_SEC   30
#define ACTIVITY_TIMEOUT_MS  ((MQTT_KEEPALIVE_SEC * 1000) + 10000)
#define MQTT_FALLBACK_GW_IP  0

/* SERVER_IP 过期提示：连续 N 次 MQTT 建连失败即怀疑 IP 变更 */
#define IP_STALE_WARN_AFTER  3

/* ====== 工具：大端读写 ====== */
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

/* ====== 网络状态（sta_netif_rx 回调写入） ====== */
static uint8_t  s_our_mac[6];
static uint32_t s_our_ip = 0;          /* DHCP 分配的本机 IP */
static uint32_t s_gw_ip = 0;           /* 网关 IP */
static uint8_t  s_gw_mac[6];           /* 网关 MAC（ARP 解析） */
static uint32_t s_server_ip = MQTT_SERVER_IP;
static uint16_t s_local_port = 0x9C40; /* 本地端口 40000 */

/* 接收事件标志（sta_netif_rx 置位，主流程轮询） */
static volatile uint8_t s_dhcp_offer = 0;   /* 收到 OFFER */
static volatile uint8_t s_dhcp_ack   = 0;   /* 收到 ACK */
static volatile uint8_t s_arp_reply  = 0;   /* 收到 ARP 应答 */
static volatile uint8_t s_tcp_synack = 0;   /* 收到 SYN-ACK */
static volatile uint8_t s_mqtt_connack = 0; /* 收到 CONNACK */
static volatile uint8_t s_tcp_ack    = 0;   /* 收到 TCP ACK（数据确认） */
static volatile uint8_t s_ping_resp  = 0;   /* 收到 PINGRESP */
static volatile uint8_t s_mqtt_suback = 0;  /* 收到 SUBACK（命令主题订阅确认） */
static volatile uint8_t s_cmd_flag = 0;     /* 收到下行命令待执行 */
static char s_cmd_buf[128];                 /* 下行命令内容 */
static char s_pub_topic[64];                /* 下行 PUBLISH 的主题 */
static volatile uint8_t s_puback = 0;       /* 收到 PUBACK（QoS1 上报确认） */
static uint16_t s_pkt_id = 1;               /* MQTT 报文 packet id */
static uint32_t s_offer_yiaddr = 0;
/* DHCP server identifier（option 54）——REQUEST
   必须原样回填 OFFER 的 server id（RFC 2131），不能拿网关 IP 代替 */
static uint32_t s_dhcp_server_ip = 0;
static uint32_t s_server_seq = 0;           /* 服务器 TCP seq */
static uint32_t s_server_ack = 0;           /* 服务器确认号 */

/* 连接状态机与保活状态 */
typedef enum {
    MQTT_STATE_DISCONNECTED = 0,    /* 未连接/待重连 */
    MQTT_STATE_CONNECTING,          /* TCP+CONNECT 进行中 */
    MQTT_STATE_CONNECTED,           /* 已连接（CONNACK OK） */
} mqtt_state_t;
static mqtt_state_t s_mqtt_state = MQTT_STATE_DISCONNECTED;
static uint32_t s_my_seq = 0x10000000u;     /* 本地 TCP 发送序号 */
static uint32_t s_last_activity_ms = 0;     /* 最近收到服务器数据时刻（rt_tick） */
static uint32_t s_last_pub_ms = 0;          /* 最近发布时刻 */
/* （短会话计数器已随长连接模式移除） */
static uint16_t s_connect_backoff_ms = 0;   /* 连接失败退避（1s→30s 封顶） */
static uint8_t  s_session_msgs = 0;         /* 当前会话已成功发送条数（>=2 主动重引导） */
static uint32_t s_next_connect_ms = 0;      /* 退避到期时刻（禁止提前建连） */
static uint8_t  s_pub_fails = 0;            /* 连续无确认发布计数（>=2=断连重引导） */
static volatile uint8_t s_need_bootstrap = 0;  /* 置位后从 DHCP 阶段重跑网络流程 */
static uint8_t s_bootstrap_fails = 0;          /* 重引导失败计数（>=3 则重连 WiFi） */
static uint32_t s_rx_ack_pending = 0;       /* 待发 TCP 累积 ACK（收到服务器数据后置位） */
static uint8_t s_connect_fail_cnt = 0;      /* 连续建连失败计数（>=IP_STALE_WARN_AFTER 提示 IP 过期） */

/* 固件库导出符号——g_hmac_cnt+44（[11]）=STA 接口
   output_do TX 计数（反汇编 4080593c——STA 路径 s2==0 时递增）；
   s_tx_cacheq[0/1]=固件 TX 缓存队列头尾（post_hmac_tx 入队处）——
   观测 DISCOVER 是否真正进入固件主链、是否被 pp 消费。 */
extern uint32_t g_hmac_cnt;
extern uint32_t s_tx_cacheq;

/* ====== 校验和 ====== */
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

static uint16_t tcp_checksum(const uint8_t *ip, const uint8_t *tcp, int tcp_len)
{
    uint32_t sum = 0;
    sum += rd16(ip + 12); sum += rd16(ip + 14);   /* src IP */
    sum += rd16(ip + 16); sum += rd16(ip + 18);   /* dst IP */
    sum += 6;                                      /* protocol TCP */
    sum += (uint32_t)tcp_len;
    for (int i = 0; i + 1 < tcp_len; i += 2)
    {
        sum += (uint16_t)((tcp[i] << 8) | tcp[i + 1]);
    }
    if (tcp_len & 1)
    {
        sum += (uint16_t)(tcp[tcp_len - 1] << 8);
    }
    while (sum >> 16)
    {
        sum = (sum & 0xFFFF) + (sum >> 16);
    }
    return (uint16_t)~sum;
}

/* UDP checksum（含伪头）——补充：部分路由器/网关校验 UDP
   checksum，checksum=0 的 DHCP DISCOVER 可能被丢弃（RFC 允许 0，
   但实测部分家用路由器拒绝） */
static uint16_t udp_checksum(const uint8_t *ip, const uint8_t *udp, int udp_len)
{
    uint32_t sum = 0;
    sum += rd16(ip + 12); sum += rd16(ip + 14);   /* src IP */
    sum += rd16(ip + 16); sum += rd16(ip + 18);   /* dst IP */
    sum += 17;                                     /* protocol UDP */
    sum += (uint32_t)udp_len;
    for (int i = 0; i + 1 < udp_len; i += 2)
    {
        sum += (uint16_t)((udp[i] << 8) | udp[i + 1]);
    }
    if (udp_len & 1)
    {
        sum += (uint16_t)(udp[udp_len - 1] << 8);
    }
    while (sum >> 16)
    {
        sum = (sum & 0xFFFF) + (sum >> 16);
    }
    uint16_t c = (uint16_t)~sum;
    return c ? c : 0xFFFF;                         /* 计算结果 0 填 0xFFFF（RFC 768） */
}

/* ====== 传感器采集（common 驱动：光敏 lux + PIR 边沿） ======
 *   LDR  = GPIO5 / ADC1_CH5 —— drv_ldr.c 的 ldr_read()，属性上报
 *   PIR  = GPIO21           —— drv_hcsr501.c 的 hcsr501_edge_count()，事件上报
 *   两者都是 common/driver 的公共接口，不含任何 ESP-IDF/HAL 细节。 */

/* PIR 边沿检测：记录上次累计边沿数，边沿数变化即有人/无人状态改变。
 * 方向由当前电平给出（1=有人、0=无人）。HC-SR501 中断在 hcsr501_init 里已配好。 */
static uint32_t s_pir_last_edges = 0;
static int      s_pir_init_done  = 0;

/* 采集一次 PIR 边沿事件。返回 1 表示有事件（并填 *level），0 表示无变化。 */
static int pir_poll_event(int *level)
{
    uint32_t edges;

    if (!s_pir_init_done)
    {
        return 0;
    }
    edges = hcsr501_edge_count();
    if (edges == s_pir_last_edges)
    {
        return 0;
    }
    s_pir_last_edges = edges;
    *level = hcsr501_get_level();
    return 1;
}

/* ====== 发送封装：STA 接口发送以太网帧 ====== */
static void sta_send(const uint8_t *frame, uint16_t len)
{
    /* 打印 esp_wifi_internal_tx 返回值——确认 DISCOVER
       等数据帧是否真正进入固件 TX 链（连真实路由器后数据面未验证，
       ret!=0 则帧被固件拒——如 v5.4.1 的 0x3006 类接口状态检查）。 */

    esp_wifi_get_mac(WIFI_IF_STA, s_our_mac);   /* 现取：连接后接口 MAC 才有效 */

    /* 帧级 TX 打印移除，只保留发送动作 */
    esp_wifi_internal_tx(WIFI_IF_STA, (void *)frame, len);
}

/* ====== DHCP 报文构造（UDP 67 载荷，msg_type 1=DISCOVER 3=REQUEST） ====== */
static int build_dhcp(uint8_t *dhcp, uint8_t msg_type, uint32_t xid,
                      uint32_t req_ip, uint32_t server_ip)
{
    dhcp[0] = 1;                        /* BOOTREQUEST */
    dhcp[1] = 1; dhcp[2] = 6; dhcp[3] = 0;
    wr32(dhcp + 4, xid);
    wr16(dhcp + 8, 0);                  /* secs */
    wr16(dhcp + 10, 0);                 /* flags=单播 */
    wr32(dhcp + 12, 0);                 /* ciaddr */
    wr32(dhcp + 16, 0);                 /* yiaddr */
    wr32(dhcp + 20, 0);                 /* siaddr */
    wr32(dhcp + 24, 0);                 /* giaddr */
    memcpy(dhcp + 28, s_our_mac, 6);    /* chaddr */
    memset(dhcp + 34, 0, 16 + 64 + 128);
    wr32(dhcp + 236, 0x63825363);       /* magic cookie */
    uint8_t *o = dhcp + 240;
    *o++ = 53; *o++ = 1; *o++ = msg_type;              /* msg type */
    if (msg_type == 3)                                  /* REQUEST */
    {
        *o++ = 50; *o++ = 4; wr32(o, req_ip); o += 4;   /* requested IP */
        *o++ = 54; *o++ = 4; wr32(o, server_ip); o += 4;/* server id */
    }
    else
    {
        *o++ = 55; *o++ = 4; *o++ = 1; *o++ = 3; *o++ = 6; *o++ = 15;
    }
    *o++ = 255;
    return (int)(o - dhcp);
}

/* 封装 IP+UDP 帧发送（DHCP：sport 68 → dport 67，DA 广播） */
static void send_dhcp_pkt(uint8_t msg_type, uint32_t xid,
                          uint32_t req_ip, uint32_t server_ip)
{
    uint8_t f[320];
    uint8_t dhcp[300];
    int plen = build_dhcp(dhcp, msg_type, xid, req_ip, server_ip);
    int udp_len = 8 + plen;
    int total = 14 + 20 + udp_len;

    memset(f, 0xFF, 6);                 /* DA = 广播 */
    memcpy(f + 6, s_our_mac, 6);
    wr16(f + 12, 0x0800);
    uint8_t *ip = f + 14;
    ip[0] = 0x45; ip[1] = 0;
    wr16(ip + 2, (uint16_t)(20 + udp_len));
    wr16(ip + 4, 0); wr16(ip + 6, 0x4000);
    ip[8] = 64; ip[9] = 17;
    wr16(ip + 10, 0);
    wr32(ip + 12, 0);                   /* src 0.0.0.0 */
    wr32(ip + 16, 0xFFFFFFFF);          /* dst 255.255.255.255 */
    wr16(ip + 10, ip_checksum(ip, 20));
    uint8_t *udp = ip + 20;
    wr16(udp + 0, 68); wr16(udp + 2, 67);
    wr16(udp + 4, (uint16_t)udp_len);
    /* UDP checksum 补全（原 0——部分路由器丢弃）——先置 0
       再计算写入 */
    wr16(udp + 6, 0);
    memcpy(udp + 8, dhcp, (size_t)plen);
    wr16(udp + 6, udp_checksum(ip, udp, udp_len));
    sta_send(f, (uint16_t)total);
}

/* ARP 请求（解析网关 MAC） */
static void send_arp_request(uint32_t target_ip)
{
    uint8_t f[42];
    memset(f, 0xFF, 6);                 /* DA = 广播 */
    memcpy(f + 6, s_our_mac, 6);
    wr16(f + 12, 0x0806);
    uint8_t *arp = f + 14;
    wr16(arp + 0, 1);                   /* htype */
    wr16(arp + 2, 0x0800);              /* ptype */
    arp[4] = 6; arp[5] = 4;             /* hlen/plen */
    wr16(arp + 6, 1);                   /* REQUEST */
    memcpy(arp + 8, s_our_mac, 6);      /* SHA */
    wr32(arp + 14, s_our_ip);           /* SPA */
    memset(arp + 18, 0, 6);             /* THA */
    wr32(arp + 24, target_ip);          /* TPA */
    sta_send(f, 42);
}

/* IP+TCP 帧封装（DST=服务器，DA=网关 MAC 转发） */
static int build_tcp_frame(uint8_t *f, uint8_t flags, uint32_t seq,
                           uint32_t ack, const uint8_t *payload, int plen)
{
    int tcp_len = 20 + plen;
    int total = 14 + 20 + tcp_len;
    memcpy(f, s_gw_mac, 6);             /* DA = 网关 */
    memcpy(f + 6, s_our_mac, 6);
    wr16(f + 12, 0x0800);
    uint8_t *ip = f + 14;
    ip[0] = 0x45; ip[1] = 0;
    wr16(ip + 2, (uint16_t)(20 + tcp_len));
    wr16(ip + 4, 0); wr16(ip + 6, 0x4000);
    ip[8] = 64; ip[9] = 6;
    wr16(ip + 10, 0);
    wr32(ip + 12, s_our_ip);
    wr32(ip + 16, s_server_ip);
    wr16(ip + 10, ip_checksum(ip, 20));
    uint8_t *tcp = ip + 20;
    wr16(tcp + 0, s_local_port);
    wr16(tcp + 2, MQTT_SERVER_PORT);
    wr32(tcp + 4, seq);
    wr32(tcp + 8, ack);
    /* TCP 8 个 flags 全部位于 tcp[13]
       （bit0=FIN bit1=SYN bit2=RST bit3=PSH bit4=ACK ...）；
       tcp[12] 高 4 位=首部长度、低 4 位为保留位——原实现把 flags
       拆到 tcp[12]/tcp[13] 导致 SYN 丢失、ACK 变 FIN——TCP 永不建立。 */
    tcp[12] = 0x50;                      /* data offset 5 */
    tcp[13] = (uint8_t)flags;            /* FIN SYN RST PSH ACK URG ECE CWR */
    wr16(tcp + 14, 0x2000);              /* window */
    wr16(tcp + 16, 0);                   /* checksum 占位 */
    wr16(tcp + 18, 0);
    if (plen > 0)
    {
        memcpy(tcp + 20, payload, (size_t)plen);
    }
    wr16(tcp + 16, tcp_checksum(ip, tcp, tcp_len));
    return total;
}

/* ====== MQTT 报文构造 ====== */
static int mqtt_build_connect(uint8_t *buf)
{
    uint8_t var[96];                              /* 64→96（加认证后 vlen=71） */
    int vlen = 0;
    var[vlen++] = 0; var[vlen++] = 4;                    /* 协议名长度 "MQTT" */
    memcpy(var + vlen, "MQTT", 4); vlen += 4;
    var[vlen++] = 4;                                      /* level 3.1.1 */
    /* 认证开启（bit7=username、bit6=password、bit1=clean session） */
    var[vlen++] = 0xC2;
    /* keepalive 用宏统一（原硬编码 60 与保活检查 30 不一致——
       客户端 PING 更频繁无害，但统一更规范） */
    wr16(var + vlen, MQTT_KEEPALIVE_SEC); vlen += 2;
    int cid = (int)strlen(MQTT_CLIENT_ID);
    var[vlen++] = (uint8_t)(cid >> 8); var[vlen++] = (uint8_t)cid;
    memcpy(var + vlen, MQTT_CLIENT_ID, (size_t)cid); vlen += cid;
    /* clientid 后追加用户名/密码（各 2 字节长度前缀 + 内容） */
    int un = (int)strlen(MQTT_BROKER_USERNAME);
    var[vlen++] = (uint8_t)(un >> 8); var[vlen++] = (uint8_t)un;
    memcpy(var + vlen, MQTT_BROKER_USERNAME, (size_t)un); vlen += un;
    int pw = (int)strlen(MQTT_BROKER_PASSWORD);
    var[vlen++] = (uint8_t)(pw >> 8); var[vlen++] = (uint8_t)pw;
    memcpy(var + vlen, MQTT_BROKER_PASSWORD, (size_t)pw); vlen += pw;
    buf[0] = 0x10;                                        /* CONNECT */
    buf[1] = (uint8_t)vlen;                               /* 剩余长度（<128） */
    memcpy(buf + 2, var, (size_t)vlen);
    return 2 + vlen;
}

static int mqtt_build_publish(uint8_t *buf, const char *topic,
                              const char *payload)
{
    uint8_t var[128];
    int vlen = 0;
    int tlen = (int)strlen(topic);
    int plen = (int)strlen(payload);
    var[vlen++] = (uint8_t)(tlen >> 8); var[vlen++] = (uint8_t)tlen;
    memcpy(var + vlen, topic, (size_t)tlen); vlen += tlen;
    memcpy(var + vlen, payload, (size_t)plen); vlen += plen;
    buf[0] = 0x30;                                        /* PUBLISH QoS0（ThingsCloud 对 QoS1 上报不回 PUBACK，回退 QoS0） */
    buf[1] = (uint8_t)vlen;
    memcpy(buf + 2, var, (size_t)vlen);
    return 2 + vlen;
}

/* ====== 接收处理（drv_wifi.c wifi_sta_receive 弱符号调用） ====== */
/* RX 计数——host 层（sta_netif_rx 收到帧数）与
   "匹配本 MQTT 连接"帧数，配合 drv_wifi.c 的 g_wifi_rx_cnt 定位下行黑洞 */
static volatile uint32_t s_rx_host_cnt = 0;
static volatile uint32_t s_rx_tcp_cnt = 0;
/* 诊断（2026-11-21）：TCP 帧的 IP 匹配但【端口不匹配】次数。
 * 若连接失败时此值暴涨，说明下行帧到了、但 s_local_port 与服务器回包的
 * dst port 对不上（重连换端口后 broker 仍按旧 4 元组回包）→ 根因是端口，
 * 而不是 AP 缓存/PCB 下行黑洞。 */
static volatile uint32_t s_rx_tcp_mismatch = 0;
extern volatile uint32_t g_wifi_rx_cnt;

void sta_netif_rx(void *buffer, uint16_t len)
{
    s_rx_host_cnt++;
    const uint8_t *f = (const uint8_t *)buffer;
    if (len < 14 + 20)
    {
        return;
    }
    uint16_t type = rd16(f + 12);
    const uint8_t *ip = f + 14;
    uint32_t src_ip = rd32(ip + 12);
    uint32_t dst_ip = rd32(ip + 16);

    if (type == 0x0806 && len >= 42)      /* ARP 应答 */
    {
        const uint8_t *arp = f + 14;
        /* 校验发送方 IP 必须是网关（SPA==s_gw_ip）——
           防其他设备冒充；TPA 必须是本机 IP */
        if (rd16(arp + 6) == 2 &&
            rd32(arp + 14) == s_gw_ip &&
            rd32(arp + 24) == s_our_ip)
        {
            memcpy(s_gw_mac, arp + 8, 6); /* 发送方 MAC = 网关 */
            s_arp_reply = 1;
        }
        return;
    }
    if (type != 0x0800)
    {
        return;
    }
    /* 
       1) 原 `dst_ip == 0xFFFFFFFF` 只接受广播 OFFER——但真实路由器
          （部分路由器）对广播 DISCOVER 常回【单播 OFFER】（dst=客户端
          IP/yiaddr）→ 被过滤丢弃 → 5 轮 DISCOVER 无响应；
       2) 原 `rd16(udp + 2) == 67` 检查的是 dport——但服务器→客户端
          报文的 dport 是 68（sport 才是 67）→ 永远不匹配。
       修复：不按 dst IP 过滤（单播/广播都收），按【源端口 sport==67】
       识别 DHCP 服务器报文。 */
    if (ip[9] == 17)   /* DHCP OFFER/ACK（单播或广播） */
    {
        const uint8_t *udp = ip + (ip[0] & 0x0F) * 4;
        if (rd16(udp + 0) == 67)               /* sport 67（DHCP 服务器） */
        {
            const uint8_t *dhcp = udp + 8;
            uint32_t rcv_xid = rd32(dhcp + 4);
            uint32_t rcv_yi = rd32(dhcp + 16);
            /* 校验 xid——只处理本会话的 DHCP 报文 */
            if (rcv_xid != 0xCAFE1889u)
            {
                return;
            }
            uint8_t mt = 0;
            uint32_t router = 0;
            uint32_t server_id = 0;
            int avail = (int)(len - (uint16_t)((const uint8_t *)(dhcp)-f));
            int opt_len = avail - 240;
            const uint8_t *o = dhcp + 240;
            int i = 0;
            while (i < opt_len && o[0] != 255)
            {
                if (o[0] == 0) { o++; i++; continue; }
                if (o[0] == 53 && o[1] >= 1) { mt = o[2]; }
                /* 解析 option 3（ROUTER）——网关自动获取 */
                if (o[0] == 3 && o[1] >= 4) { router = rd32(o + 2); }
                /* 解析 option 54（server identifier） */
                if (o[0] == 54 && o[1] >= 4) { server_id = rd32(o + 2); }
                i += 2 + o[1]; o += 2 + o[1];
            }
            if (mt == 2)                         /* OFFER */
            {
                s_offer_yiaddr = rcv_yi;
                if (router != 0)
                {
                    s_gw_ip = router;            /* 网关 = option 3 */
                }
                if (server_id != 0)
                {
                    s_dhcp_server_ip = server_id;
                }
                s_dhcp_offer = 1;
            }
            else if (mt == 5)                    /* ACK */
            {
                s_our_ip = rcv_yi;
                if (router != 0)
                {
                    s_gw_ip = router;
                }
                s_dhcp_ack = 1;
            }
        }
        return;
    }
    if (ip[9] == 6 && dst_ip == s_our_ip && src_ip == s_server_ip)
    {
        const uint8_t *tcp = ip + (ip[0] & 0x0F) * 4;
        /* 诊断：IP 层已匹配（broker→本机），但端口对不上就计数。
         * 只看 sport==1883（broker 回包），不双端口匹配即有异常。 */
        if (rd16(tcp + 0) == MQTT_SERVER_PORT && rd16(tcp + 2) != s_local_port)
        {
            s_rx_tcp_mismatch++;
        }
        if (rd16(tcp + 0) == MQTT_SERVER_PORT && rd16(tcp + 2) == s_local_port)
        {
            s_rx_tcp_cnt++;
            /* flags 直接读 tcp[13]——原实现
               (tcp[13]<<4) 截断后 SYN+ACK/ACK 识别失败 */
            uint8_t fl = tcp[13];
            uint32_t seq = rd32(tcp + 4);
            uint32_t ack = rd32(tcp + 8);
            int hlen = (tcp[12] >> 4) * 4;

            /* 收到服务器任何 TCP 数据即刷新活动时间（保活判定） */
            s_last_activity_ms = rt_tick_get();
            if ((fl & 0x12) == 0x12)             /* SYN+ACK */
            {
                s_server_seq = seq + 1;
                s_server_ack = ack;
                s_tcp_synack = 1;
            }
            else if ((fl & 0x10) == 0x10)        /* ACK */
            {
                s_server_ack = ack;
                if ((fl & 0x08) == 0x08)         /* PSH 数据 */
                {
                    const uint8_t *data = tcp + hlen;
                    int dlen = (int)(len - (uint16_t)((const uint8_t *)(data)-f));
                    /* CONNACK 结构——data[1]=剩余长度(2)、
                       data[2]=ack flags、data[3]=return code（0=成功）——
                       原检查 data[2] 会误判失败为成功 */
                    if (dlen >= 4 && data[0] == 0x20 && data[1] == 2)
                    {
                        if (data[3] == 0)
                        {
                            s_mqtt_connack = 1;
                        }
                        else
                        {
                            rt_kprintf("[MQTT] CONNACK refused rc=%u\r\n",
                                       (unsigned)data[3]);
                        }
                    }
                    else if (dlen >= 2 && data[0] == 0xD0)   /* PINGRESP */
                    {
                        s_ping_resp = 1;
                    }
                    else if (dlen >= 4 && data[0] == 0x40)   /* PUBACK */
                    {
                        s_puback = 1;
                    }
                    else if (dlen >= 2 && data[0] == 0x90)   /* SUBACK */
                    {
                        s_mqtt_suback = 1;
                        /* 打印每个过滤器的订阅返回码（0x80=被拒） */
                        rt_kprintf("[MQTT] SUBACK rc:");
                        for (int i = 4; i < dlen && i < 8; i++)
                        {
                            rt_kprintf(" %02x", data[i]);
                        }
                        rt_kprintf("\r\n");
                    }
                    else if (dlen >= 5 && (data[0] & 0xF0) == 0x30)  /* 下行 PUBLISH */
                    {
                        /* 0x3x rem_len(varint) topic_len topic [pkt_id] payload */
                        int rl = 0, mul = 1, hdr = 1, i;
                        for (i = 1; i < 5 && i < dlen; i++)
                        {
                            rl += (data[i] & 0x7F) * mul;
                            mul *= 128;
                            if ((data[i] & 0x80) == 0) { hdr = i + 1; break; }
                        }
                        if (hdr + 2 <= dlen)
                        {
                            int tl = (data[hdr] << 8) | data[hdr + 1];
                            int plen = dlen - (hdr + 2 + tl);
                            if (tl > 0 && tl < (int)sizeof(s_pub_topic) && plen > 0 &&
                                plen < (int)sizeof(s_cmd_buf) - 1)
                            {
                                memcpy(s_pub_topic, data + hdr + 2, (size_t)tl);
                                s_pub_topic[tl] = 0;
                                memcpy(s_cmd_buf, data + hdr + 2 + tl, (size_t)plen);
                                s_cmd_buf[plen] = 0;
                                s_cmd_flag = 1;
                            }
                        }
                    }
                    /* 任何带 ACK 的包（含 PSH+ACK
                       数据包）都表示对方已收到我们的数据——统一置位
                       s_tcp_ack，避免服务器以 PSH+ACK 确认 PUBLISH 时
                       tcp_send_wait 等待超时误判失败 */
                    s_tcp_ack = 1;
                    /* 收到服务器数据 → 记录待回累积 ACK
                       （原实现从不 ACK——broker 持续重传 CONNACK，实测同
                       seq 重传 4 次；连接长期处于异常，后续 PUBLISH/重连
                       全无响应）。ACK 由主循环发送（RX 回调不做 TX）；
                       同时单调推进 s_server_seq，使后续帧确认号正确
                       PSH+ACK+FIN
                       合并帧序号消耗 = dlen + 1（FIN 占 1 字节），否则
                       服务器端 FIN 永远接不到确认（见 README_14 228.14） */
                    {
                        uint32_t endh = seq + (uint32_t)dlen;
                        if ((fl & 0x01) != 0)
                        {
                            endh += 1;
                        }
                        if (endh > s_server_seq)
                        {
                            s_server_seq = endh;
                        }
                    }
                    s_rx_ack_pending = s_server_seq;
                }
                else
                {
                    s_tcp_ack = 1;               /* 纯 ACK = 数据确认 */
                    /* 收到 FIN 时 ACK 需 +1（FIN 消耗一个
                       序号）——原实现不回 FIN 确认，服务器端持续重传 FIN
                       （实测 0.5s/1s/2s 间隔重传），会话残留影响后续建连 */
                    if ((fl & 0x01) != 0)
                    {
                        s_rx_ack_pending = seq + 1;
                    }
                }
            }
        }
    }
}

/* ====== 等待事件（超时返回 -1） ====== */
static int wait_flag(volatile uint8_t *flag, int timeout_ms)
{
    int waited = 0;
    while (!*flag && waited < timeout_ms)
    {
        rt_thread_mdelay(50);
        waited += 50;
    }
    return *flag ? 0 : -1;
}

/* ================================================================
 * 
 * 帧级 MQTT 客户端模块——TCP 重传、连接状态机、keepalive 保活、
 * 断线检测与自动重连（210 轮审核指出的"演示级可靠性"短板补强）。
 * ================================================================ */

/* TCP 发送并等待确认（flag 由 sta_netif_rx 置位），超时重传（最多 3 次）。
   重传必须使用【相同序号】——原实现每次循环都
   s_my_seq += plen，重传包 seq 与首次不同 → 服务器视为乱序丢弃。
   修正：循环外保存基准序号，循环内恢复，仅成功确认后才递增一次。 */
static int tcp_send_wait(uint8_t flags, const uint8_t *payload, int plen,
                         volatile uint8_t *ack_flag, int timeout_ms,
                         int attempts)
{
    uint8_t f[192];
    uint32_t seq = s_my_seq;              /* 基准序号（重传保持一致） */
    for (int retry = 0; retry < attempts; retry++)
    {
        s_my_seq = seq;                   /* 重传恢复序号 */
        int total = build_tcp_frame(f, flags, s_my_seq, s_server_seq,
                                    payload, plen);
        sta_send(f, (uint16_t)total);
        if (wait_flag(ack_flag, timeout_ms) == 0)
        {
            if (payload != NULL && plen > 0)
            {
                s_my_seq += (uint32_t)plen;   /* 仅成功确认后递增一次 */
            }
            return 0;
        }
    }
    return -1;
}

/* TCP 三次握手（SYN→SYN-ACK→ACK），失败返回 -1 */
static int mqtt_tcp_connect(void)
{
    uint8_t f[64];
    int total;

    s_tcp_synack = 0;
    /* 2s→8s 等待 + ARP 广播刷新——
       AP 省电缓存只在 STA 有上行广播时投递积压的下行单播；配合服务器
       SYN-ACK 1s/3s/6s 重传，8s 内必收到（详见 README_14 228.17） */
    total = build_tcp_frame(f, 0x02, s_my_seq, 0, NULL, 0);   /* SYN */
    sta_send(f, (uint16_t)total);
    int waited = 0;
    while (!s_tcp_synack && waited < 8000)
    {
        rt_thread_mdelay(250);
        waited += 250;
        if (waited == 1500 || waited == 3500 || waited == 6000)
        {
            send_arp_request(s_gw_ip);   /* 上行广播 → AP 投递缓存的 SYN-ACK */
        }
    }
    if (!s_tcp_synack)
    {
        return -1;
    }
    s_my_seq = s_server_ack;                   /* 本地 seq = 服务器确认号 */
    total = build_tcp_frame(f, 0x10, s_my_seq, s_server_seq, NULL, 0); /* ACK */
    sta_send(f, (uint16_t)total);
    return 0;
}

/* MQTT CONNECT（重试 3 次等 CONNACK） */
static int mqtt_connect_session(void)
{
    uint8_t mq[80];
    int mlen = mqtt_build_connect(mq);

    s_mqtt_connack = 0;
    /* 单次 CONNECT——失败下一周期重来 */
    for (int round = 0; round < 1 && !s_mqtt_connack; round++)
    {
        s_mqtt_connack = 0;
        if (tcp_send_wait(0x18, mq, mlen, &s_mqtt_connack, 5000, 1) == 0)
        {
            return 0;
        }
    }
    return -1;
}

/* 发布（PSH+ACK，等 TCP ACK 确认，失败返回 -1 触发重连）。
   长连接第 3 条发布起无 ACK——AP 省电
   缓存会扣住【长连接期间】的下行确认（HTTP 短连接版每轮新建连接在 SYN
   阶段有 ARP 刷新，故不受影响；长连接仅建连时刷一次 → 发布重传是单播、
   刷不开缓存 → 15s 重传全无确认，服务器仅入库前 2 条）。
   修复：每次发布重试前先发一次 ARP 广播（上行广播 → AP 投递积压的
   下行），3s 等待窗口内迟到的 ACK 即到达；同序号重传语义不变。 */
static int mqtt_publish_data(const char *topic, const char *payload)
{
    uint8_t mq[160];
    int plen = mqtt_build_publish(mq, topic, payload);

    /* QoS0 上报：等 broker TCP ACK（ThingsCloud 接入层不支持 QoS1
       上报——实测无 PUBACK 且最终断连，故回退 QoS0，与私有服务器同模式） */
    s_tcp_ack = 0;
    for (int retry = 0; retry < 5; retry++)
    {
        send_arp_request(s_gw_ip);        /* 上行广播刷新 AP 缓存 */
        if (tcp_send_wait(0x18, mq, plen, &s_tcp_ack, 3000, 1) == 0)
        {
            return 0;
        }
    }
    return -1;
}

/* keepalive：PINGREQ 等 PINGRESP（60s 无活动触发） */
static int mqtt_ping(void)
{
    static const uint8_t ping[2] = {0xC0, 0x00};   /* PINGREQ */
    s_ping_resp = 0;
    if (tcp_send_wait(0x18, ping, 2, &s_ping_resp, 5000, 2) != 0)
    {
        rt_kprintf("[MQTT] PING no response\r\n");
        return -1;
    }
    return 0;
}

/* 断线检测：超过 ACTIVITY_TIMEOUT_MS 无服务器数据 → PING 探活 →
   无响应 → 判定断线，状态复位（触发重连） */
static void mqtt_keepalive_check(void)
{
    if (s_mqtt_state != MQTT_STATE_CONNECTED)
    {
        return;
    }
    if ((rt_tick_get() - s_last_activity_ms) < ACTIVITY_TIMEOUT_MS)
    {
        return;
    }
    rt_kprintf("[MQTT] idle %u ms, PING\r\n",
               (unsigned)(rt_tick_get() - s_last_activity_ms));
    if (mqtt_ping() != 0)
    {
        rt_kprintf("[MQTT] link lost, reconnect...\r\n");
        s_mqtt_state = MQTT_STATE_DISCONNECTED;
    }
}

/* 建立/恢复连接（TCP + MQTT），成功返回 0 */
static int mqtt_establish(void)
{
    if (mqtt_tcp_connect() != 0)
    {
        return -1;
    }
    rt_kprintf("[MQTT] TCP connected to %u.%u.%u.%u:%u\r\n",
               (unsigned)((s_server_ip >> 24) & 0xFF),
               (unsigned)((s_server_ip >> 16) & 0xFF),
               (unsigned)((s_server_ip >> 8) & 0xFF),
               (unsigned)(s_server_ip & 0xFF),
               MQTT_SERVER_PORT);
    if (mqtt_connect_session() != 0)
    {
        return -1;
    }
    rt_kprintf("[MQTT] MQTT connected (keepalive %d s)\r\n", MQTT_KEEPALIVE_SEC);
    rt_kprintf("[DIAG] rx@connected: wifi=%u host=%u tcp=%u mism=%u port=%u\r\n",
               (unsigned)g_wifi_rx_cnt, (unsigned)s_rx_host_cnt,
               (unsigned)s_rx_tcp_cnt, (unsigned)s_rx_tcp_mismatch,
               (unsigned)s_local_port);
    s_last_activity_ms = rt_tick_get();
    /* 订阅命令主题（SUBSCRIBE→SUBACK，等 broker 下发通道就绪） */
    {
        /* 一次 SUBSCRIBE 订阅两个下发主题：attributes/push + command/send/+ */
        uint8_t sp[96];
        int slen = 0;
        const char *f1 = "attributes/push";
        const char *f2 = MQTT_CMD_TOPIC;
        int l1 = (int)strlen(f1), l2 = (int)strlen(f2);
        int rem = 2 + (2 + l1 + 1) + (2 + l2 + 1);
        sp[slen++] = 0x82;                       /* SUBSCRIBE */
        sp[slen++] = (uint8_t)rem;
        sp[slen++] = 0x00; sp[slen++] = 0x01;    /* packet id */
        sp[slen++] = (uint8_t)(l1 >> 8); sp[slen++] = (uint8_t)l1;
        memcpy(sp + slen, f1, (size_t)l1); slen += l1;
        sp[slen++] = 0x00;                       /* QoS0 */
        sp[slen++] = (uint8_t)(l2 >> 8); sp[slen++] = (uint8_t)l2;
        memcpy(sp + slen, f2, (size_t)l2); slen += l2;
        sp[slen++] = 0x00;                       /* QoS0 */
        s_mqtt_suback = 0;
        if (tcp_send_wait(0x18, sp, slen, &s_mqtt_suback, 5000, 2) == 0)
        {
            rt_kprintf("[MQTT] subscribed: \"attributes/push\" + \"%s\"\r\n", f2);
        }
        else
        {
            rt_kprintf("[MQTT] subscribe failed (no SUBACK)\r\n");
        }
    }
    return 0;
}

/* ====== 主流程 ====== */
/* ====== 网络引导（DHCP+ARP）与状态复位 ====== */

/* 复位全部网络/TCP/MQTT 状态（重引导前调用）；s_local_port 换新避免
   服务器侧旧连接 4 元组残留（复用 s_my_seq/s_local_port 独立于复位） */
static void mqtt_reset_net_state(void)
{
    s_our_ip = 0; s_gw_ip = 0;
    memset(s_gw_mac, 0, sizeof(s_gw_mac));
    s_offer_yiaddr = 0; s_dhcp_server_ip = 0;
    s_dhcp_offer = 0; s_dhcp_ack = 0; s_arp_reply = 0;
    s_tcp_synack = 0; s_mqtt_connack = 0; s_tcp_ack = 0; s_ping_resp = 0;
    s_puback = 0;
    s_mqtt_suback = 0; s_cmd_flag = 0;
    s_server_seq = 0; s_server_ack = 0;
    s_mqtt_state = MQTT_STATE_DISCONNECTED;
    s_rx_ack_pending = 0;
    s_pub_fails = 0;
    s_connect_backoff_ms = 0;
    s_next_connect_ms = 0;
    s_my_seq += 0x10000;                 /* 会话序号前进 */
    s_local_port += 0x100;
    s_last_activity_ms = 0;
    s_last_pub_ms = 0;                   /* 数据周期从头算（立即出数据） */
}

/* DHCP（DISCOVER→OFFER→REQUEST→ACK，最多 5 轮）→ 网关兜底 → ARP 解析网关
   MAC。成功返回 0；失败返回 -1（调用方决定停止或重试——重引导路径重试） */
static int mqtt_bootstrap(void)
{
    for (int round = 0; round < 5 && s_our_ip == 0; round++)
    {
        s_dhcp_offer = 0; s_dhcp_ack = 0;
        rt_thread_mdelay(3000);
        send_dhcp_pkt(1, 0xCAFE1889u, 0, 0);            /* DISCOVER */
        if (wait_flag(&s_dhcp_offer, 2000) != 0)
        {
            continue;
        }
        /* REQUEST 的 option 54 用 OFFER 的
           server identifier（RFC 2131），无则回退网关 IP */
        send_dhcp_pkt(3, 0xCAFE1889u, s_offer_yiaddr,
                      s_dhcp_server_ip ? s_dhcp_server_ip : s_gw_ip);
        if (wait_flag(&s_dhcp_ack, 2000) != 0)
        {
            continue;
        }
        rt_kprintf("[MQTT] DHCP ACK ip=%u.%u.%u.%u\r\n",
                   (unsigned)((s_our_ip >> 24) & 0xFF),
                   (unsigned)((s_our_ip >> 16) & 0xFF),
                   (unsigned)((s_our_ip >> 8) & 0xFF),
                   (unsigned)(s_our_ip & 0xFF));
    }
    /* DHCP 失败后的兜底网关宏化 + 门控——置 0 表示
       DHCP 失败即失败（返回 -1 由调用方处理，不再死循环停板） */
    if (s_our_ip == 0)
    {
        if (MQTT_FALLBACK_GW_IP == 0)
        {
            rt_kprintf("[MQTT] DHCP failed, no fallback gw\r\n");
            return -1;
        }
        rt_kprintf("[MQTT] DHCP failed, use fallback ip/gw\r\n");
        s_our_ip = 0x0A0A0065u;                    /* 10.10.0.101 兜底 */
    }
    if (s_gw_ip == 0)
    {
        if (MQTT_FALLBACK_GW_IP == 0)
        {
            rt_kprintf("[MQTT] no gateway resolved\r\n");
            return -1;
        }
        s_gw_ip = MQTT_FALLBACK_GW_IP;
    }

    /* ARP 解析网关 MAC */
    for (int round = 0; round < 5 && !s_arp_reply; round++)
    {
        s_arp_reply = 0;
        send_arp_request(s_gw_ip);
        if (wait_flag(&s_arp_reply, 1000) != 0)
        {
            continue;
        }
    }
    /* ARP 失败返回 -1——带全 0 网关 MAC 发 TCP
       （DA=00:00:00:00:00:00）必然不通 */
    if (!s_arp_reply)
    {
        rt_kprintf("[MQTT] ARP gw failed\r\n");
        return -1;
    }
    return 0;
}

int main(void)
{
    rt_device_t wlan_dev;

    rt_kprintf("Initializing WiFi hardware...\n");
    rt_kprintf("Hello World! Starting MQTT (LDR visible_light + PIR motionDetected)...\n");

    /* 1. 传感器初始化（common 驱动：光敏 + PIR） */
    {
        rt_err_t le = ldr_init();
        rt_err_t pe = hcsr501_init();
        rt_kprintf("[SENS] ldr=%s pir=%s (LDR=GPIO5, PIR=GPIO21)\r\n",
                   (le == RT_EOK) ? "OK" : "FAIL", (pe == RT_EOK) ? "OK" : "FAIL");
        if (pe == RT_EOK)
        {
            s_pir_last_edges = hcsr501_edge_count();   /* 基线：启动时不误报事件 */
            s_pir_init_done  = 1;
        }
        else
        {
            rt_kprintf("[SENS] WARNING: PIR init failed, motion events disabled\r\n");
        }
        if (le != RT_EOK)
        {
            rt_kprintf("[SENS] WARNING: ldr init failed, visible_light will be 0\r\n");
        }
    }

    /* 2. STA 连接：走 common 框架的 wifi_if 接口（异步投递 + 状态轮询） */
    rt_kprintf("[WIFI] wifi_if init + connect to \"%s\" ...\r\n", MQTT_SSID);
    if (wifi_if_init() != RT_EOK)
    {
        rt_kprintf("[WIFI] wifi_if_init FAILED\r\n");
        while (1) { rt_thread_mdelay(1000); }
    }
    if (wifi_if_sta_connect(MQTT_SSID, MQTT_PASSWORD) != RT_EOK)
    {
        rt_kprintf("[WIFI] wifi_if_sta_connect FAILED\r\n");
        while (1) { rt_thread_mdelay(1000); }
    }
    /* 等待关联成功（wifi_if 是异步的）。最多 30 s，期间打印进度。 */
    {
        int waited = 0;
        wifi_if_status_t st;
        while (waited < 30000)
        {
            if (wifi_if_status(&st) == RT_EOK &&
                st.mode == WIFI_IF_MODE_STA && st.connected)
            {
                rt_kprintf("[WIFI] STA connected via wifi_if (%d ms)\r\n", waited);
                break;
            }
            rt_thread_mdelay(500);
            waited += 500;
        }
        if (waited >= 30000)
        {
            rt_kprintf("[WIFI] STA connect TIMEOUT - check hotspot (2.4GHz) / password\r\n");
            while (1) { rt_thread_mdelay(1000); }
        }
    }
    /* 关闭 STA 省电：下行黑洞（SYN-ACK/CONNACK 收不到）实测由此引起。
       wifi_drv_apply_ps() 默认已是 WIFI_PS_NONE，这里直连 IDF 兜底确保生效。 */
    {
        esp_err_t pserr = esp_wifi_set_ps(WIFI_PS_NONE);
        rt_kprintf("[WIFI] power-save disable: %s\r\n",
                   (pserr == ESP_OK) ? "OK" : "FAIL");
    }

    /* 4. DHCP + ARP 引导（提取为函数，停摆时可从 IP 获取阶段重跑） */
    if (mqtt_bootstrap() != 0)
    {
        rt_kprintf("[MQTT] bootstrap failed, stop\r\n");
        while (1) { rt_thread_mdelay(1000); }
    }

    /* 状态机主循环——
       DISCONNECTED → 建立连接（TCP+MQTT，失败 3s 重试）
       → CONNECTED：周期发布 + keepalive 保活 + 断线检测重连 */
    /* 初始本地端口随启动时刻变化——复位后端口回到
       初始值会复用服务器遗留连接的 4 元组（实测重启后的 SYN 收到
       的是 fl=0x10 纯 ACK 而非 SYN-ACK） */
    s_local_port = (uint16_t)(0x4000 + ((uint16_t)rt_tick_get() & 0x2FFF));
    /* 传感器已在 main 开头初始化（ldr_init / hcsr501_init） */
    rt_kprintf("[MQTT] engine start: attr=%s evt=%s\r\n",
               MQTT_ATTR_TOPIC, MQTT_EVT_TOPIC);
    while (1)
    {
        /* STA TX 停摆（2 次发布无确认）后置位——
           从 DHCP 获取 IP 开始重跑网络流程（保留 WiFi 关联；连续 3 次
           引导失败自动重连 WiFi 再试） */
        if (s_need_bootstrap)
        {
            rt_kprintf("[MQTT] re-bootstrap: reset net state, DHCP->ARP flow\r\n");
            mqtt_reset_net_state();
            if (mqtt_bootstrap() != 0)
            {
                s_bootstrap_fails++;
                if (s_bootstrap_fails >= 3)
                {
                    rt_kprintf("[MQTT] bootstrap fail %u, reconnect WiFi and retry\r\n",
                               (unsigned)s_bootstrap_fails);
                    wifi_if_stop();
                    rt_thread_mdelay(1000);
                    wifi_if_sta_connect(MQTT_SSID, MQTT_PASSWORD);
                    rt_thread_mdelay(3000);
                    s_bootstrap_fails = 0;
                }
                else
                {
                    rt_thread_mdelay(3000);
                }
                continue;
            }
            s_need_bootstrap = 0;
            s_bootstrap_fails = 0;
            rt_kprintf("[MQTT] re-bootstrap OK, resume publishing\r\n");
        }

        /* ① 数据生成：
           - 光敏 lux：每 PUBLISH_PERIOD_MS 读一次 → 属性 attributes
           - PIR 边沿：检测到有人/无人变化 → 事件 event/report/1000
           两类数据各自 pending，连接后在同一 TCP 会话上串行发出。 */
        char attr_payload[64] = {0};    /* {"visible_light":NNNNN} */
        char evt_payload[80]  = {0};    /* {"method":"motionDetected","params":{"pir":1}} */
        int  attr_pending = 0;
        int  evt_pending  = 0;

        /* 光敏：5 s 周期采样 */
        if ((rt_tick_get() - s_last_pub_ms) >= PUBLISH_PERIOD_MS)
        {
            ldr_data_t ld;
            rt_err_t le = ldr_read(&ld);
            s_last_pub_ms = rt_tick_get();
            if ((le == RT_EOK) && ld.valid)
            {
                rt_snprintf(attr_payload, sizeof(attr_payload),
                            "{\"visible_light\":%u}", (unsigned)ld.lux);
                attr_pending = 1;
                rt_kprintf("[SENS] lux=%u raw=%u\r\n", (unsigned)ld.lux, (unsigned)ld.raw);
            }
            else
            {
                rt_kprintf("[SENS] ldr read fail/INVALID (err=%d valid=%d raw=%u) - skip\r\n",
                           (int)le, (int)ld.valid, (unsigned)ld.raw);
            }
        }

        /* PIR：边沿触发（非周期）——有人/无人变化各报一次 */
        {
            int level = 0;
            if (pir_poll_event(&level))
            {
                rt_snprintf(evt_payload, sizeof(evt_payload),
                            "{\"method\":\"%s\",\"params\":{\"pir\":%d}}",
                            MQTT_EVT_METHOD, level ? 1 : 0);
                evt_pending = 1;
                rt_kprintf("[SENS] PIR edge -> %s (event pending)\r\n",
                           level ? "SOMEONE" : "CLEAR");
            }
        }

        /* 连接触发：任一数据 pending 即可 */
        {
            int have_data = attr_pending || evt_pending;
        /* ② 有采集数据且空闲 → 建立短会话连接（单次尝试；失败按指数退避，
           避免"1 秒 1 连"把 CC/防火墙计数器打爆、也留时间给黑名单过期） */
        if (have_data && s_mqtt_state == MQTT_STATE_DISCONNECTED)
        {
            if ((int32_t)(rt_tick_get() - s_next_connect_ms) >= 0)
            {
                s_local_port += 0x100;
                s_my_seq += 0x100;
                rt_kprintf("[MQTT] data ready, connecting (port %u)...\r\n",
                           (unsigned)s_local_port);
                if (mqtt_establish() == 0)
                {
                    s_mqtt_state = MQTT_STATE_CONNECTED;
                    s_connect_backoff_ms = 0;
                    s_session_msgs = 0;
                }
                else
                {
                    s_connect_backoff_ms = (s_connect_backoff_ms == 0) ? 1000
                                          : ((s_connect_backoff_ms >= 30000) ? 30000
                                             : (uint16_t)(s_connect_backoff_ms * 2));
                    s_next_connect_ms = rt_tick_get() + s_connect_backoff_ms;
                    rt_kprintf("[MQTT] connect fail, backoff %u ms\r\n",
                               (unsigned)s_connect_backoff_ms);
                    /* 诊断（2026-11-21）：定位 CONNACK 丢失在哪一层。
                     * wifi_rx=芯片收帧总数, host=进入 sta_netif_rx,
                     * tcp=端口匹配, mismatch=IP对但端口不匹配。
                     *   wifi_rx 不涨         -> 下行帧没到芯片(射频/AP)
                     *   wifi_rx涨 host不涨    -> BSP 分发异常
                     *   host涨 tcp不涨        -> 被 IP/端口过滤
                     *   mismatch 涨           -> 端口对不上(重连换端口) */
                    rt_kprintf("[DIAG] rx: wifi=%u host=%u tcp=%u mism=%u port=%u "
                               "synack=%u connack=%u\r\n",
                               (unsigned)g_wifi_rx_cnt, (unsigned)s_rx_host_cnt,
                               (unsigned)s_rx_tcp_cnt, (unsigned)s_rx_tcp_mismatch,
                               (unsigned)s_local_port,
                               (unsigned)s_tcp_synack, (unsigned)s_mqtt_connack);
                    s_mqtt_state = MQTT_STATE_DISCONNECTED;
                    continue;
                }
            }
        }

        /* ③ 已连接且有【属性】数据 → 发布一条。
         * 注意：条件必须是 attr_pending 而非 have_data —— 只有 PIR 事件时
         * attr_payload 是空的，若进入本块会误报 "sent attributes payload="（空），
         * 且错误地清零失败计数。事件走下方 ③-b。 */
        if (attr_pending && s_mqtt_state == MQTT_STATE_CONNECTED)
        {
            int pres = mqtt_publish_data(MQTT_ATTR_TOPIC, attr_payload);
            if (pres != 0)
            {
                /* 注释掉"断开重连"
                   ——AP 缓存问题的根治（228.17：8s 等待 + ARP 广播刷缓存）后
                   "2 条后停摆/无确认"已基本消失（19:06 HTTPS 实测 8/8 一次成
                   功、零停摆），主动断开重引导不再需要。保留失败打印，连接
                   持续使用、失败由下方退出机制与退避重试兜底 */
                s_pub_fails++;
                /* 连续 2 次发布无确认 →
                   断开 TCP/MQTT 连接并重引导（从 DHCP 重新开始）——
                   注释掉断开重连
                if (s_pub_fails >= 2)
                {
                    rt_kprintf("[MQTT] STA TX stall (%u no-ACK), disconnect & re-bootstrap\r\n",
                               (unsigned)s_pub_fails);
                    s_pub_fails = 0;
                    s_mqtt_state = MQTT_STATE_DISCONNECTED;
                    s_need_bootstrap = 1;
                    continue;
                }
                */
                rt_kprintf("[MQTT] publish no-ACK(%u), keep connection (data likely lost)\r\n",
                           (unsigned)s_pub_fails);
            }
            else
            {
                s_pub_fails = 0;
                s_session_msgs++;
                rt_kprintf("[MQTT] sent \"%s\" payload=%s\r\n",
                           MQTT_ATTR_TOPIC, attr_payload);
                /* 发满 2 条主动断开并
                   重引导（规避固件 TX 停摆窗口）——注释掉断开重连
                if (s_session_msgs >= 2)
                {
                    rt_kprintf("[MQTT] session 2 msgs done, re-bootstrap\r\n");
                    s_mqtt_state = MQTT_STATE_DISCONNECTED;
                    s_need_bootstrap = 1;
                    continue;
                }
                */
            }
        }
        /* ③-b 事件上报（MQTT 已连接时）——属性发完再发 PIR 事件，避免 seq 竞争 */
        if (evt_pending && s_mqtt_state == MQTT_STATE_CONNECTED)
        {
            int eres = mqtt_publish_data(MQTT_EVT_TOPIC, evt_payload);
            if (eres == 0)
            {
                s_pub_fails = 0;
                rt_kprintf("[MQTT] EVENT sent \"%s\" payload=%s\r\n",
                           MQTT_EVT_TOPIC, evt_payload);
            }
            else
            {
                s_pub_fails++;
                rt_kprintf("[MQTT] EVENT publish FAIL (keep connection)\r\n");
            }
        }

        /* 连接失败计数 → 怀疑 SERVER_IP 过期（Q4 风险提示） */
        if (s_mqtt_state == MQTT_STATE_DISCONNECTED && have_data)
        {
            s_connect_fail_cnt++;
            if (s_connect_fail_cnt == IP_STALE_WARN_AFTER)
            {
                rt_kprintf("[MQTT] WARNING: %u connect failures - MQTT_SERVER_IP (0x%08X) "
                           "may be STALE. Re-run: nslookup gz-5-mqtt.iot-api.com\r\n",
                           (unsigned)s_connect_fail_cnt, (unsigned)MQTT_SERVER_IP);
            }
        }
        else if (s_mqtt_state == MQTT_STATE_CONNECTED)
        {
            s_connect_fail_cnt = 0;
        }
        }   /* 连接触发块闭合 */


        /* keepalive——【停用】：下行黑洞场景下 PING 判死会误触发重连死循环
           （10:53 实证：数据全送达、仅 ACK 丢失时 keepalive 却判线死）；
           broker 侧 keepalive 由每 5s 的 PUBLISH 满足，不会踢连接 */
        /* mqtt_keepalive_check(); */

        /* 下行命令：服务器 PUBLISH 到 MQTT_CMD_TOPIC 的内容 → msh 执行 */
        if (s_cmd_flag)
        {
            s_cmd_flag = 0;
            rt_kprintf("[TC-DOWN] topic=\"%s\" payload=\"%s\"\r\n",
                       s_pub_topic, s_cmd_buf);
            {
                extern int msh_exec(char *cmd, rt_size_t length);
                char cmd[100];
                char *p = strstr(s_cmd_buf, "\"cmd\":\"");
                int n = 0;
                if (p)
                {
                    /* 命令下发 JSON：提取 "cmd":"..." 字段内容执行 */
                    p += 7;
                    while (*p && *p != '\"' && n < (int)sizeof(cmd) - 1)
                    {
                        cmd[n++] = *p++;
                    }
                    cmd[n] = 0;
                    rt_kprintf("[TC-DOWN] exec cmd: \"%s\"\r\n", cmd);
                    msh_exec(cmd, (rt_size_t)n);
                }
                else if (s_cmd_buf[0] != '{')
                {
                    /* 纯文本 payload：整条作为 msh 命令执行 */
                    msh_exec(s_cmd_buf, (rt_size_t)strlen(s_cmd_buf));
                }
                /* JSON 属性下发（无 cmd 字段）：仅打印，由业务层处理 */
            }
        }

        /* 回 TCP ACK（收到服务器数据后置位） */
        if (s_rx_ack_pending != 0)
        {
            uint8_t af[54];
            sta_send(af, (uint16_t)build_tcp_frame(
                        af, 0x10, s_my_seq, s_rx_ack_pending, NULL, 0));
            s_rx_ack_pending = 0;
        }

        rt_thread_mdelay(20);
    }

    return 0;
}
