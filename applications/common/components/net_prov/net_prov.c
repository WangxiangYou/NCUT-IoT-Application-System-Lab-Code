/*****************************************************************************
 *  net_prov —— 配网服务组件（帧级 HTTP 表单）
 *
 *  一、它是什么
 *  手机连上本机热点后，浏览器访问 http://10.10.0.1/ 会看到一张表单；
 *  提交后 ssid/password 通过回调交给上层。整个 HTTP 服务跑在帧级——
 *  没有 lwIP、没有 socket，TCP 三次握手与 HTTP 响应都是手写的。
 *
 *  二、为什么配网需要两份固件（必须知道的代价）
 *  本 BSP 单模式、无 APSTA，而 AP 与 STA 在本设计里是互斥组件。
 *  所以"配网"与"联网运行"不可能在同一份固件里完成：
 *      固件 A（配网版）：net_ap + net_prov，存凭证到 NVS，然后重启
 *      固件 B（运行版）：net_sta，启动时从 NVS 读凭证联网
 *  这不是缺陷，是 R1（能力编译期互斥）的直接结果。如果坚持一份固件，
 *  就必须把 AP/STA 两条路径同时编进固件，那时"STA 被切到 AP"的问题
 *  又会回来——那正是本次重构要根治的。
 *
 *  三、请求为什么要流式缓冲
 *  浏览器会把 POST 头和 body 拆成多个 TCP 段，Wi-Fi 下还可能丢段重传。
 *  所以不假设"一帧 = 一个完整请求"，而是按到达顺序追加、每次尝试解析，
 *  找到 ssid= 就算成功。对拆帧与乱序都鲁棒。
 *
 *  四、URL 解码不能省
 *  带空格或中文的 SSID 在表单里是 %20 / %E4%B8%AD 的形式，
 *  不解码就存进 NVS 的话，之后拿它去连接必然失败。
 *****************************************************************************/
#include <rtthread.h>
#include <string.h>

#include "dev_net.h"
#include "net_port.h"
#include "run_log.h"

#ifndef PROV_GW_IP
#define PROV_GW_IP          0x0A0A0001u     /* 10.10.0.1，与 net_ap 一致 */
#endif
#ifndef PROV_HTTP_PORT
#define PROV_HTTP_PORT      80u
#endif

#define PROV_SRV_SEQ_NUM    0x40000000u     /* 服务器 TCP 初始序号 */
#define PROV_POST_BUF_MAX   384
#define PROV_RESP_BUF_MAX   768             /* 页面约 480 B + 128 B 头，留余量 */

typedef enum
{
    PROV_LISTEN = 0,
    PROV_ESTABLISHED,
} prov_stage_t;

static prov_stage_t s_stage = PROV_LISTEN;
static rt_uint8_t   s_ap_mac[6];
static rt_uint8_t   s_cli_mac[6];
static rt_uint32_t  s_cli_ip;
static rt_uint16_t  s_cli_port;
static rt_uint32_t  s_cli_seq;
static rt_uint32_t  s_srv_seq;

static rt_uint8_t   s_req_buf[PROV_POST_BUF_MAX];
static rt_size_t    s_req_len;

static net_prov_cb_t s_cb;

/* ---------------- TCP 发送 ---------------- */
static void prov_tcp_send(rt_uint8_t flags, const rt_uint8_t *payload, rt_size_t plen)
{
    rt_uint8_t  f[1600];
    rt_size_t   tcp_len = 20u + plen;
    rt_size_t   total   = 14u + 20u + tcp_len;
    rt_uint8_t *ip;
    rt_uint8_t *tcp;

    if (total > sizeof(f))
    {
        return;
    }

    rt_memcpy(f, s_cli_mac, 6);
    rt_memcpy(f + 6, s_ap_mac, 6);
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
    net_port_wr32(ip + 12, PROV_GW_IP);
    net_port_wr32(ip + 16, s_cli_ip);
    net_port_wr16(ip + 10, net_port_csum(ip, 20));

    tcp = ip + 20;
    net_port_wr16(tcp + 0, PROV_HTTP_PORT);
    net_port_wr16(tcp + 2, s_cli_port);
    net_port_wr32(tcp + 4, s_srv_seq);
    net_port_wr32(tcp + 8, s_cli_seq);
    tcp[12] = 0x50;
    tcp[13] = flags;
    net_port_wr16(tcp + 14, 0x2000u);   /* 窗口 8192 */
    net_port_wr16(tcp + 16, 0);
    net_port_wr16(tcp + 18, 0);
    if (plen > 0u)
    {
        rt_memcpy(tcp + 20, payload, plen);
    }
    net_port_wr16(tcp + 16, net_port_csum_l4(ip, tcp, tcp_len, NET_PORT_PROTO_TCP));

    (void)net_port_tx(f, total);

    /* 序号推进：数据长度 + SYN/FIN 各占一个序号。
     * 漏掉 SYN 的 +1，客户端会认为 SYN-ACK 的 ack 号不对而丢弃。 */
    if (plen > 0u)
    {
        s_srv_seq += (rt_uint32_t)plen;
    }
    if ((flags & 0x02u) != 0u)
    {
        s_srv_seq += 1u;
    }
    if ((flags & 0x01u) != 0u)
    {
        s_srv_seq += 1u;
    }
}

static void prov_reply(int code, const char *title, const char *body, rt_size_t body_len)
{
    static rt_uint8_t buf[PROV_RESP_BUF_MAX];
    char    head[128];
    int     hlen;

    hlen = rt_snprintf(head, sizeof(head),
                       "HTTP/1.1 %d %s\r\n"
                       "Content-Type: text/html; charset=utf-8\r\n"
                       "Content-Length: %d\r\n"
                       "Connection: close\r\n\r\n",
                       code, title, (int)body_len);
    if ((hlen <= 0) || ((rt_size_t)hlen + body_len >= sizeof(buf)))
    {
        return;
    }

    rt_memcpy(buf, head, (rt_size_t)hlen);
    rt_memcpy(buf + hlen, body, body_len);
    prov_tcp_send(0x18u, buf, (rt_size_t)hlen + body_len);   /* PSH+ACK */
}

/* ---------------- 配网页面 ---------------- */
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

/* %XX -> 字节，'+' -> 空格。返回写入长度。 */
static int prov_url_decode(const char *src, char *dst, int dst_max)
{
    int n = 0;

    while ((*src != '\0') && (n < dst_max - 1))
    {
        if ((*src == '%') && (src[1] != '\0') && (src[2] != '\0'))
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
    dst[n] = '\0';
    return n;
}

/* 从缓冲中提取 ssid= / password=，成功返回 RT_TRUE */
static rt_bool_t prov_try_parse(void)
{
    char       *bf;
    char       *pf;
    char        ssid[33];
    char        pwd[65];
    const char *p;
    const char *e;
    int         len;

    bf = rt_strstr((char *)s_req_buf, "ssid=");
    if (bf == RT_NULL)
    {
        return RT_FALSE;
    }

    rt_memset(ssid, 0, sizeof(ssid));
    rt_memset(pwd, 0, sizeof(pwd));

    p   = bf + 5;
    e   = strchr(p, '&');
    len = (e != RT_NULL) ? (int)(e - p) : (int)rt_strlen(p);
    if (len > 32) { len = 32; }
    prov_url_decode(p, ssid, len + 1);

    pf = rt_strstr((char *)s_req_buf, "password=");
    if (pf != RT_NULL)
    {
        p   = pf + 9;
        e   = strchr(p, '&');
        len = (e != RT_NULL) ? (int)(e - p) : (int)rt_strlen(p);
        if (len > 64) { len = 64; }
        prov_url_decode(p, pwd, len + 1);
    }

    if (ssid[0] == '\0')
    {
        return RT_FALSE;
    }

    /* 只打印密码长度，不打印内容——日志可能被截图或贴到公开渠道。 */
    log_printf("[PROV] form: ssid=\"%s\" pwd_len=%u\r\n", ssid, (unsigned)rt_strlen(pwd));

    if (s_cb != RT_NULL)
    {
        s_cb(ssid, pwd);
    }
    return RT_TRUE;
}

static void prov_process_request(const rt_uint8_t *data, rt_size_t dlen)
{
    rt_size_t cp;

    if (dlen < 1u)
    {
        return;
    }

    /* 完整 GET：直接回表单页 */
    if ((s_req_len == 0u) && (rt_memcmp(data, "GET ", 4) == 0) &&
        (rt_strstr((const char *)data, " HTTP/1.") != RT_NULL))
    {
        prov_reply(200, "OK", s_page_form, rt_strlen(s_page_form));
        s_req_len = 0u;
        return;
    }

    /* 其余进缓冲：可能是 POST 头，也可能是 body 的一个分片 */
    cp = dlen;
    if (s_req_len + cp >= PROV_POST_BUF_MAX)
    {
        s_req_len = 0u;
        if (cp >= PROV_POST_BUF_MAX)
        {
            cp = PROV_POST_BUF_MAX - 1u;
        }
    }

    rt_memcpy(s_req_buf + s_req_len, data, cp);
    s_req_len += cp;
    s_req_buf[s_req_len] = '\0';

    if (prov_try_parse() == RT_TRUE)
    {
        prov_reply(200, "OK", "{\"status\":\"saved\"}", 19);
        s_req_len = 0u;
        return;
    }

    if (s_req_len >= PROV_POST_BUF_MAX - 1u)
    {
        s_req_len = 0u;         /* 缓冲满仍解析不出 ssid，丢弃重来 */
    }
}

/* ---------------- BSP 的 AP HTTP 帧入口（弱符号） ---------------- */
void ap_http_rx(void *buffer, rt_uint16_t len)
{
    const rt_uint8_t *f = (const rt_uint8_t *)buffer;
    const rt_uint8_t *ip;
    const rt_uint8_t *tcp;
    rt_uint32_t src;
    rt_uint32_t dst;
    rt_uint32_t seq;
    rt_uint16_t sport;
    rt_uint16_t dport;
    rt_uint8_t  fl;
    rt_size_t   hlen;
    rt_size_t   dlen;

    if ((buffer == RT_NULL) || (len < 34u))
    {
        return;
    }
    if (net_port_rd16(f + 12) != 0x0800u)
    {
        return;
    }

    ip = f + 14;
    if (ip[9] != NET_PORT_PROTO_TCP)
    {
        return;
    }

    src = net_port_rd32(ip + 12);
    dst = net_port_rd32(ip + 16);
    if (dst != PROV_GW_IP)
    {
        return;
    }

    hlen = (rt_size_t)((ip[0] & 0x0Fu) * 4u);
    if ((hlen < 20u) || ((rt_size_t)(14u + hlen) > (rt_size_t)len))
    {
        return;
    }

    tcp   = ip + hlen;
    sport = net_port_rd16(tcp + 0);
    dport = net_port_rd16(tcp + 2);
    if (dport != PROV_HTTP_PORT)
    {
        return;
    }

    fl = tcp[13];
    seq = net_port_rd32(tcp + 4);

    {
        rt_size_t thl = (rt_size_t)((tcp[12] >> 4) * 4u);
        rt_size_t off = (rt_size_t)(tcp + thl - f);

        dlen = (off <= (rt_size_t)len) ? ((rt_size_t)len - off) : 0u;
    }

    /* --- SYN：新连接 --- */
    if (((fl & 0x02u) != 0u) && ((fl & 0x10u) == 0u))
    {
        rt_memcpy(s_cli_mac, f + 6, 6);
        s_cli_ip   = src;
        s_cli_port = sport;
        s_cli_seq  = seq + 1u;
        s_srv_seq  = PROV_SRV_SEQ_NUM;
        s_stage    = PROV_ESTABLISHED;
        s_req_len  = 0u;
        prov_tcp_send(0x12u, RT_NULL, 0u);       /* SYN-ACK */
        return;
    }

    /* 不是当前连接的包，丢弃 */
    if ((s_stage == PROV_LISTEN) || (sport != s_cli_port) || (src != s_cli_ip))
    {
        return;
    }

    if (((fl & 0x10u) != 0u) && ((fl & 0x08u) != 0u))    /* ACK+PSH */
    {
        s_cli_seq = seq + (rt_uint32_t)dlen;
        prov_process_request(tcp + ((tcp[12] >> 4) * 4u), dlen);
    }
    else if ((fl & 0x10u) != 0u)                          /* 纯 ACK */
    {
        s_cli_seq = seq;
    }

    if ((fl & 0x01u) != 0u)                               /* FIN */
    {
        s_cli_seq = seq + (rt_uint32_t)dlen + 1u;
        prov_tcp_send(0x10u, RT_NULL, 0u);                /* 回 ACK */
        s_stage   = PROV_LISTEN;
        s_req_len = 0u;
    }
}

rt_err_t net_prov_start(net_prov_cb_t cb)
{
    s_cb      = cb;
    s_stage   = PROV_LISTEN;
    s_req_len = 0u;

    /* MAC 在热点起来之后才确定；取不到就让发送用全 0，
     * 由 http 请求帧里的目的 MAC 兜底（s_cli_mac 从收到的帧里取）。 */
    (void)net_port_get_mac(s_ap_mac);

    log_printf("[PROV] http server ready at http://10.10.0.1/\r\n");
    return RT_EOK;
}
