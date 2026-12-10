/*********************************
 * ESP32-C6 RT-Thread WiFi 连接应用（实验六：STA 模式节点）
 *
 * 功能：以 Station 模式连接外部热点（自动扫描），连接成功后保持在线；
 *       关闭 WiFi 省电（WIFI_PS_NONE）保证下行帧实时可达。
 *
 * 烧录前准备：在下方 WIFI_SSID / WIFI_PASSWORD 填入自己的
 * 外部热点名称与密码。
 *********************************/

#include <rtthread.h>
#include <rtdevice.h>
#include <string.h>
#include "esp_wifi.h"

/* ====== 外部热点参数（烧录前填写） ====== */
#define WIFI_SSID          "your_wifi_ID"      /* 外部热点名称 */
#define WIFI_PASSWORD      "your_password"  /* 外部热点密码 */

/* ====== STA 事件回调 ====== */
static void sta_connected_handler(int event, struct rt_wlan_buff *buff, void *parameter)
{
    rt_kprintf("[WIFI] STA CONNECTED to \"%s\" !\r\n", WIFI_SSID);
}

static void sta_connect_fail_handler(int event, struct rt_wlan_buff *buff, void *parameter)
{
    rt_kprintf("[WIFI] STA CONNECT FAILED (ssid \"%s\") !\r\n", WIFI_SSID);
}

static void sta_disconnected_handler(int event, struct rt_wlan_buff *buff, void *parameter)
{
    rt_kprintf("[WIFI] STA DISCONNECTED !\r\n");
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
    rt_device_t wlan_dev;
    rt_err_t cerr = RT_EOK;

    rt_kprintf("Initializing WiFi hardware...\n");
    rt_kprintf("Hello World! Starting WiFi connection...\n");

    /* 1. 查找 STA 设备（wlan0） */
    wlan_dev = wifi_find_device(RT_WLAN_DEVICE_STA_NAME);
    if (wlan_dev == RT_NULL)
    {
        rt_kprintf("Error: WLAN device not found!\n");
        while (1) { rt_thread_mdelay(1000); }
    }

    /* 2. 设置 Station 模式 + 注册事件回调 */
    rt_thread_mdelay(1000);
    rt_kprintf("Setting mode STATION for device: %s\n", wlan_dev->parent.name);
    rt_wlan_set_mode(wlan_dev->parent.name, RT_WLAN_STATION);
    /* 关闭 WiFi 省电——省电期间 AP 会缓存下行帧，表现为下行延迟/丢失；
       WIFI_PS_NONE 保证下行帧实时可达 */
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

    /* 3. 连接外部热点（失败重试 5 次；rt_wlan_connect 内部自动扫描） */
    rt_kprintf("[WIFI] Connecting to \"%s\" ...\r\n", WIFI_SSID);
    cerr = rt_wlan_connect(WIFI_SSID, WIFI_PASSWORD);
    for (int w = 0; w < 5 && cerr != RT_EOK; w++)
    {
        rt_thread_mdelay(3000);
        cerr = rt_wlan_connect(WIFI_SSID, WIFI_PASSWORD);
        rt_kprintf("[WIFI] retry %d -> %d\r\n", w + 1, (int)cerr);
    }
    if (cerr != RT_EOK)
    {
        rt_kprintf("[WIFI] connect failed, stay retrying...\r\n");
        while (1)
        {
            rt_wlan_connect(WIFI_SSID, WIFI_PASSWORD);
            rt_thread_mdelay(5000);
        }
    }

    /* 4. 保持在线 */
    while (1)
    {
        rt_thread_mdelay(1000);
    }

    return 0;
}
