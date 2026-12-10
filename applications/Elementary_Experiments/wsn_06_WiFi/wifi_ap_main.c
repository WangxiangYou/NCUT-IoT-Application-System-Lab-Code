/*********************************
 * ESP32-C6 RT-Thread WiFi 热点应用（实验六：AP 模式节点）
 *
 * 功能：自身作为热点（SoftAP），供外部设备（手机/电脑）扫描并连接；
 *       内置极简 DHCP/ARP 服务器（复用 WIFI_Connection/ap_dhcpd.c），
 *       外部设备连入后自动获取 10.10.0.100+ 地址（网关 10.10.0.1）。
 *
 * 烧录前准备：在下方 AP_SSID / AP_PASSWORD 填入自己的热点名与密码
 * （WPA2-PSK 密码需 >= 8 位；置空则为开放热点）。
 *********************************/

#include <rtthread.h>
#include <rtdevice.h>
#include <string.h>
#include "esp_wifi.h"
#include "esp_private/wifi.h"   /* esp_wifi_internal_tx */

/* ====== 热点参数（烧录前填写） ====== */
#define AP_SSID            "TDY_C6_WiFi"      /* 热点名称（SSID） */
#define AP_PASSWORD        "CHANGE_ME_AP"  /* 热点密码（>=8 位启用 WPA2；空则开放） */
#define AP_CHANNEL         6                   /* 信道 1-13 */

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
    rt_kprintf("[AP] Station disconnected\r\n");
}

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

int main(void)
{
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

    /* 2. 设置 AP 模式 + 注册事件回调 */
    rt_thread_mdelay(1000);
    rt_kprintf("Setting mode AP for device: %s\n", ap_dev->parent.name);
    rt_wlan_set_mode(ap_dev->parent.name, RT_WLAN_AP);
    rt_wlan_register_event_handler(RT_WLAN_EVT_AP_START, ap_start_handler, RT_NULL);
    rt_wlan_register_event_handler(RT_WLAN_EVT_AP_ASSOCIATED, ap_sta_connected_handler, RT_NULL);
    rt_wlan_register_event_handler(RT_WLAN_EVT_AP_DISASSOCIATED, ap_sta_disconnected_handler, RT_NULL);

    /* 3. 配置并启动热点（内部走 drv_wlan_softap：esp_wifi_set_mode(AP)
          + set_config + start） */
    rt_memset(&info, 0, sizeof(info));
    info.ssid.len = (rt_uint8_t)rt_strlen(AP_SSID);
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

    /* 4. 初始化极简 DHCP/ARP 服务器：
          外部设备连入后获取 10.10.0.x 地址（网关 10.10.0.1）；
          ap_dhcpd_init 会创建 dhcp_tx 轮询发送线程。 */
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

    /* 5. 保持运行（AP 启动为异步，状态由事件回调打印） */
    while (1)
    {
        rt_thread_mdelay(1000);
    }

    return 0;
}
