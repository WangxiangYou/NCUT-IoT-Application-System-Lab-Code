/*********************************
 * ESP32-C6 RT-Thread WiFi 配置向导应用（WiFi_Connection_Next）
 *
 * 功能：
 *   1. 上电后以 AP 模式启动热点 TDY_C6_WiFi（密码 CHANGE_ME_AP）；
 *   2. 极简 DHCP/ARP 服务器（复用 WIFI_Connection/ap_dhcpd.c）——
 *      外部设备连入后自动获取 10.10.0.100+ 地址，网关 10.10.0.1；
 *   3. 帧级 HTTP 配置服务器（10.10.0.1:80）——设备浏览器访问任意
 *      地址即弹出配置网页，登记外部热点的 SSID 与密码（POST）；
 *   4. 登记完成后自动转 STA 模式，连接登记的外部热点（rt_wlan_connect，
 *      内部自动扫描）；结果经事件回调打印。
 *
 * 数据通路：AP 数据帧由 drv_wifi.c wifi_ap_receive 分发给
 *   ap_dhcpd_rx（DHCP/ARP）与 ap_http_rx（本文件）。
 *********************************/

#include <rtthread.h>
#include <rtdevice.h>
#include <string.h>
#include "esp_wifi.h"
#include "esp_private/wifi.h"

/* ====== 热点参数（AP 阶段） ====== */
#define AP_SSID            "TDY_C6_WiFi"
#define AP_PASSWORD        "CHANGE_ME_AP"
#define AP_CHANNEL         6

/* ====== AP 侧网络常量（与 ap_dhcpd.c 一致） ====== */
#define AP_IP              0x0A0A0001u   /* 10.10.0.1 */
#define HTTP_SERVER_PORT   80
#define HTTP_SRV_SEQ_NUM   0x40000000u   /* 服务器 TCP 初始序号 */

/* ====== 帧级工具（AP 侧收发） ====== */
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
    sum += rd16(ip + 12); sum += rd16(ip + 14);
    sum += rd16(ip + 16); sum += rd16(ip + 18);
    sum += 6;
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

/* ====== AP 接口发送（服务器响应帧） ====== */
static void ap_send_eth(const uint8_t *frame, uint16_t len)
{
    int ret = esp_wifi_internal_tx(WIFI_IF_AP, (void *)frame, len);
    rt_kprintf("[HTTPA] TX fl=0x%02x len=%d ret=0x%x\r\n",
               (unsigned)frame[14 + 20 + 13], (unsigned)len, (unsigned)ret);
}

/* ====== 帧级 HTTP/TCP 服务器状态（单连接） ====== */
typedef enum {
    HTTP_LISTEN = 0,          /* 等待首个 SYN */
    HTTP_ESTABLISHED,         /* 已握手，等待请求 */
    HTTP_POST_BODY,           /* POST 请求体累积中 */
} http_stage_t;

static http_stage_t s_stage = HTTP_LISTEN;
static uint8_t  s_cli_mac[6];
static uint32_t s_cli_ip = 0;
static uint16_t s_cli_port = 0;
static uint32_t s_cli_seq = 0;      /* 客户端 TCP 序号（确认号用） */
static uint32_t s_srv_seq = HTTP_SRV_SEQ_NUM;  /* 服务器 TCP 序号 */
static uint32_t s_srv_syn_seq = 0;  /* 本次连接 SYN 的 seq */

#define POST_BUF_MAX 220
static uint8_t  s_post_buf[POST_BUF_MAX];   /* 保留缓存区（当前未用，便于恢复） */

static volatile int s_config_done = 0;
static char s_cfg_ssid[33];
static char s_cfg_password[65];

static uint8_t s_ap_mac[6];

/* 发送一个 TCP 段（flags/payload），src=10.10.0.1:80 → 客户端 */
static void http_tcp_send(uint8_t flags, const uint8_t *payload, int plen)
{
    uint8_t f[1600];
    int tcp_len = 20 + plen;
    int total = 14 + 20 + tcp_len;

    memcpy(f, s_cli_mac, 6);            /* DA = 客户端 */
    memcpy(f + 6, s_ap_mac, 6);         /* SA = AP */
    wr16(f + 12, 0x0800);
    uint8_t *ip = f + 14;
    ip[0] = 0x45; ip[1] = 0;
    wr16(ip + 2, (uint16_t)(20 + tcp_len));
    wr16(ip + 4, 0); wr16(ip + 6, 0x4000);
    ip[8] = 64; ip[9] = 6;
    wr16(ip + 10, 0);
    wr32(ip + 12, AP_IP);
    wr32(ip + 16, s_cli_ip);
    wr16(ip + 10, ip_checksum(ip, 20));
    uint8_t *tcp = ip + 20;
    wr16(tcp + 0, HTTP_SERVER_PORT);
    wr16(tcp + 2, s_cli_port);
    wr32(tcp + 4, s_srv_seq);
    wr32(tcp + 8, s_cli_seq);
    tcp[12] = 0x50;
    tcp[13] = flags;
    wr16(tcp + 14, 0x2000);
    wr16(tcp + 16, 0); wr16(tcp + 18, 0);
    if (plen > 0)
    {
        memcpy(tcp + 20, payload, (size_t)plen);
    }
    wr16(tcp + 16, tcp_checksum(ip, tcp, tcp_len));
    ap_send_eth(f, (uint16_t)total);
    if (plen > 0) s_srv_seq += (uint32_t)plen;
    if (flags & 0x02) s_srv_seq += 1;   /* SYN 消耗一个序号 */
}

/* HTTP 响应构造并发送（无状态响应体同体发送；Connection: close） */
static void http_reply(int code, const char *title, const char *body, int body_len)
{
    uint8_t buf[1600];
    char head[128];
    int hlen = rt_snprintf(head, sizeof(head),
                           "HTTP/1.1 %d %s\r\n"
                           "Content-Type: text/html; charset=utf-8\r\n"
                           "Content-Length: %d\r\n"
                           "Connection: close\r\n\r\n",
                           code, title, body_len);
    memcpy(buf, head, (size_t)hlen);
    memcpy(buf + hlen, body, (size_t)body_len);
    http_tcp_send(0x18, buf, hlen + body_len);
}

/* 配置向导页面（200） */
static const char s_page_form[] =
    "<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
    "<title>TDY_C6_WiFi 配置向导</title></head>"
    "<body style=\"font-family:sans-serif;margin:40px\">"
    "<h3>WiFi 配置向导</h3>"
    "<p>请输入要连接的外部热点名称（SSID）与密码</p>"
    "<form method=\"post\" action=\"/\">"
    "<p>热点名称: <input name=\"ssid\" maxlength=\"32\"></p>"
    "<p>密码: <input name=\"password\" type=\"password\" maxlength=\"64\"></p>"
    "<p><button type=\"submit\">保存并连接</button></p>"
    "</form></body></html>";

/* URL 解码（%XX 与 '+' → 空格） */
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

/* 请求流式缓冲（对拆帧/丢段鲁棒：段按到达顺序追加，重传段补上后重组解析） */
#define REQ_BUF_MAX 384
static uint8_t s_req_buf[REQ_BUF_MAX];
static int     s_req_len = 0;

static void req_reset(void)
{
    s_req_len = 0;
}

/* 在已凑齐的请求中提取并登记 ssid/password；成功返回 1 */
static int req_try_parse(void)
{
    uint8_t *b = s_req_buf;
    int rd = s_req_len;

    /* 孤儿段也已含 body：直接提取 */
    char *bf = strstr((char *)b, "ssid=");
    if (bf)
    {
        char ssid[33] = {0}, pwd[65] = {0};
        const char *p = bf + 5;
        const char *e = strchr(p, '&');
        int len = (e ? (int)(e - p) : (int)strlen(p));
        if (len > 32) len = 32;
        url_decode(p, ssid, len + 1);
        p = strstr((char *)b, "password=");
        if (p)
        {
            p += 9;
            e = strchr(p, '&');
            len = (e ? (int)(e - p) : (int)strlen(p));
            if (len > 64) len = 64;
            url_decode(p, pwd, len + 1);
        }
        if (ssid[0] != 0)
        {
            strncpy(s_cfg_ssid, ssid, sizeof(s_cfg_ssid) - 1);
            strncpy(s_cfg_password, pwd, sizeof(s_cfg_password) - 1);
            rt_kprintf("[HTTPA] saved ssid=\"%s\" pwd_len=%d\r\n",
                       s_cfg_ssid, (int)strlen(s_cfg_password));
            s_config_done = 1;
            return 1;
        }
    }
    (void)rd;
    return 0;
}

/* 处理一个已建立的 TCP 数据段（带 PSH 的请求，流式重组） */
static void http_process_request(const uint8_t *data, int dlen)
{
    if (dlen < 1) return;

    if (s_req_len == 0 && memcmp(data, "GET ", 4) == 0 &&
        strstr((const char *)data, " HTTP/1.") != NULL)
    {
        /* 完整 GET（首帧即完整请求）直接应答 */
        http_reply(200, "OK", s_page_form, (int)strlen(s_page_form));
        req_reset();
        return;
    }

    /* 其余一律进缓冲（无论是否含"POST/GET 字样"——孤儿段也缓存，
       等浏览器重传补齐；body 段含 ssid= 时直接提取） */
    int cp = dlen;
    if (s_req_len + cp >= REQ_BUF_MAX)
    {
        req_reset();                    /* 缓冲溢出：重来 */
        if (cp >= REQ_BUF_MAX) cp = REQ_BUF_MAX - 1;
    }
    memcpy(s_req_buf + s_req_len, data, (size_t)cp);
    s_req_len += cp;
    s_req_buf[s_req_len] = 0;

    rt_kprintf("[HTTPA] REQ buffered len=%d first='%.8s'\r\n",
               s_req_len, (const char *)s_req_buf);

    /* 尝试解析（找到 ssid= 即成功；头部完整且为空行后仍缺 body 则继续等） */
    if (req_try_parse())
    {
        http_reply(200, "OK", "{\"status\":\"saved\"}", 19);
        req_reset();
        return;
    }
    if (s_req_len >= REQ_BUF_MAX - 1)
    {
        req_reset();
    }
}

/* ====== AP 数据帧入口（drv_wifi.c 弱符号分发） ====== */
void ap_http_rx(void *buffer, uint16_t len)
{
    const uint8_t *f = (const uint8_t *)buffer;
    if (len < 14 + 20) return;
    if (rd16(f + 12) != 0x0800) return;
    const uint8_t *ip = f + 14;
    if (ip[9] != 6) return;
    uint32_t src = rd32(ip + 12);
    uint32_t dst = rd32(ip + 16);
    if (dst != AP_IP) return;
    const uint8_t *tcp = ip + (ip[0] & 0x0F) * 4;
    uint16_t sport = rd16(tcp + 0), dport = rd16(tcp + 2);
    uint8_t fl = tcp[13];
    uint32_t seq = rd32(tcp + 4);
    int hlen = (tcp[12] >> 4) * 4;
    int dlen = (int)len - (int)((uint8_t *)(tcp + hlen) - f);

    if (dport != HTTP_SERVER_PORT) return;

    rt_kprintf("[HTTPA] RX %u.%u.%u.%u:%u>%u.%u.%u.%u:%u fl=0x%02x len=%d\r\n",
               (unsigned)((src >> 24) & 0xFF), (unsigned)((src >> 16) & 0xFF),
               (unsigned)((src >> 8) & 0xFF), (unsigned)(src & 0xFF),
               (unsigned)sport,
               (unsigned)((dst >> 24) & 0xFF), (unsigned)((dst >> 16) & 0xFF),
               (unsigned)((dst >> 8) & 0xFF), (unsigned)(dst & 0xFF),
               (unsigned)fl, (int)dlen);

    if ((fl & 0x02) != 0 && (fl & 0x10) == 0)      /* SYN */
    {
        rt_kprintf("[HTTPA] SYN, new connection from %u.%u.%u.%u:%u\r\n",
                   (unsigned)((src >> 24) & 0xFF), (unsigned)((src >> 16) & 0xFF),
                   (unsigned)((src >> 8) & 0xFF), (unsigned)(src & 0xFF), (unsigned)sport);
        memcpy(s_cli_mac, f + 6, 6);
        s_cli_ip = src;
        s_cli_port = sport;
        s_cli_seq = seq + 1;
        s_stage = HTTP_ESTABLISHED;
        req_reset();
        http_tcp_send(0x12, NULL, 0);              /* SYN-ACK */
        return;
    }
    if (s_stage == HTTP_LISTEN || sport != s_cli_port || src != s_cli_ip)
    {
        rt_kprintf("[HTTPA] DROP (stage=%d sport=%u src_ok=%d)\r\n",
                   (int)s_stage, (unsigned)sport, (int)(src == s_cli_ip));
        return;                                     /* 非当前连接 */
    }

    if ((fl & 0x10) != 0 && (fl & 0x08) != 0)      /* ACK+PSH：请求数据 */
    {
        s_cli_seq = seq + (uint32_t)dlen;
        rt_kprintf("[HTTPA] DATA first4='%.4s' dlen=%d\r\n",
                   (const char *)(tcp + hlen), (int)dlen);
        http_process_request(tcp + hlen, dlen);
    }
    else if ((fl & 0x10) != 0)
    {
        s_cli_seq = seq;                            /* 纯 ACK */
    }
    if ((fl & 0x01) != 0)                           /* FIN：应答后清理连接 */
    {
        uint32_t fin_ack = seq + (uint32_t)dlen + 1;
        s_cli_seq = fin_ack;
        http_tcp_send(0x10, NULL, 0);
        s_stage = HTTP_LISTEN;
        return;
    }
}

/* ====== WiFi 事件回调 ====== */
static void ap_sta_connected_handler(int event, struct rt_wlan_buff *buff, void *parameter)
{
    struct rt_wlan_info *info = (struct rt_wlan_info *)(buff ? buff->data : RT_NULL);
    if (info != RT_NULL)
    {
        rt_kprintf("[AP] Station connected: %02x:%02x:%02x:%02x:%02x:%02x\r\n",
                   info->bssid[0], info->bssid[1], info->bssid[2],
                   info->bssid[3], info->bssid[4], info->bssid[5]);
    }
}

static void ap_sta_disconnected_handler(int event, struct rt_wlan_buff *buff, void *parameter)
{
    rt_kprintf("[AP] Station disconnected\r\n");
}

static void sta_connected_handler(int event, struct rt_wlan_buff *buff, void *parameter)
{
    rt_kprintf("[STA] CONNECTED to \"%s\" !\r\n", s_cfg_ssid);
}

static void sta_connect_fail_handler(int event, struct rt_wlan_buff *buff, void *parameter)
{
    rt_kprintf("[STA] CONNECT FAILED (ssid \"%s\") !\r\n", s_cfg_ssid);
}

static void sta_disconnected_handler(int event, struct rt_wlan_buff *buff, void *parameter)
{
    rt_kprintf("[STA] DISCONNECTED !\r\n");
}

/* ====== 辅助 ====== */
static rt_device_t wifi_find_device(const char *dev_name)
{
    rt_device_t wlan_dev = RT_NULL;
    int retry = 0;
    while (retry < 10)
    {
        wlan_dev = rt_device_find(dev_name);
        if (wlan_dev != RT_NULL) break;
        retry++;
        rt_thread_mdelay(500);
    }
    return wlan_dev;
}

int main(void)
{
    rt_device_t sta_dev, ap_dev;
    struct rt_wlan_info info;

    rt_kprintf("Initializing WiFi hardware...\n");
    rt_kprintf("Hello World! WiFi_Connection_Next (AP config portal)\n");

    sta_dev = wifi_find_device(RT_WLAN_DEVICE_STA_NAME);
    ap_dev = wifi_find_device(RT_WLAN_DEVICE_AP_NAME);
    if (sta_dev == RT_NULL || ap_dev == RT_NULL)
    {
        rt_kprintf("Error: WLAN device not found!\n");
        while (1) { rt_thread_mdelay(1000); }
    }

    /* 1. AP 模式 + 热点 */
    rt_thread_mdelay(1000);
    rt_kprintf("Setting mode AP ...\n");
    rt_wlan_set_mode(ap_dev->parent.name, RT_WLAN_AP);
    rt_wlan_register_event_handler(RT_WLAN_EVT_AP_ASSOCIATED, ap_sta_connected_handler, RT_NULL);
    rt_wlan_register_event_handler(RT_WLAN_EVT_AP_DISASSOCIATED, ap_sta_disconnected_handler, RT_NULL);

    rt_memset(&info, 0, sizeof(info));
    info.ssid.len = (rt_uint8_t)rt_strlen(AP_SSID);
    rt_memcpy(info.ssid.val, AP_SSID, info.ssid.len);
    info.channel = AP_CHANNEL;
    info.security = SECURITY_WPA2_AES_PSK;
    rt_kprintf("[AP] Starting hotspot \"%s\" (ch %d, WPA2-PSK)...\r\n",
               AP_SSID, AP_CHANNEL);
    rt_err_t aerr = rt_wlan_dev_ap_start((struct rt_wlan_device *)ap_dev, &info,
                                         AP_PASSWORD, (int)rt_strlen(AP_PASSWORD));
    if (aerr != RT_EOK)
    {
        rt_kprintf("[AP] rt_wlan_dev_ap_start failed! error: %d\r\n", (int)aerr);
    }

    /* 2. DHCP/ARP 服务器（外部设备获取 IP 10.10.0.100+） */
    {
        extern void ap_dhcpd_init(const uint8_t *ap_mac);
        if (esp_wifi_get_mac(WIFI_IF_AP, s_ap_mac) == ESP_OK)
        {
            ap_dhcpd_init(s_ap_mac);
        }
    }

    rt_kprintf("[NEXT] WiFi config portal ready: 连接热点 %s (密码 %s)，"
               "浏览器访问 http://10.10.0.1/\r\n", AP_SSID, AP_PASSWORD);

    /* 3. 等待网页登记（主循环轮询；HTTP 帧由 ap_http_rx 处理） */
    while (!s_config_done)
    {
        rt_thread_mdelay(200);
    }
    rt_kprintf("[NEXT] credentials saved: ssid=\"%s\" password=%.3s***, "
               "switching to STA ...\r\n", s_cfg_ssid, s_cfg_password);

    /* 4. 停 AP → STA 模式 → 连接登记热点 */
    rt_wlan_dev_ap_stop((struct rt_wlan_device *)ap_dev);
    rt_thread_mdelay(500);
    rt_wlan_set_mode(sta_dev->parent.name, RT_WLAN_STATION);
    rt_wlan_register_event_handler(RT_WLAN_EVT_STA_CONNECTED, sta_connected_handler, RT_NULL);
    rt_wlan_register_event_handler(RT_WLAN_EVT_STA_CONNECTED_FAIL, sta_connect_fail_handler, RT_NULL);
    rt_wlan_register_event_handler(RT_WLAN_EVT_STA_DISCONNECTED, sta_disconnected_handler, RT_NULL);
    esp_wifi_set_ps(WIFI_PS_NONE);

    rt_err_t cerr = RT_EOK;
    for (int w = 0; w < 5; w++)
    {
        rt_kprintf("[STA] Connecting to \"%s\" ...\r\n", s_cfg_ssid);
        cerr = rt_wlan_connect(s_cfg_ssid, s_cfg_password);
        if (cerr == RT_EOK) break;
        rt_thread_mdelay(3000);
    }
    if (cerr != RT_EOK)
    {
        rt_kprintf("[STA] connect failed (retried 5x), stay retrying...\r\n");
        while (1)
        {
            rt_wlan_connect(s_cfg_ssid, s_cfg_password);
            rt_thread_mdelay(5000);
        }
    }

    rt_kprintf("[NEXT] STA connected, done\r\n");
    while (1) { rt_thread_mdelay(1000); }
}
