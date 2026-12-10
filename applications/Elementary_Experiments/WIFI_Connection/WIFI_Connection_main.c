/*********************************
 * ESP32-C6 RT-Thread WiFi 热点例程（由 STA 连接改为 SoftAP）
 *
 * 功能：自身作为热点（SoftAP），供外部设备（手机/电脑）扫描并连接
 *
 * 结构说明：
 *   1. 原 STA 连接（连接外部热点 "REDMI"）代码已整体注释保留（历史记录，
 *      恢复时取消注释即可，见 main 函数内）；
 *   2. 新增 SoftAP 流程：查找 AP 设备（wlan1）→ 设置 AP 模式 →
 *      配置热点参数（SSID/密码/信道，见下方宏）→ rt_wlan_dev_ap_start
 *      启动热点 → AP 事件回调打印客户端接入/断开；
 *   3. 热点参数修改位置：AP_SSID / AP_PASSWORD / AP_CHANNEL。
 *********************************/

#include <rtthread.h>
#include <rtdevice.h>
#include <string.h>
#include "esp_wifi.h"
#include "esp_private/wifi.h"   /* esp_wifi_internal_tx */

/* 构造 DHCP DISCOVER（Ethernet II +
   IPv4 + UDP + BOOTP），经 STA 接口广播发送——等待 AP（另一块板）的
   OFFER，由 drv_wifi.c 的 wifi_sta_receive 抓包打印。 */
void sta_dhcp_discover_tx(void)
{
    uint8_t frame[300];
    uint8_t sta_mac[6] = {0};
    uint32_t xid = 0xCAFE1889u;
    int i;

    esp_wifi_get_mac(WIFI_IF_STA, sta_mac);

    /* Ethernet II */
    memset(frame, 0xFF, 6);          /* DA = 广播 */
    memcpy(frame + 6, sta_mac, 6);   /* SA = STA MAC */
    frame[12] = 0x08; frame[13] = 0x00;   /* IPv4 */

    /* IPv4 头（20 字节） */
    uint8_t *ip = frame + 14;
    ip[0] = 0x45; ip[1] = 0;
    int ip_len = 20 + 8 + 240 + 8;   /* +DHCP 报文 + options */
    ip[2] = (uint8_t)(ip_len >> 8); ip[3] = (uint8_t)ip_len;
    ip[4] = 0; ip[5] = 0;            /* ID */
    ip[6] = 0x40; ip[7] = 0;         /* DF */
    ip[8] = 64;                      /* TTL */
    ip[9] = 17;                      /* UDP */
    ip[10] = 0; ip[11] = 0;          /* checksum 占位 */
    memset(ip + 12, 0, 4);           /* src IP = 0.0.0.0 */
    memset(ip + 16, 0xFF, 4);        /* dst IP = 255.255.255.255 */

    /* UDP 头（8 字节） */
    uint8_t *udp = ip + 20;
    udp[0] = 0; udp[1] = 68;         /* sport 68 */
    udp[2] = 0; udp[3] = 67;         /* dport 67 */
    int udp_len = 8 + 240 + 8;
    udp[4] = (uint8_t)(udp_len >> 8); udp[5] = (uint8_t)udp_len;
    udp[6] = 0; udp[7] = 0;          /* checksum 0 */

    /* BOOTP/DHCP（240 字节固定 + options） */
    uint8_t *d = udp + 8;
    d[0] = 1;                        /* BOOTREQUEST */
    d[1] = 1;                        /* htype Ethernet */
    d[2] = 6;                        /* hlen */
    d[3] = 0;                        /* hops */
    d[4] = (uint8_t)(xid >> 24); d[5] = (uint8_t)(xid >> 16);
    d[6] = (uint8_t)(xid >> 8);  d[7] = (uint8_t)xid;
    memset(d + 8, 0, 8);             /* secs + flags */
    memset(d + 12, 0, 12);           /* ciaddr + yiaddr + siaddr + giaddr */
    memcpy(d + 28, sta_mac, 6);      /* chaddr */
    memset(d + 34, 0, 16 + 64 + 128);/* 余 + sname + file */
    d[236] = 0x63; d[237] = 0x82; d[238] = 0x53; d[239] = 0x63;  /* magic */

    /* options：53=DISCOVER + 55(参数请求列表:1,3,6,15) + END */
    uint8_t *o = d + 240;
    *o++ = 53; *o++ = 1; *o++ = 1;               /* msg type DISCOVER */
    *o++ = 55; *o++ = 4; *o++ = 1; *o++ = 3; *o++ = 6; *o++ = 15;
    *o++ = 255;                                  /* END */

    int total = 14 + ip_len;
    int ret = esp_wifi_internal_tx(WIFI_IF_STA, frame, (uint16_t)total);
    rt_kprintf("[STA-DHCP] DISCOVER sent len=%d ret=0x%x xid=%08x\r\n",
               total, ret, (unsigned)xid);
    (void)i;
}

/* ====== 热点参数（用户可修改） ====== */
#define AP_SSID            "TDY_C6_WiFi"      /* 热点名称（SSID） */
/* 恢复 WPA2 密码（185 轮 OPEN 诊断已定案——OFFER 未达与加密无关，
   为固件 AP 普通数据帧 TX 在无 esp_netif/lwIP 环境下的兼容性缺口）。
   若需复测 OPEN：置空 ""（drv_wlan_softap 自动 authmode=OPEN）。 */
#define AP_PASSWORD        "CHANGE_ME_AP"         /* 热点密码（WPA2-PSK 需 >= 8 位；空则开放） */
#define AP_CHANNEL         6                  /* 信道 1-13 */

/* ====== 事件回调（STA 回调注释，改为 AP 回调） ====== */

/* 原 STA 扫描回调——AP 模式不使用，注释保留：
static int s_ap_count = 0;
static void scan_report_handler(int event, struct rt_wlan_buff *buff, void *parameter)
{
    struct rt_wlan_info *info = (struct rt_wlan_info *)(buff ? buff->data : RT_NULL);
    if (info == RT_NULL) return;
    if (s_ap_count == 0) {        rt_kprintf("Found WiFi networks:\r\n");
        rt_kprintf("Idx  SSID                          Ch  RSSI  Sec  BSSID\r\n");
    }
    rt_kprintf("%-4d %-28.28s %3d %5d %3d  %02x:%02x:%02x:%02x:%02x:%02x\r\n",
               s_ap_count, info->ssid.val, info->channel, info->rssi, (int)info->security,
               info->bssid[0], info->bssid[1], info->bssid[2],
               info->bssid[3], info->bssid[4], info->bssid[5]);
    s_ap_count++;
}
static void scan_done_handler(int event, struct rt_wlan_buff *buff, void *parameter)
{
    rt_kprintf("Scan done!\r\n");
    s_ap_count = 0;
}
*/

/* 恢复 STA 连接/断开回调定义
   （原在注释块内，STA 模式启用后需要） */
static void sta_connected_handler(int event, struct rt_wlan_buff *buff, void *parameter)
{
    rt_kprintf("[WIFI] STA CONNECTED to \"TDY_C6_WiFi\" !\r\n");
}
static void sta_connect_fail_handler(int event, struct rt_wlan_buff *buff, void *parameter)
{
    rt_kprintf("[WIFI] STA CONNECT FAILED (ssid \"TDY_C6_WiFi\") !\r\n");
}
static void sta_disconnected_handler(int event, struct rt_wlan_buff *buff, void *parameter)
{
    rt_kprintf("[WIFI] STA DISCONNECTED !\r\n");
}

/* AP 事件回调——打印热点状态与客户端接入/断开 */
static void ap_start_handler(int event, struct rt_wlan_buff *buff, void *parameter)
{
    rt_kprintf("[AP] Hotspot started, SSID=\"%s\" channel=%d\r\n", AP_SSID, AP_CHANNEL);
}

static void ap_sta_connected_handler(int event, struct rt_wlan_buff *buff, void *parameter)
{
    struct rt_wlan_info *info = (struct rt_wlan_info *)(buff ? buff->data : RT_NULL);
    if (info != RT_NULL)
    {
        rt_kprintf("[AP] Station connected: %02x:%02x:%02x:%02x:%02x:%02x\r\n",
                   info->bssid[0], info->bssid[1], info->bssid[2],
                   info->bssid[3], info->bssid[4], info->bssid[5]);
    }
    else
    {
        rt_kprintf("[AP] Station connected\r\n");
    }
}

static void ap_sta_disconnected_handler(int event, struct rt_wlan_buff *buff, void *parameter)
{
    struct rt_wlan_info *info = (struct rt_wlan_info *)(buff ? buff->data : RT_NULL);
    if (info != RT_NULL)
    {
        rt_kprintf("[AP] Station disconnected: %02x:%02x:%02x:%02x:%02x:%02x\r\n",
                   info->bssid[0], info->bssid[1], info->bssid[2],
                   info->bssid[3], info->bssid[4], info->bssid[5]);
    }
    else
    {
        rt_kprintf("[AP] Station disconnected\r\n");
    }
}

/* ====== 主流程（STA 连接流程注释，新增 SoftAP 流程） ====== */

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

static void ap_register_handlers(void)
{
    rt_wlan_register_event_handler(RT_WLAN_EVT_AP_START, ap_start_handler, RT_NULL);
    rt_wlan_register_event_handler(RT_WLAN_EVT_AP_ASSOCIATED, ap_sta_connected_handler, RT_NULL);
    rt_wlan_register_event_handler(RT_WLAN_EVT_AP_DISASSOCIATED, ap_sta_disconnected_handler, RT_NULL);
}

int main(void)
{
#if 0
    /* 恢复 STA 模式——当前板作为客户端
       连接另一块板（AP 固件）创建的 "TDY_C6_WiFi" 热点，连接后发送
       DHCP DISCOVER，并在 wifi_sta_receive（drv_wifi.c）抓包打印——
       确认 AP 固件是否真正发出 OFFER（若 STA 侧收不到 OFFER →
       AP 固件普通数据帧 TX 定案不工作；若收到 → 问题在手机侧）。
       双板定案完成（AP 普通数据帧 TX 不工作），板 B STA 抓包
       固件用本段（#if 1）；板 A AP 固件用 #else 段（#if 0）。 */
    rt_device_t wlan_dev;

    rt_kprintf("Initializing WiFi hardware...\n");
    rt_kprintf("Hello World! Starting WiFi connection...\n");

    /* 1. 查找 WiFi 设备（wlan0/wlan1） */
    wlan_dev = wifi_find_device(RT_WLAN_DEVICE_STA_NAME);
    if (wlan_dev == RT_NULL)
    {
        rt_kprintf("Error: WLAN device not found after 5 seconds!\n");
        while (1) { rt_thread_mdelay(1000); }
    }

    /* 2. 设备就绪 + 设置 Station 模式 */
    rt_thread_mdelay(1000);
    rt_kprintf("Setting mode STATION for device: %s\n", wlan_dev->parent.name);
    if (rt_wlan_set_mode(wlan_dev->parent.name, RT_WLAN_STATION) != RT_EOK)
    {
        rt_kprintf("Set WLAN mode failed!\n");
    }

    /* 3. 注册事件回调（直接注册 STA 回调——原 wifi_register_handlers
          在历史注释块中） */
    rt_wlan_register_event_handler(RT_WLAN_EVT_STA_CONNECTED, sta_connected_handler, RT_NULL);
    rt_wlan_register_event_handler(RT_WLAN_EVT_STA_CONNECTED_FAIL, sta_connect_fail_handler, RT_NULL);
    rt_wlan_register_event_handler(RT_WLAN_EVT_STA_DISCONNECTED, sta_disconnected_handler, RT_NULL);

    /* 4. 连接目标热点（main 线程直接连接） */
    rt_kprintf("[WIFI] Connecting to \"TDY_C6_WiFi\" ...\r\n");
    rt_err_t cerr = rt_wlan_connect("TDY_C6_WiFi", "CHANGE_ME_AP");
    if (cerr != RT_EOK)
    {
        rt_kprintf("[WIFI] rt_wlan_connect failed! error: %d\r\n", (int)cerr);
    }

    /* 5. 等待连接成功后发送 DHCP DISCOVER
       （STA 接口，广播），并在 wifi_sta_receive 抓包打印 AP 的响应
       （OFFER 应来自 UDP 67 → 68）。周期重发（模拟 DHCP 客户端）。 */
    rt_thread_mdelay(3000);
    {
        extern void sta_dhcp_discover_tx(void);
        sta_dhcp_discover_tx();
    }
    while (1) { rt_thread_mdelay(10000); sta_dhcp_discover_tx(); }

    return 0;
#else
    /* ================================================================
     * SoftAP 热点流程（自身作为热点，供外部设备连接）
     * ================================================================ */
    rt_device_t ap_dev;
    struct rt_wlan_info info;

    rt_kprintf("Initializing WiFi hardware...\n");
    rt_kprintf("Hello World! Starting WiFi AP mode...\n");

    /* 1. 查找 AP 设备（wlan1，drv_wifi.c 注册的 AP 实例） */
    ap_dev = wifi_find_device(RT_WLAN_DEVICE_AP_NAME);
    if (ap_dev == RT_NULL)
    {
        rt_kprintf("Error: AP WLAN device not found!\n");
        while (1) { rt_thread_mdelay(1000); }
    }

    /* 2. 设置 AP 模式 */
    rt_thread_mdelay(1000);
    rt_kprintf("Setting mode AP for device: %s\n", ap_dev->parent.name);
    if (rt_wlan_set_mode(ap_dev->parent.name, RT_WLAN_AP) != RT_EOK)
    {
        rt_kprintf("Set WLAN AP mode failed!\n");
    }

    /* 3. 注册 AP 事件回调 */
    ap_register_handlers();

    /* 4. 配置并启动热点：
       - ssid：AP_SSID；
       - security：WPA2-PSK（驱动 authmode=WIFI_AUTH_WPA_WPA2_PSK）；
       - 密码 >= 8 位才启用 WPA2，空密码为开放热点；
       - 内部走 drv_wlan_softap（esp_wifi_set_mode(AP) + set_config + start）。 */
    rt_memset(&info, 0, sizeof(info));
    info.ssid.len = rt_strlen(AP_SSID);
    rt_memcpy(info.ssid.val, AP_SSID, info.ssid.len);
    info.channel = AP_CHANNEL;
    info.security = SECURITY_WPA2_AES_PSK;

    rt_kprintf("[AP] Starting hotspot \"%s\" (ch %d, %s)...\r\n",
               AP_SSID, AP_CHANNEL,
               rt_strlen(AP_PASSWORD) >= 8 ? "WPA2-PSK" : "OPEN");
    rt_err_t aerr = rt_wlan_dev_ap_start((struct rt_wlan_device *)ap_dev,
                                         &info,
                                         AP_PASSWORD, rt_strlen(AP_PASSWORD));
    if (aerr != RT_EOK)
    {
        rt_kprintf("[AP] rt_wlan_dev_ap_start failed! error: %d\r\n", (int)aerr);
    }

    /* 5. 初始化极简 DHCP/ARP 服务器（新增，修复 TX 路径）：
       手机连上后获取 10.10.0.x 地址（网关 10.10.0.1），连接不再卡在"获取 IP"。
       ap_dhcpd_init 会创建 dhcp_tx 轮询发送线程；AP MAC 用 esp_wifi_get_mac 读取。 */
    {
        extern void ap_dhcpd_init(const uint8_t *ap_mac);
        uint8_t ap_mac[6];
        if (esp_wifi_get_mac(WIFI_IF_AP, ap_mac) == ESP_OK)
        {
            ap_dhcpd_init(ap_mac);
        }
        else
        {
            rt_kprintf("[AP] esp_wifi_get_mac failed, dhcpd disabled\r\n");
        }
    }

    /* 6. 保持运行（AP 启动为异步，状态由事件回调打印） */
    while (1)
    {
        rt_thread_mdelay(1000);
    }

    return 0;
#endif
}
