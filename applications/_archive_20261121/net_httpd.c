/*****************************************************************************
 *  帧级 HTTP 配网服务器 —— 实现文件
 *
 *  从参考例程 wifi_next_main.c 中抽出, 改动:
 *    1. AP 的 MAC 和"登记完成"回调改成由 httpd_init() 注入, 不再写死全局变量;
 *    2. 去掉逐帧调试打印(原版每收一帧打一行, 串口会刷屏), 只保留关键事件;
 *    3. 网段常量统一走 wifi_cfg.h。
 *
 *  单连接状态机:
 *    LISTEN --SYN--> ESTABLISHED --PSH+ACK--> 解析请求
 *                                     └--FIN--> 回 ACK 后回到 LISTEN
 *
 *  为什么请求要"流式缓冲":
 *    浏览器把 POST 头和 body 拆成多个 TCP 段是常态, 而且 Wi-Fi 下还可能丢段重传。
 *    所以不假设"一帧就是完整请求", 而是按到达顺序追加到缓冲里, 每次尝试解析,
 *    找到 ssid= 就算成功 —— 对拆帧/乱序都鲁棒。
 *****************************************************************************/
#include <rtthread.h>
#include <string.h>

#include "esp_wifi.h"
#include "esp_private/wifi.h"

#include "wifi_cfg.h"
#include "net_httpd.h"

/* ======================= 帧级工具 ======================= */
static rt_uint16_t rd16(const rt_uint8_t *p) { return (rt_uint16_t)((p[0] << 8) | p[1]); }

static rt_uint32_t rd32(const rt_uint8_t *p)
{
    return ((rt_uint32_t)p[0] << 24) | ((rt_uint32_t)p[1] << 16) |
           ((rt_uint32_t)p[2] << 8)  | (rt_uint32_t)p[3];
}

static void wr16(rt_uint8_t *p, rt_uint16_t v) { p[0] = (rt_uint8_t)(v >> 8); p[1] = (rt_uint8_t)v; }

static void wr32(rt_uint8_t *p, rt_uint32_t v)
{
    p[0] = (rt_uint8_t)(v >> 24); p[1] = (rt_uint8_t)(v >> 16);
    p[2] = (rt_uint8_t)(v >> 8);  p[3] = (rt_uint8_t)v;
}

static rt_uint16_t ip_checksum(const rt_uint8_t *data, int len)
{
    rt_uint32_t sum = 0;
    int i;

    for (i = 0; i + 1 < len; i += 2)
    {
        sum += (rt_uint16_t)((data[i] << 8) | data[i + 1]);
    }
    if (len & 1)
    {
        sum += (rt_uint16_t)(data[len - 1] << 8);
    }
    while (sum >> 16)
    {
        sum = (sum & 0xFFFF) + (sum >> 16);
    }
    return (rt_uint16_t)~sum;
}

/* TCP 校验和: 伪首部(源/目的 IP + 协议号 + 长度) + TCP 段 */
static rt_uint16_t tcp_checksum(const rt_uint8_t *ip, const rt_uint8_t *tcp, int tcp_len)
{
    rt_uint32_t sum = 0;
    int i;

    sum += rd16(ip + 12); sum += rd16(ip + 14);
    sum += rd16(ip + 16); sum += rd16(ip + 18);
    sum += 6;
    sum += (rt_uint32_t)tcp_len;

    for (i = 0; i + 1 < tcp_len; i += 2)
    {
        sum += (rt_uint16_t)((tcp[i] << 8) | tcp[i + 1]);
    }
    if (tcp_len & 1)
    {
        sum += (rt_uint16_t)(tcp[tcp_len - 1] << 8);
    }
    while (sum >> 16)
    {
        sum = (sum & 0xFFFF) + (sum >> 16);
    }
    return (rt_uint16_t)~sum;
}

/* ======================= 连接状态 ======================= */
typedef enum
{
    HTTP_LISTEN = 0,
    HTTP_ESTABLISHED,
} http_stage_t;

#define HTTP_SRV_SEQ_NUM    0x40000000u     /* 服务器 TCP 初始序号 */
#define POST_BUF_MAX        384

static http_stage_t  s_stage = HTTP_LISTEN;
static rt_uint8_t    s_ap_mac[6];
static rt_uint8_t    s_cli_mac[6];
static rt_uint32_t   s_cli_ip;
static rt_uint16_t   s_cli_port;
static rt_uint32_t   s_cli_seq;
static rt_uint32_t   s_srv_seq;

static rt_uint8_t    s_req_buf[POST_BUF_MAX];
static int           s_req_len;

static httpd_saved_cb_t s_cb;

/* ======================= 发送 ======================= */
static void http_tcp_send(rt_uint8_t flags, const rt_uint8_t *payload, int plen)
{
    rt_uint8_t f[1600];
    int tcp_len = 20 + plen;
    int total   = 14 + 20 + tcp_len;
    rt_uint8_t *ip;
    rt_uint8_t *tcp;

    rt_memcpy(f, s_cli_mac, 6);            /* DA = 客户端 */
    rt_memcpy(f + 6, s_ap_mac, 6);         /* SA = AP */
    wr16(f + 12, 0x0800);                  /* IPv4 */

    ip = f + 14;
    ip[0] = 0x45; ip[1] = 0;
    wr16(ip + 2, (rt_uint16_t)(20 + tcp_len));
    wr16(ip + 4, 0); wr16(ip + 6, 0x4000);
    ip[8] = 64; ip[9] = 6;                 /* TTL=64, TCP */
    wr16(ip + 10, 0);
    wr32(ip + 12, WIFI_AP_IP);
    wr32(ip + 16, s_cli_ip);
    wr16(ip + 10, ip_checksum(ip, 20));

    tcp = ip + 20;
    wr16(tcp + 0, WIFI_HTTP_PORT);
    wr16(tcp + 2, s_cli_port);
    wr32(tcp + 4, s_srv_seq);
    wr32(tcp + 8, s_cli_seq);
    tcp[12] = 0x50;
    tcp[13] = flags;
    wr16(tcp + 14, 0x2000);                /* 窗口 8192 */
    wr16(tcp + 16, 0); wr16(tcp + 18, 0);
    if (plen > 0)
    {
        rt_memcpy(tcp + 20, payload, (rt_size_t)plen);
    }
    wr16(tcp + 16, tcp_checksum(ip, tcp, tcp_len));

    (void)esp_wifi_internal_tx(WIFI_IF_AP, (void *)f, (rt_uint16_t)total);

    if (plen > 0)      s_srv_seq += (rt_uint32_t)plen;
    if (flags & 0x02)  s_srv_seq += 1;     /* SYN 消耗一个序号 */
}

static void http_reply(int code, const char *title, const char *body, int body_len)
{
    static rt_uint8_t buf[1600];
    char head[128];
    int  hlen;

    hlen = rt_snprintf(head, sizeof(head),
                       "HTTP/1.1 %d %s\r\n"
                       "Content-Type: text/html; charset=utf-8\r\n"
                       "Content-Length: %d\r\n"
                       "Connection: close\r\n\r\n",
                       code, title, body_len);
    if (hlen <= 0 || hlen + body_len >= (int)sizeof(buf))
    {
        return;
    }
    rt_memcpy(buf, head, (rt_size_t)hlen);
    rt_memcpy(buf + hlen, body, (rt_size_t)body_len);
    http_tcp_send(0x18, buf, hlen + body_len);   /* PSH+ACK */
}

/* ======================= 配网页面 ======================= */
static const char s_page_form[] =
    "<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
    "<title>C6 WiFi 配置向导</title></head>"
    "<body style=\"font-family:sans-serif;margin:40px\">"
    "<h3>WiFi 配置向导</h3>"
    "<p>请输入要连接的外部热点名称（SSID）与密码</p>"
    "<form method=\"post\" action=\"/\">"
    "<p>热点名称: <input name=\"ssid\" maxlength=\"32\"></p>"
    "<p>密码: <input name=\"password\" type=\"password\" maxlength=\"64\"></p>"
    "<p><button type=\"submit\">保存并连接</button></p>"
    "</form></body></html>";

/* URL 解码: %XX 还原成字节, '+' 还原成空格。
 * 不解码的话, 带空格或中文的 SSID 会以 %20 / %E4%B8%AD 的形式存进 NVS,
 * 之后拿它去连接必然失败。 */
static int url_decode(const char *src, char *dst, int dst_max)
{
    int n = 0;

    while (*src && n < dst_max - 1)
    {
        if (*src == '%' && src[1] && src[2])
        {
            int hi = (src[1] >= '0' && src[1] <= '9') ? src[1] - '0'
                   : (src[1] >= 'a' && src[1] <= 'f') ? src[1] - 'a' + 10
                   : (src[1] >= 'A' && src[1] <= 'F') ? src[1] - 'A' + 10 : 0;
            int lo = (src[2] >= '0' && src[2] <= '9') ? src[2] - '0'
                   : (src[2] >= 'a' && src[2] <= 'f') ? src[2] - 'a' + 10
                   : (src[2] >= 'A' && src[2] <= 'F') ? src[2] - 'A' + 10 : 0;
            dst[n++] = (char)((hi << 4) | lo);
            src += 3;
        }
        else if (*src == '+')
        {
            dst[n++] = ' ';
            src++;
        }
        else
        {
            dst[n++] = *src++;
        }
    }
    dst[n] = 0;
    return n;
}

/* 从缓冲里找 ssid= / password= 并回调; 成功返回 1 */
static int req_try_parse(void)
{
    char *bf = rt_strstr((char *)s_req_buf, "ssid=");
    char ssid[33];
    char pwd[65];
    const char *p, *e;
    int len;

    if (bf == RT_NULL)
    {
        return 0;
    }

    rt_memset(ssid, 0, sizeof(ssid));
    rt_memset(pwd, 0, sizeof(pwd));

    p   = bf + 5;
    e   = strchr(p, '&');
    len = (e != RT_NULL) ? (int)(e - p) : (int)rt_strlen(p);
    if (len > 32) len = 32;
    url_decode(p, ssid, len + 1);

    p = rt_strstr((char *)s_req_buf, "password=");
    if (p != RT_NULL)
    {
        p   = p + 9;
        e   = strchr(p, '&');
        len = (e != RT_NULL) ? (int)(e - p) : (int)rt_strlen(p);
        if (len > 64) len = 64;
        url_decode(p, pwd, len + 1);
    }

    if (ssid[0] == 0)
    {
        return 0;
    }

    rt_kprintf("[HTTPD] form: ssid=\"%s\" pwd_len=%d\r\n", ssid, (int)rt_strlen(pwd));
    if (s_cb != RT_NULL)
    {
        s_cb(ssid, pwd);
    }
    return 1;
}

static void http_process_request(const rt_uint8_t *data, int dlen)
{
    int cp;

    if (dlen < 1)
    {
        return;
    }

    /* 完整 GET 直接回表单页 */
    if (s_req_len == 0 && rt_memcmp(data, "GET ", 4) == 0 &&
        rt_strstr((const char *)data, " HTTP/1.") != RT_NULL)
    {
        http_reply(200, "OK", s_page_form, (int)rt_strlen(s_page_form));
        s_req_len = 0;
        return;
    }

    /* 其余一律进缓冲(可能是 POST 的头, 也可能是 body 的一个分片) */
    cp = dlen;
    if (s_req_len + cp >= POST_BUF_MAX)
    {
        s_req_len = 0;
        if (cp >= POST_BUF_MAX)
        {
            cp = POST_BUF_MAX - 1;
        }
    }
    rt_memcpy(s_req_buf + s_req_len, data, (rt_size_t)cp);
    s_req_len += cp;
    s_req_buf[s_req_len] = 0;

    if (req_try_parse())
    {
        http_reply(200, "OK", "{\"status\":\"saved\"}", 19);
        s_req_len = 0;
        return;
    }
    if (s_req_len >= POST_BUF_MAX - 1)
    {
        s_req_len = 0;      /* 缓冲满了还没解析出 ssid, 丢弃重来 */
    }
}

/* ======================= 帧入口(弱符号, 由 drv_wifi.c 调用) ======================= */
void ap_http_rx(void *buffer, rt_uint16_t len)
{
    const rt_uint8_t *f = (const rt_uint8_t *)buffer;
    const rt_uint8_t *ip;
    const rt_uint8_t *tcp;
    rt_uint32_t src, dst, seq;
    rt_uint16_t sport, dport;
    rt_uint8_t  fl;
    int hlen, dlen;

    if (len < 14 + 20)
    {
        return;
    }
    if (rd16(f + 12) != 0x0800)         /* 只看 IPv4 */
    {
        return;
    }

    ip = f + 14;
    if (ip[9] != 6)                     /* 只看 TCP */
    {
        return;
    }

    src = rd32(ip + 12);
    dst = rd32(ip + 16);
    if (dst != WIFI_AP_IP)              /* 只处理发给 10.10.0.1 的 */
    {
        return;
    }

    tcp   = ip + (ip[0] & 0x0F) * 4;
    sport = rd16(tcp + 0);
    dport = rd16(tcp + 2);
    if (dport != WIFI_HTTP_PORT)
    {
        return;
    }

    fl   = tcp[13];
    seq  = rd32(tcp + 4);
    hlen = (tcp[12] >> 4) * 4;
    dlen = (int)len - (int)((const rt_uint8_t *)(tcp + hlen) - f);
    if (dlen < 0)
    {
        dlen = 0;
    }

    /* --- SYN: 新连接 --- */
    if ((fl & 0x02) != 0 && (fl & 0x10) == 0)
    {
        rt_kprintf("[HTTPD] SYN from %u.%u.%u.%u:%u\r\n",
                   (unsigned)((src >> 24) & 0xFF), (unsigned)((src >> 16) & 0xFF),
                   (unsigned)((src >> 8) & 0xFF),  (unsigned)(src & 0xFF),
                   (unsigned)sport);
        rt_memcpy(s_cli_mac, f + 6, 6);
        s_cli_ip   = src;
        s_cli_port = sport;
        s_cli_seq  = seq + 1;
        s_srv_seq  = HTTP_SRV_SEQ_NUM;
        s_stage    = HTTP_ESTABLISHED;
        s_req_len  = 0;
        http_tcp_send(0x12, RT_NULL, 0);        /* SYN-ACK */
        return;
    }

    /* 不是当前连接的包, 丢弃 */
    if (s_stage == HTTP_LISTEN || sport != s_cli_port || src != s_cli_ip)
    {
        return;
    }

    if ((fl & 0x10) != 0 && (fl & 0x08) != 0)   /* ACK+PSH: 请求数据 */
    {
        s_cli_seq = seq + (rt_uint32_t)dlen;
        http_process_request(tcp + hlen, dlen);
    }
    else if ((fl & 0x10) != 0)                  /* 纯 ACK */
    {
        s_cli_seq = seq;
    }

    if ((fl & 0x01) != 0)                       /* FIN: 回 ACK 并复位 */
    {
        s_cli_seq = seq + (rt_uint32_t)dlen + 1;
        http_tcp_send(0x10, RT_NULL, 0);
        s_stage = HTTP_LISTEN;
        s_req_len = 0;
    }
}

void httpd_init(const rt_uint8_t ap_mac[6], httpd_saved_cb_t cb)
{
    if (ap_mac != RT_NULL)
    {
        rt_memcpy(s_ap_mac, ap_mac, 6);
    }
    s_cb      = cb;
    s_stage   = HTTP_LISTEN;
    s_req_len = 0;
}
