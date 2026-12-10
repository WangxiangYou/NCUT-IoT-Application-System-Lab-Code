/*********************************
 * ESP32-C6 RT-Thread HTTPS 应用（自 applications/mqtt 移植——
 * MQTT 协议层替换为 HTTP GET 上传）
 *
 * 功能：
 *   1. STA 模式连接外部热点（HTTP_SSID / HTTP_PASSWORD）；
 *   2. 帧级 DHCP 客户端（DISCOVER→OFFER→REQUEST→ACK）获取本机 IP；
 *   3. 帧级 ARP 解析网关 MAC；
 *   4. 帧级 TCP 客户端连接 HTTP 服务器（HTTP_SERVER_IP:PORT）；
 *   5. 帧级 HTTP/1.1 客户端——TCP 建立后发送一条 HTTP POST 请求
 *      （JSON body 携带温湿度数据，参考 ESP8266 HTTPClient 例程：
 *      POST /DataSet.php + Content-Type: application/json），收到服务器
 *      响应（状态码>0）后主动 FIN 关闭；【每次连接只发送一条数据】
 *      → 新周期（5s）新连接；
 *   6. 采集 DHT11 温湿度（one-wire 单总线，与 mqtt 版同实现）并随
 *      GET 上传（payload "temp,hum"，形如 ?data=30,50）。
 *
 * 本工程未集成 lwIP/协议栈——所有网络层（DHCP/ARP/TCP/HTTP）均为
 * 纯帧级实现（延续 ap_dhcpd 的风格），经 esp_wifi_internal_tx（STA
 * 接口）发送、wifi_sta_receive → sta_netif_rx 接收解析。
 *
 * 传感器接线：DHT11 DATA 脚接 GPIO8（DHT11_PIN 宏，按实际接线修改），
 * 并外接 10K 上拉到 3.3V（模块自带上拉的免接；代码另有 45K 内部上拉兜底）。
 *
 * 修改位置：HTTP_SSID / HTTP_PASSWORD / HTTP_SERVER_IP /
 *           HTTP_SERVER_PORT / HTTP_URLPATH / DHT11_PIN。
 * 说明：与 MQTT 应用（applications/mqtt）互斥启用（applications/SConscript
 * 的 using_app_mqtt / using_app_HTTPS，一次只能启用一个——均为 main() 入口，
 * 且都定义 sta_netif_rx）。
 *********************************/

#include <rtthread.h>
#include <rtdevice.h>
#include <string.h>
#include "esp_wifi.h"
#include "esp_private/wifi.h"   /* esp_wifi_internal_tx */
#include "driver/gpio.h"        /* DHT11 one-wire 电平读取 */
#include "rom/ets_sys.h"        /* ets_delay_us 微秒延时 */

/* ====== 配置（用户可修改） ====== */
#define HTTP_SSID            "REDMI"            /* 目标热点 SSID */
#define HTTP_PASSWORD        "CHANGE_ME"         /* 目标热点密码 */
#define HTTP_SERVER_IP       0x2F63D7CCu        /* 47.99.215.204 */
/* /HTTP 监听端口——云端 DataSet_HTTP.php 以
   PHP 内置服务器监听 23333（php -S 0.0.0.0:23333 DataSet_HTTP.php） */
#define HTTP_SERVER_PORT     23333              /* 服务器端口 */
/* HTTP 请求路径——与云端 DataSet_HTTP.php 一致（解析
   JSON 的 data 数组，解析见 README_14） */
#define HTTP_URLPATH         "/DataSet_HTTP.php" /* 请求路径 */
/* HTTP 客户端标识（Host 头；User-Agent 亦保留） */
#define HTTP_HOST            "47.99.215.204"
#define HTTP_USER_AGENT      "esp32c6-http"
/* DHT11 温湿度（one-wire）——DATA 线接 GPIO8（按实际接线修改），
   外接 10K 上拉到 3.3V */
#define DHT11_PIN            8
#define DHT11_RETRY          3
/* DHT11 采集使能——1=正常采集；
   0=跳过采集，直接发送测试数据 "30,50"（验证 HTTP 全链路）。
   先关闭 DHT11，用测试数据发送 */
#define HTTP_DHT11_ENABLED   0
/* 数据发送周期（毫秒）——用户要求 5 秒一次 */
#define PUBLISH_PERIOD_MS    5000
/* 0x0A0A0001 = 10.10.0.1，仅适用于
   "板 A AP（TDY_C6_WiFi）"测试网段；连外部真实路由器时该地址不存在——
   DHCP 失败后 ARP 该地址必然无应答。外部网络请改为实际网关；
   置 0 = DHCP 失败即停止。 */
#define HTTP_FALLBACK_GW_IP  0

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
static uint32_t s_server_ip = HTTP_SERVER_IP;
static uint16_t s_local_port = 0x9C40; /* 本地端口 40000 */

/* 接收事件标志（sta_netif_rx 置位，主流程轮询） */
static volatile uint8_t s_dhcp_offer = 0;   /* 收到 OFFER */
static volatile uint8_t s_dhcp_ack   = 0;   /* 收到 ACK */
static volatile uint8_t s_arp_reply  = 0;   /* 收到 ARP 应答 */
static volatile uint8_t s_tcp_synack = 0;   /* 收到 SYN-ACK */
static volatile uint8_t s_tcp_ack    = 0;   /* 收到 TCP ACK（数据确认） */
static volatile uint8_t s_http_resp  = 0;   /* 收到 HTTP 响应 */
static volatile int     s_http_status = 0;  /* HTTP 状态码（无/解析失败=0） */
/* 保留响应状态行片段用于打印
   （"HTTP/1.1 200 OK" 等，最多 63 字节） */
static char s_http_resp_line[64];
static uint32_t s_offer_yiaddr = 0;
/* DHCP server identifier（option 54）——REQUEST
   必须原样回填 OFFER 的 server id（RFC 2131），不能拿网关 IP 代替 */
static uint32_t s_dhcp_server_ip = 0;
static uint32_t s_server_seq = 0;           /* 服务器 TCP seq */
static uint32_t s_server_ack = 0;           /* 服务器确认号 */

/* 连接状态——每次连接只发一条数据后即关断 */
typedef enum {
    HTTP_STATE_DISCONNECTED = 0,    /* 未连接/待连接 */
    HTTP_STATE_CONNECTING,          /* TCP 进行中 */
    HTTP_STATE_CONNECTED,           /* TCP 已建立（待发请求） */
} http_state_t;
static http_state_t s_http_state = HTTP_STATE_DISCONNECTED;
static uint32_t s_my_seq = 0x10000000u;     /* 本地 TCP 发送序号 */
static uint32_t s_last_activity_ms = 0;     /* 最近收到服务器数据时刻（rt_tick） */
static uint32_t s_last_pub_ms = 0;          /* 最近发送数据时刻 */
static uint16_t s_connect_backoff_ms = 0;   /* 连接失败退避（1s→30s 封顶） */
static uint32_t s_next_connect_ms = 0;      /* 退避到期时刻（禁止提前建连） */
static uint8_t  s_pub_fails = 0;            /* 连续失败计数（>=2=断连重引导） */
static uint8_t  s_connect_fails = 0;        /* 连续连接失败计数（>=2 重引导） */
static volatile uint8_t s_need_bootstrap = 0;  /* 置位后从 DHCP 阶段重跑网络流程 */
static uint8_t s_bootstrap_fails = 0;          /* 重引导失败计数（>=3 则重连 WiFi） */
static uint32_t s_rx_ack_pending = 0;       /* 待发 TCP 累积 ACK（收到服务器数据后置位） */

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

/* ====== 传感器采集（RP-C18.3 压力 ADC → DHT11 温湿度；
   采集部分整体替换为 applications/DHT11 已验证实现——
   多窗口采集 + 通用帧重构 + 严格校验和选帧） ====== */
/* DHT11 one-wire 时序：主机拉低 >18ms 起始 → DHT 应答（本传感器实测
   应答段仅 80us 低电平、无标准 80us 高应答，"应答高"实际等待到的是真实
   第 1 位数据高电平 → 帧头缺 1 位）；数据 40 bit（每 bit 起始低 50us；
   高电平 <40us=0、>=40us=1），帧末为 ~110-140us 长低电平结束标记。
   DATA 线需 10K 上拉到 3.3V（代码已加 45K 内部上拉兜底）。 */

/* ets_delay_us(1) 单次调用量子实测 ~190us（失败等待 100 次
   实测 ~19ms），28/70us 位宽完全无法采样（第一版 0,0 即由此造成）；C6 无
   cycle CSR（csrr 0xc00 非法指令 panic）、rt_hw_us_delay 仅 weak 空实现、
   esp_timer 未链接——改为【纯忙等迭代 + rt_tick 运行时校准】：启动时用
   100ms 忙等窗口测"每 us 迭代数"（自适应 CPU 频率），wait_level/位宽测量
   全部按迭代计数（粒度 ~100ns）；ets_delay_us 仅保留 20ms 起始等粗延时。 */
#define DHT11_BIT_1_US        40        /* 位 1 阈值：高电平 >=40us */

static uint32_t s_loops_per_us = 0;     /* 校准值：忙等循环每 us 迭代数 */

/* 窗口数据（通用帧重构选帧用） */
#define DHT11_WINDOWS        42
static uint32_t s_win_hi[DHT11_WINDOWS];
static uint8_t  s_win_idle[DHT11_WINDOWS];   /* 1=高电平未在 max_hi 内落低 */

static void dht11_calibrate(void)
{
    volatile uint32_t c = 0;
    uint32_t t0 = rt_tick_get();
    uint32_t deadline = t0 + (100 * RT_TICK_PER_SECOND) / 1000;   /* 100ms */
    /* 校准循环必须与 wait/测量循环【同构】——内层只做
       gpio 轮询+计数；rt_tick_get() 每 1000 次迭代才查一次（do-while 条件
       每轮执行一次仍会把校准值压成 ~1-3 loops/us），且严禁放在内层 */
    uint32_t tic = 0;
    do
    {
        for (int i = 0; i < 1000; i++)
        {
            (void)gpio_get_level((gpio_num_t)DHT11_PIN);
            c++;
        }
        tic = rt_tick_get();
    } while (tic < deadline);
    uint32_t elapsed_ms = rt_tick_get() - t0;
    s_loops_per_us = (elapsed_ms != 0) ? (uint32_t)(c / (elapsed_ms * 1000)) : 1;
    if (s_loops_per_us == 0)
    {
        s_loops_per_us = 1;
    }
    /* 校准值打印移除 */
}

static void dht11_delay_us(uint32_t us)
{
    ets_delay_us(us);                   /* 仅用于粗延时（20ms 起始/重试间隔） */
}

/* 忙等指定电平；超时us按校准迭代数计 */
static int dht11_wait_level(uint32_t level, uint32_t timeout_us)
{
    uint32_t n = timeout_us * s_loops_per_us;
    while ((uint32_t)gpio_get_level((gpio_num_t)DHT11_PIN) != level)
    {
        if (n-- == 0)
        {
            return -1;
        }
    }
    return 0;
}

/* 窗口采集 + 通用帧重构 + 严格校验和选帧（自 applications/DHT11 移植，
   与 mqtt 版完全一致；失败阶段打印定位信息） */
static int dht11_read(int *temp, int *humi)
{
    rt_pin_mode(DHT11_PIN, PIN_MODE_OUTPUT);
    rt_pin_write(DHT11_PIN, PIN_LOW);
    dht11_delay_us(20000);            /* 起始：拉低 >18ms */
    rt_pin_write(DHT11_PIN, PIN_HIGH);
    dht11_delay_us(20);
    rt_pin_mode(DHT11_PIN, PIN_MODE_INPUT);
    /* 兜底：使能内部上拉（约 45K）——drv_gpio 的 PIN_MODE_INPUT 分支
       pull_up_en=0，不会自动开上拉 */
    gpio_set_pull_mode((gpio_num_t)DHT11_PIN, GPIO_PULLUP_ONLY);

    if (dht11_wait_level(0, 150) != 0)    /* DHT 应答低（release 后 ~20-40us 出现） */
    {
        rt_kprintf("[HTTP] DHT11 fail: resp-low - check wiring/power/10K pull-up\r\n");
        return -1;
    }
    if (dht11_wait_level(1, 150) != 0)    /* 应答高电平 */
    {
        rt_kprintf("[HTTP] DHT11 fail: resp-high\r\n");
        return -1;
    }
    uint32_t th = DHT11_BIT_1_US * s_loops_per_us;
    uint32_t max_hi = 110 * s_loops_per_us;
    /* 采集最多 DHT11_WINDOWS 个窗口（每窗口：bit 起始低电平 → 上升沿 →
       高电平宽度或空闲标记）——不再固定 40 位即解码 */
    int n = 0;
    for (n = 0; n < DHT11_WINDOWS; n++)
    {
        if (dht11_wait_level(0, 100) != 0)  /* bit 起始低电平；无 → 传输结束 */
        {
            break;
        }
        if (dht11_wait_level(1, 100) != 0)  /* 上升沿 */
        {
            break;
        }
        uint32_t hi = 0;
        int idle = 1;
        while ((uint32_t)gpio_get_level((gpio_num_t)DHT11_PIN) == 1)
        {
            if (++hi > max_hi)
            {
                idle = 1;
                break;
            }
            idle = 0;
        }
        s_win_hi[n] = hi;
        s_win_idle[n] = (uint8_t)idle;
        if (idle)
        {
            break;                          /* 帧结束后的空闲高电平，无后续窗口 */
        }
    }
    /* 通用帧重构：实测 n 个窗口是 40 位帧的连续片段，缺口在帧头或帧尾。
       帧 = [丢失头部 o 窗口后] + 帧头补 pad_low 位 + 实测位 +
       帧尾补 pad_high 位；补位值 0/1 枚举（各 ≤2 位），严格校验和
       （sum==b4，标准 DHT11 定义）唯一选帧 */
    uint8_t bits[5] = {0};
    uint32_t ones = 0;
    uint32_t o_used = 99;
    int found = 0;
    int wv[DHT11_WINDOWS];
    for (int i = 0; i < n; i++)
    {
        wv[i] = s_win_idle[i] ? 1 : (s_win_hi[i] >= th ? 1 : 0);
    }
    for (uint32_t o = 0; o <= 2 && o < (uint32_t)n && !found; o++)
    {
        int len = n - (int)o;
        for (int pad_low = 0; pad_low <= 2 && pad_low <= 40 - len; pad_low++)
        {
            int pad_high = 40 - len - pad_low;
            if (pad_high > 2)
            {
                continue;
            }
            for (int lv = 0; lv < (1 << pad_low); lv++)
            {
                for (int hv = 0; hv < (1 << pad_high); hv++)
                {
                    uint8_t cand[5] = {0};
                    uint32_t c_ones = 0;
                    int k = 0;
                    for (int p = 0; p < pad_low; p++, k++)   /* 帧头补位 */
                    {
                        if ((lv >> (pad_low - 1 - p)) & 1)
                        {
                            cand[k / 8] |= (uint8_t)(1 << (7 - (k & 7)));
                            c_ones++;
                        }
                    }
                    for (int i = 0; i < len; i++, k++)        /* 实测窗口 */
                    {
                        if (wv[o + i])
                        {
                            cand[k / 8] |= (uint8_t)(1 << (7 - (k & 7)));
                            c_ones++;
                        }
                    }
                    for (int p = 0; p < pad_high; p++, k++)   /* 帧尾补位 */
                    {
                        if ((hv >> (pad_high - 1 - p)) & 1)
                        {
                            cand[k / 8] |= (uint8_t)(1 << (7 - (k & 7)));
                            c_ones++;
                        }
                    }
                    uint8_t sum = (uint8_t)(cand[0] + cand[1] + cand[2] + cand[3]);
                    if (sum == cand[4])                       /* 严格校验和 */
                    {
                        for (int i = 0; i < 5; i++)
                        {
                            bits[i] = cand[i];
                        }
                        ones = c_ones;
                        o_used = o;
                        found = 1;
                        break;
                    }
                }
                if (found)
                {
                    break;
                }
            }
            if (found)
            {
                break;
            }
        }
    }
    if (!found)
    {
        rt_kprintf("[HTTP] DHT11 fail: no aligned frame passes strict checksum "
                   "(windows=%d)\r\n", n);
        return -1;
    }
    if (bits[0] == 0)                     /* 湿度 0 判为无效（未接/总线抖动特征） */
    {
        rt_kprintf("[HTTP] DHT11 fail: zero data raw=%02x %02x %02x %02x %02x "
                   "ones=%u loops/us=%u\r\n",
                   bits[0], bits[1], bits[2], bits[3], bits[4],
                   ones, s_loops_per_us);
        return -1;
    }
    *humi = bits[0] / 2;
    *temp = bits[2] / 2;
    return 0;
}

/* 采样封装：3 次重试（定时器中断可能打坏个别 bit，校验和兜底）。
   重试间隔 500us → 1000ms——DHT11 两次采样间隔须 >=1s，
   快速重试会使传感器进入沉默期 */
static int dht11_sample(int *temp, int *humi)
{
    for (int i = 0; i < DHT11_RETRY; i++)
    {
        if (dht11_read(temp, humi) == 0)
        {
            return 0;
        }
        rt_thread_mdelay(1000);
    }
    return -1;
}

/* ====== 发送封装：STA 接口发送以太网帧 ====== */
static void sta_send(const uint8_t *frame, uint16_t len)
{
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
    /* UDP checksum 补全（原 0——部分路由器丢弃）——先置 0 再计算写入 */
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
    wr16(tcp + 2, HTTP_SERVER_PORT);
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

/* ====== HTTP 请求构造（参照 ESP8266 HTTPClient 例程） ======
   一次连接一条数据：POST {path} HTTP/1.1 + Content-Type: application/json
   + Content-Length + JSON body {"data":[payload]} + Connection: close。
   payload 形如 "temp,hum"（如 "27,59"）；16 路传感器数组场景按需把
   数值扩充进 data 数组即可（ESP8266 参考程序为 16 元素）。 */
static int http_build_post(uint8_t *buf, const char *payload)
{
    char body[64];
    int blen = rt_snprintf(body, sizeof(body), "{\"data\":[%s]}", payload);
    return rt_snprintf((char *)buf, 256,
                       "POST %s HTTP/1.1\r\n"
                       "Host: %s\r\n"
                       "User-Agent: %s\r\n"
                       "Content-Type: application/json\r\n"
                       "Content-Length: %d\r\n"
                       "Connection: close\r\n"
                       "\r\n"
                       "%s",
                       HTTP_URLPATH, HTTP_HOST, HTTP_USER_AGENT, blen, body);
}

/* ====== 接收处理（drv_wifi.c wifi_sta_receive 弱符号调用） ====== */
void sta_netif_rx(void *buffer, uint16_t len)
{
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
    /* 不按 dst IP 过滤（单播/广播都收），按【源端口
       sport==67】识别 DHCP 服务器报文 */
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
        if (rd16(tcp + 0) == HTTP_SERVER_PORT && rd16(tcp + 2) == s_local_port)
        {
            /* flags 直接读 tcp[13] */
            uint8_t fl = tcp[13];
            uint32_t seq = rd32(tcp + 4);
            uint32_t ack = rd32(tcp + 8);
            int hlen = (tcp[12] >> 4) * 4;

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
                    /* HTTP 响应识别——以 "HTTP/" 开头即视为
                       有效响应，解析状态码（"HTTP/1.1 200 ..." 第 9-11 字节）
                       并保留状态行片段（参考 ESP8266 例程打印响应文本） */
                    if (dlen >= 12 && data[0] == 'H' && data[1] == 'T' &&
                        data[2] == 'T' && data[3] == 'P' && data[4] == '/')
                    {
                        s_http_status = (data[9] - '0') * 100 +
                                        (data[10] - '0') * 10 + (data[11] - '0');
                        int line_len = (dlen < 63) ? dlen : 63;
                        memcpy(s_http_resp_line, data, (size_t)line_len);
                        s_http_resp_line[line_len] = 0;
                        for (int i = 0; i < line_len && s_http_resp_line[i]; i++)
                        {
                            if (s_http_resp_line[i] == '\r' || s_http_resp_line[i] == '\n')
                            {
                                s_http_resp_line[i] = 0;   /* 只保留状态行 */
                                break;
                            }
                        }
                        s_http_resp = 1;
                    }
                    /* 任何带 ACK 的包（含 PSH+ACK 数据包）都表示
                       对方已收到我们的数据——统一置位 s_tcp_ack */
                    s_tcp_ack = 1;
                    /* 收到服务器数据 → 记录待回累积 ACK（主循环
                       发送；同时单调推进 s_server_seq，使后续帧确认号正确）
                       PSH+ACK+FIN 合并帧
                       的序号消耗 = dlen + 1（FIN 占 1 字节）——原实现只按
                       dlen 推进，服务器端 FIN 永远接不到确认（抓包可见
                       [FP.] seq 206 每秒重传 ×8/连接） */
                    {
                        uint32_t endh = seq + (uint32_t)dlen;
                        if ((fl & 0x01) != 0)
                        {
                            endh += 1;              /* FIN 消耗一个序号 */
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
                       序号）——原实现不回 FIN 确认，服务器端持续重传 FIN */
                    if ((fl & 0x01) != 0)
                    {
                        s_rx_ack_pending = seq + 1;
                    }
                }
            }
        }
    }
}

/* ====== STA 事件回调 ====== */
static void sta_connected_handler(int event, struct rt_wlan_buff *buff, void *parameter)
{
    rt_kprintf("[WIFI] STA CONNECTED to \"%s\" !\r\n", HTTP_SSID);
}
static void sta_connect_fail_handler(int event, struct rt_wlan_buff *buff, void *parameter)
{
    rt_kprintf("[WIFI] STA CONNECT FAILED (ssid \"%s\") !\r\n", HTTP_SSID);
}
static void sta_disconnected_handler(int event, struct rt_wlan_buff *buff, void *parameter)
{
    rt_kprintf("[WIFI] STA DISCONNECTED !\r\n");
}

/* ====== 辅助：查找 WiFi 设备 ====== */
static rt_device_t wifi_find_device(const char *dev_name)
{
    rt_device_t wlan_dev = RT_NULL;
    int retry = 0;

    while (retry < 10)
    {
        wlan_dev = rt_device_find(dev_name);
        if (wlan_dev != RT_NULL)
        {
            rt_kprintf("Found WLAN device: %s\n", wlan_dev->parent.name);
            break;
        }
        retry++;
        rt_thread_mdelay(500);
    }
    return wlan_dev;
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
 * 帧级 HTTP 客户端模块——TCP 重传、连接状态机
 * ================================================================ */

/* TCP 发送并等待确认（flag 由 sta_netif_rx 置位），超时重传。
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

/* TCP 三次握手（SYN→SYN-ACK→ACK），失败返回 -1。
   2s→8s 等待 + ARP 广播刷新——18:39 诊断证据：服务器
   SYN-ACK 实际【到达】但被缓存数秒（RESPONSE 在重引导的 DHCP 广播投递后才
   出现，日志 m=0 行）——AP 的 802.11 省电缓存只在该 STA 有【上行广播】
   时才投递积压的下行单播。等待期间周期发 ARP 广播主动刷新，配合服务器
   SYN-ACK 的 1s/3s/6s 重传，8s 内即可收到 */
static int http_tcp_connect(void)
{
    uint8_t f[64];
    int total;

    s_tcp_synack = 0;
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

/* 建立连接（仅 TCP 三次握手），成功返回 0 */
static int http_establish(void)
{
    if (http_tcp_connect() != 0)
    {
        return -1;
    }
    rt_kprintf("[HTTP] TCP connected to %u.%u.%u.%u:%u\r\n",
               (unsigned)((s_server_ip >> 24) & 0xFF),
               (unsigned)((s_server_ip >> 16) & 0xFF),
               (unsigned)((s_server_ip >> 8) & 0xFF),
               (unsigned)(s_server_ip & 0xFF),
               HTTP_SERVER_PORT);
    s_last_activity_ms = rt_tick_get();
    return 0;
}

/* 发送一条 HTTP POST（等服务器响应；重传 5 次同序号），成功返回 0。
   判定：收到 HTTP 响应（s_http_resp，状态码>0）——与 ESP8266 例程
   HTTPClient 的 httpResponseCode > 0 语义一致 */
static int http_send_data(const char *payload)
{
    uint8_t req[256];
    int rlen = http_build_post(req, payload);

    s_tcp_ack = 0;
    s_http_resp = 0;
    s_http_status = 0;
    s_http_resp_line[0] = 0;
    if (tcp_send_wait(0x18, req, rlen, &s_http_resp, 3000, 5) != 0)
    {
        return -1;
    }
    return 0;
}

/* 主动关闭连接：发 FIN（服务器侧 HTTP/1.1 Connection: close 场景
   会在响应后回 FIN；本机先发 FIN 亦可，服务器回 FIN 由 RX 分支确认） */
static void http_close_conn(void)
{
    uint8_t f[54];
    sta_send(f, (uint16_t)build_tcp_frame(
                f, 0x11, s_my_seq, s_server_seq, NULL, 0));
    s_my_seq += 1;                       /* FIN 消耗一个序号 */
}

/* ====== 主流程 ====== */
/* 复位全部网络/TCP 状态（重引导前调用）；s_local_port 换新避免
   服务器侧旧连接 4 元组残留 */
static void http_reset_net_state(void)
{
    s_our_ip = 0; s_gw_ip = 0;
    memset(s_gw_mac, 0, sizeof(s_gw_mac));
    s_offer_yiaddr = 0; s_dhcp_server_ip = 0;
    s_dhcp_offer = 0; s_dhcp_ack = 0; s_arp_reply = 0;
    s_tcp_synack = 0; s_tcp_ack = 0; s_http_resp = 0; s_http_status = 0;
    s_server_seq = 0; s_server_ack = 0;
    s_http_state = HTTP_STATE_DISCONNECTED;
    s_rx_ack_pending = 0;
    s_pub_fails = 0;
    s_connect_fails = 0;
    s_connect_backoff_ms = 0;
    s_next_connect_ms = 0;
    s_my_seq += 0x10000;                 /* 会话序号前进 */
    s_local_port += 0x100;
    s_last_activity_ms = 0;
    s_last_pub_ms = 0;                   /* 数据周期从头算（立即出数据） */
}

/* DHCP（DISCOVER→OFFER→REQUEST→ACK，最多 5 轮）→ 网关兜底 → ARP 解析网关
   MAC。成功返回 0；失败返回 -1（调用方决定停止或重试——重引导路径重试） */
static int http_bootstrap(void)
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
        rt_kprintf("[HTTP] DHCP ACK ip=%u.%u.%u.%u\r\n",
                   (unsigned)((s_our_ip >> 24) & 0xFF),
                   (unsigned)((s_our_ip >> 16) & 0xFF),
                   (unsigned)((s_our_ip >> 8) & 0xFF),
                   (unsigned)(s_our_ip & 0xFF));
    }
    if (s_our_ip == 0)
    {
        if (HTTP_FALLBACK_GW_IP == 0)
        {
            rt_kprintf("[HTTP] DHCP failed, no fallback gw\r\n");
            return -1;
        }
        rt_kprintf("[HTTP] DHCP failed, use fallback ip/gw\r\n");
        s_our_ip = 0x0A0A0065u;                    /* 10.10.0.101 兜底 */
    }
    if (s_gw_ip == 0)
    {
        if (HTTP_FALLBACK_GW_IP == 0)
        {
            rt_kprintf("[HTTP] no gateway resolved\r\n");
            return -1;
        }
        s_gw_ip = HTTP_FALLBACK_GW_IP;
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
        rt_kprintf("[HTTP] ARP gw failed\r\n");
        return -1;
    }
    return 0;
}

int main(void)
{
    rt_device_t wlan_dev;

    rt_kprintf("Initializing WiFi hardware...\n");
    rt_kprintf("Hello World! Starting HTTP upload (DHT11 temp/humidity)...\n");

    /* 1. 查找 WiFi 设备 + 本机 MAC */
    wlan_dev = wifi_find_device(RT_WLAN_DEVICE_STA_NAME);
    if (wlan_dev == RT_NULL)
    {
        rt_kprintf("Error: WLAN device not found!\n");
        while (1) { rt_thread_mdelay(1000); }
    }

    /* 2. 设置 Station 模式 + 注册回调 */
    rt_thread_mdelay(1000);
    rt_kprintf("Setting mode STATION for device: %s\n", wlan_dev->parent.name);
    rt_wlan_set_mode(wlan_dev->parent.name, RT_WLAN_STATION);
    /* 关闭 STA WiFi 省电——IDF 默认 WIFI_PS_MIN_MODEM
       （modem-sleep）会致下行丢失；WIFI_PS_NONE 保证下行一直可达 */
    esp_err_t pserr = esp_wifi_set_ps(WIFI_PS_NONE);
    if (pserr != ESP_OK)
    {
        rt_kprintf("[WIFI] esp_wifi_set_ps failed: 0x%x\r\n", (unsigned)pserr);
    }
    else
    {
        rt_kprintf("[WIFI] power save disabled (WIFI_PS_NONE)\r\n");
    }
    rt_wlan_register_event_handler(RT_WLAN_EVT_STA_CONNECTED, sta_connected_handler, RT_NULL);
    rt_wlan_register_event_handler(RT_WLAN_EVT_STA_CONNECTED_FAIL, sta_connect_fail_handler, RT_NULL);
    rt_wlan_register_event_handler(RT_WLAN_EVT_STA_DISCONNECTED, sta_disconnected_handler, RT_NULL);

    /* 3. 连接热点（失败重试 5 次，仍失败则停止） */
    rt_kprintf("[WIFI] Connecting to \"%s\" ...\r\n", HTTP_SSID);
    rt_err_t cerr = rt_wlan_connect(HTTP_SSID, HTTP_PASSWORD);
    if (cerr != RT_EOK)
    {
        rt_kprintf("[WIFI] rt_wlan_connect failed! error: %d, retry...\r\n", (int)cerr);
        for (int w = 0; w < 5 && cerr != RT_EOK; w++)
        {
            rt_thread_mdelay(3000);
            cerr = rt_wlan_connect(HTTP_SSID, HTTP_PASSWORD);
            rt_kprintf("[WIFI] retry %d -> %d\r\n", w + 1, (int)cerr);
        }
        if (cerr != RT_EOK)
        {
            rt_kprintf("[WIFI] connect failed, stop\r\n");
            while (1) { rt_thread_mdelay(1000); }
        }
    }

    /* 4. DHCP + ARP 引导 */
    if (http_bootstrap() != 0)
    {
        rt_kprintf("[HTTP] bootstrap failed, stop\r\n");
        while (1) { rt_thread_mdelay(1000); }
    }

    /* 初始本地端口随启动时刻变化——复位后端口回到
       初始值会复用服务器遗留连接的 4 元组 */
    s_local_port = (uint16_t)(0x4000 + ((uint16_t)rt_tick_get() & 0x2FFF));
    dht11_calibrate();                  /* DHT11 忙等校准（启动时一次） */
    rt_kprintf("[HTTP] HTTP engine start\r\n");
    while (1)
    {
        /* 重引导门：连续 2 次发送失败（STA TX 停摆）后置位——从 DHCP
           获取 IP 开始重跑网络流程（保留 WiFi 关联；连续 3 次引导失败
           自动重连 WiFi 再试） */
        if (s_need_bootstrap)
        {
            rt_kprintf("[HTTP] re-bootstrap: reset net state, DHCP->ARP flow\r\n");
            http_reset_net_state();
            if (http_bootstrap() != 0)
            {
                s_bootstrap_fails++;
                if (s_bootstrap_fails >= 3)
                {
                    rt_kprintf("[HTTP] bootstrap fail %u, reconnect WiFi and retry\r\n",
                               (unsigned)s_bootstrap_fails);
                    rt_wlan_disconnect();
                    rt_thread_mdelay(1000);
                    rt_wlan_connect(HTTP_SSID, HTTP_PASSWORD);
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
            rt_kprintf("[HTTP] re-bootstrap OK, resume publishing\r\n");
        }

        /* ① 每周期(5s)生成数据（DHT11 采集或诊断模式固定 30,50）——
           采集到数据才是连接/发送的触发条件 */
        char payload[32] = {0};
        int have_data = 0;

        if ((rt_tick_get() - s_last_pub_ms) >= PUBLISH_PERIOD_MS)
        {
#if HTTP_DHT11_ENABLED
            int temp = 0, humi = 0;
            if (dht11_sample(&temp, &humi) == 0)
            {
                rt_kprintf("[HTTP] DHT11 ok: temp=%d humi=%d%%\r\n", temp, humi);
                /* DHT11 规格为湿度 20-90%、温度 0-50℃，超出即提示
                   （裸值原样上传，不缩放） */
                if (humi < 20 || humi > 90 || temp < 0 || temp > 50)
                {
                    rt_kprintf("[HTTP] DHT11 WARN: out of spec (20-90%%, 0-50C) "
                               "h=%d%% t=%dC\r\n", humi, temp);
                }
                rt_snprintf(payload, sizeof(payload), "%d,%d", temp, humi);
                have_data = 1;
            }
            else
            {
                rt_kprintf("[HTTP] DHT11 read fail\r\n");
            }
#else
            rt_snprintf(payload, sizeof(payload), "%d,%d", 30, 50);
            have_data = 1;
#endif
            s_last_pub_ms = rt_tick_get();
        }

        /* ② 有数据且空闲 → 建立连接（单次尝试；失败按指数退避，
           避免"1 秒 1 连"把 CC/防火墙计数器打爆） */
        if (have_data && s_http_state == HTTP_STATE_DISCONNECTED)
        {
            if ((int32_t)(rt_tick_get() - s_next_connect_ms) >= 0)
            {
                s_local_port += 0x100;
                s_my_seq += 0x100;
                rt_kprintf("[HTTP] data ready, connecting (port %u)...\r\n",
                           (unsigned)s_local_port);
                if (http_establish() == 0)
                {
                    s_http_state = HTTP_STATE_CONNECTED;
                    s_connect_backoff_ms = 0;
                    s_connect_fails = 0;
                }
                else
                {
                    /* 16:40 实机日志——每次
                       关联后约 2 条成功连接，第 3 条起 SYN 无响应（与 MQTT
                       轮次同款的 STA TX 停摆，只是发生在 connect 阶段）；
                       仅退避会卡死在 1s→32s 无限循环。连续 2 次连接失败
                       → 置位重引导（DHCP→ARP），恢复节奏与 MQTT 版一致 */
                    s_connect_fails++;
                    s_connect_backoff_ms = (s_connect_backoff_ms == 0) ? 1000
                                          : ((s_connect_backoff_ms >= 30000) ? 30000
                                             : (uint16_t)(s_connect_backoff_ms * 2));
                    s_next_connect_ms = rt_tick_get() + s_connect_backoff_ms;
                    if (s_connect_fails >= 2)
                    {
                        rt_kprintf("[HTTP] STA TX stall (connect fail), disconnect & re-bootstrap\r\n");
                        s_connect_fails = 0;
                        s_http_state = HTTP_STATE_DISCONNECTED;
                        s_need_bootstrap = 1;
                        continue;
                    }
                    rt_kprintf("[HTTP] connect fail, backoff %u ms\r\n",
                               (unsigned)s_connect_backoff_ms);
                    s_http_state = HTTP_STATE_DISCONNECTED;
                    continue;
                }
            }
        }

        /* ③ 已连接且有数据 → 发送【一条】GET，之后无论成败都关闭本连接
           （每次连接只发一条数据，5s 后下一条数据新连接） */
        if (have_data && s_http_state == HTTP_STATE_CONNECTED)
        {
            int pres = http_send_data(payload);
            http_close_conn();
            s_http_state = HTTP_STATE_DISCONNECTED;
            s_next_connect_ms = 0;
            if (pres != 0)
            {
                /* 用户要求（）：连续 2 次无确认 → 置位重引导——
                   从【DHCP 获取 IP】开始重新走连接流程 */
                s_pub_fails++;
                if (s_pub_fails >= 2)
                {
                    rt_kprintf("[HTTP] STA TX stall (%u no-ACK), disconnect & re-bootstrap\r\n",
                               (unsigned)s_pub_fails);
                    s_pub_fails = 0;
                    s_need_bootstrap = 1;
                    continue;
                }
                rt_kprintf("[HTTP] request no-ACK(%u) (data likely lost)\r\n",
                           (unsigned)s_pub_fails);
            }
            else
            {
                s_pub_fails = 0;
                rt_kprintf("[HTTP] sent POST %s data=%s resp=%d \"%s\"\r\n",
                           HTTP_URLPATH, payload, (int)s_http_status,
                           s_http_resp_line);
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
