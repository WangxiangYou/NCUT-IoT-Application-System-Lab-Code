/*****************************************************************************
 *  WiFi 驱动封装层 —— 实现文件
 *
 *  只依赖 RT-Thread 的 rt_wlan 设备框架 + ESP-IDF 的 esp_wifi(省电/MAC)。
 *  所有 rt_wlan 事件在这里统一转换成本模块的 wifi_evt_t, 再回调给应用。
 *****************************************************************************/
#include <rtthread.h>
#include <rtdevice.h>
#include <string.h>

#include "esp_wifi.h"
#include "exp3_cfg.h"      /* EXP3_PRINT：与实验三公共打印锁串行 */
#include "wifi_cfg.h"
#include "wifi_drv.h"

static wifi_evt_cb_t s_cb = RT_NULL;
static rt_bool_t     s_inited = RT_FALSE;
static volatile rt_bool_t s_sta_connected = RT_FALSE;

/* 编程练习 (4)：省电等级。默认 NONE——本实验要收 DHCP/HTTP 请求，
 * 省电会缓存下行单播帧导致延迟/丢包（原 init 里写死 WIFI_PS_NONE 的同一理由）。
 * 上电时 esp_wifi 可能尚未 init 完（0x3001），所以这里只保存等级，
 * 真正下发由 wifi_drv_apply_ps() 在 init 和 STA 连接成功后各做一次。 */
static int s_ps_level = WIFI_DRV_PS_NONE;

static void notify(wifi_evt_t evt, const char *arg)
{
    if (s_cb != RT_NULL)
    {
        s_cb(evt, arg);
    }
}

/* ---------------- rt_wlan 事件 -> 本模块事件 ---------------- */
static void on_ap_start(int event, struct rt_wlan_buff *buff, void *param)
{
    (void)event; (void)buff; (void)param;
    notify(WIFI_EVT_AP_STARTED, RT_NULL);
}

static void on_ap_associated(int event, struct rt_wlan_buff *buff, void *param)
{
    char mac[18] = "unknown";
    struct rt_wlan_info *info = (buff != RT_NULL) ? (struct rt_wlan_info *)buff->data : RT_NULL;

    (void)event; (void)param;
    if (info != RT_NULL)
    {
        rt_snprintf(mac, sizeof(mac), "%02x:%02x:%02x:%02x:%02x:%02x",
                    info->bssid[0], info->bssid[1], info->bssid[2],
                    info->bssid[3], info->bssid[4], info->bssid[5]);
    }
    notify(WIFI_EVT_AP_STA_JOIN, mac);
}

static void on_ap_disassociated(int event, struct rt_wlan_buff *buff, void *param)
{
    (void)event; (void)buff; (void)param;
    notify(WIFI_EVT_AP_STA_LEAVE, RT_NULL);
}

static void on_sta_connected(int event, struct rt_wlan_buff *buff, void *param)
{
    struct rt_wlan_info *info = (buff != RT_NULL) ? (struct rt_wlan_info *)buff->data : RT_NULL;
    char ssid[33] = {0};

    (void)event; (void)param;
    if (info != RT_NULL)
    {
        rt_uint8_t n = info->ssid.len;
        if (n > 32) n = 32;
        rt_memcpy(ssid, info->ssid.val, n);
    }
    s_sta_connected = RT_TRUE;
    notify(WIFI_EVT_STA_CONNECTED, ssid);
}

static void on_sta_fail(int event, struct rt_wlan_buff *buff, void *param)
{
    (void)event; (void)buff; (void)param;
    s_sta_connected = RT_FALSE;
    notify(WIFI_EVT_STA_FAIL, RT_NULL);
}

static void on_sta_disconnected(int event, struct rt_wlan_buff *buff, void *param)
{
    (void)event; (void)buff; (void)param;
    s_sta_connected = RT_FALSE;
    notify(WIFI_EVT_STA_LOST, RT_NULL);
}

/* ---------------- 对外接口 ---------------- */
void wifi_drv_set_evt_cb(wifi_evt_cb_t cb)
{
    s_cb = cb;
}

/* 等设备注册完成: drv_wifi.c 的初始化是异步的, 上电后要等一会儿 */
static rt_device_t wait_device(const char *name)
{
    rt_device_t dev = RT_NULL;
    int i;

    for (i = 0; i < 20; i++)
    {
        dev = rt_device_find(name);
        if (dev != RT_NULL)
        {
            return dev;
        }
        rt_thread_mdelay(500);
    }
    return RT_NULL;
}

rt_err_t wifi_drv_init(void)
{
    rt_device_t sta_dev, ap_dev;

    if (s_inited)
    {
        return RT_EOK;
    }

    sta_dev = wait_device(RT_WLAN_DEVICE_STA_NAME);
    ap_dev  = wait_device(RT_WLAN_DEVICE_AP_NAME);
    if (sta_dev == RT_NULL || ap_dev == RT_NULL)
    {
        EXP3_PRINT("[WIFI] wlan device not found (sta=%p ap=%p)\r\n", sta_dev, ap_dev);
        return -RT_ERROR;
    }

    /* 关闭省电: 省电模式下 AP 会缓存下行单播帧, 表现为下行延迟大/丢包。
     * 本实验要收 DHCP 和 HTTP 请求, 必须关掉。
     * 2026-11-17：改为走统一的等级接口（默认仍是 NONE），这样 wmode ps 的
     * 设置不会在下次 init 时被这里覆盖；0x3001 由连接成功后的 apply 兜底。 */
    if (wifi_drv_apply_ps() == RT_EOK)
    {
        EXP3_PRINT("[WIFI] power save level=%d (0=none 1=min 2=max)\r\n", s_ps_level);
    }
    else
    {
        EXP3_PRINT("[WIFI] apply power save level=%d failed (WiFi not ready, "
                   "will retry after connect)\r\n", s_ps_level);
    }

    rt_wlan_register_event_handler(RT_WLAN_EVT_AP_START,          on_ap_start,          RT_NULL);
    rt_wlan_register_event_handler(RT_WLAN_EVT_AP_ASSOCIATED,     on_ap_associated,     RT_NULL);
    rt_wlan_register_event_handler(RT_WLAN_EVT_AP_DISASSOCIATED,  on_ap_disassociated,  RT_NULL);
    rt_wlan_register_event_handler(RT_WLAN_EVT_STA_CONNECTED,     on_sta_connected,     RT_NULL);
    rt_wlan_register_event_handler(RT_WLAN_EVT_STA_CONNECTED_FAIL, on_sta_fail,         RT_NULL);
    rt_wlan_register_event_handler(RT_WLAN_EVT_STA_DISCONNECTED,  on_sta_disconnected,  RT_NULL);

    s_inited = RT_TRUE;
    return RT_EOK;
}

rt_err_t wifi_drv_ap_start(const char *ssid, const char *pwd, int channel)
{
    rt_device_t dev;
    struct rt_wlan_info info;
    rt_size_t len;

    if (ssid == RT_NULL)
    {
        return -RT_EINVAL;
    }

    dev = rt_device_find(RT_WLAN_DEVICE_AP_NAME);
    if (dev == RT_NULL)
    {
        return -RT_ERROR;
    }

    rt_wlan_set_mode(dev->parent.name, RT_WLAN_AP);

    rt_memset(&info, 0, sizeof(info));
    len = rt_strlen(ssid);
    if (len > RT_WLAN_SSID_MAX_LENGTH)
    {
        len = RT_WLAN_SSID_MAX_LENGTH;
    }
    info.ssid.len = (rt_uint8_t)len;
    rt_memcpy(info.ssid.val, ssid, len);
    info.channel  = (rt_int8_t)channel;
    info.security = (pwd != RT_NULL && rt_strlen(pwd) >= 8)
                    ? SECURITY_WPA2_AES_PSK : SECURITY_OPEN;

    return rt_wlan_dev_ap_start((struct rt_wlan_device *)dev, &info,
                                (pwd != RT_NULL) ? pwd : "",
                                (pwd != RT_NULL) ? (int)rt_strlen(pwd) : 0);
}

rt_err_t wifi_drv_ap_stop(void)
{
    rt_device_t dev = rt_device_find(RT_WLAN_DEVICE_AP_NAME);

    if (dev == RT_NULL)
    {
        return -RT_ERROR;
    }
    return rt_wlan_dev_ap_stop((struct rt_wlan_device *)dev);
}

rt_err_t wifi_drv_sta_connect(const char *ssid, const char *pwd)
{
    rt_device_t dev;

    if (ssid == RT_NULL || ssid[0] == 0)
    {
        return -RT_EINVAL;
    }

    dev = rt_device_find(RT_WLAN_DEVICE_STA_NAME);
    if (dev == RT_NULL)
    {
        return -RT_ERROR;
    }
    rt_wlan_set_mode(dev->parent.name, RT_WLAN_STATION);

    /* 2026-11-13 环境移植修复：删掉这里的 5 次同步重试。
     * 原实现每次 rt_wlan_connect() 最多等 RT_WLAN_CONNECT_WAIT_MS(10s)，
     * 加 4 次 3s 间隔，最坏阻塞 wifi_mgr 线程 62s，期间邮箱收不到 wmode 命令。
     * BSP 修复后驱动在连接失败/主动断开时会如实上报 CONNECT_FAIL / DISCONNECT，
     * rt_wlan_connect() 与 rt_wlan_disconnect() 都能立即返回，
     * 因此重连统一收敛到 wifi_app_poll() 的 10s 定时轮询（有上限、可被打断）。 */
    return rt_wlan_connect(ssid, (pwd != RT_NULL) ? pwd : "");
}

rt_err_t wifi_drv_sta_disconnect(void)
{
    s_sta_connected = RT_FALSE;
    return rt_wlan_disconnect();
}

rt_err_t wifi_drv_get_ap_mac(rt_uint8_t mac[6])
{
    if (esp_wifi_get_mac(WIFI_IF_AP, mac) != ESP_OK)
    {
        return -RT_ERROR;
    }
    return RT_EOK;
}

rt_bool_t wifi_drv_sta_is_connected(void)
{
    return s_sta_connected;
}

/* ================= 编程练习 (4)：省电 / RSSI / 客户端列表 ================= */

rt_err_t wifi_drv_set_ps(int level)
{
    esp_err_t err;

    if (level < WIFI_DRV_PS_NONE || level > WIFI_DRV_PS_MAX_MODEM)
    {
        return -RT_EINVAL;
    }

    s_ps_level = level;                 /* 先记住，失败也能在下次 apply 重试 */
    err = esp_wifi_set_ps((wifi_ps_type_t)level);
    if (err != ESP_OK)
    {
        /* 常见 0x3001 = ESP_ERR_WIFI_NOT_INIT：上电时序太早，属已知现象 */
        return -RT_ERROR;
    }
    return RT_EOK;
}

int wifi_drv_get_ps(void)
{
    wifi_ps_type_t type;

    if (esp_wifi_get_ps(&type) != ESP_OK)
    {
        return -1;
    }
    return (int)type;
}

rt_err_t wifi_drv_apply_ps(void)
{
    return wifi_drv_set_ps(s_ps_level);
}

int wifi_drv_sta_get_rssi(int *rssi)
{
    if (rssi == RT_NULL)
    {
        return -RT_EINVAL;
    }
    /* 未连接时底层返回 ESP_ERR_WIFI_NOT_CONNECT */
    if (esp_wifi_sta_get_rssi(rssi) != ESP_OK)
    {
        return -RT_ERROR;
    }
    return RT_EOK;
}

int wifi_drv_ap_get_clients(wifi_client_t *out, int max)
{
    wifi_sta_list_t list;
    int i, n;

    if (out == RT_NULL || max <= 0)
    {
        return -RT_EINVAL;
    }

    /* 非 AP 模式返回 ESP_ERR_WIFI_MODE；列表结构体在栈上（约 124 B），
     * 由 wifi_mgr 线程的 status 路径使用，不占静态区（DRAM 仅剩 112 B）。 */
    if (esp_wifi_ap_get_sta_list(&list) != ESP_OK)
    {
        return -RT_ERROR;
    }

    n = (int)list.num;
    if (n > max)
    {
        n = max;
    }
    for (i = 0; i < n; i++)
    {
        rt_memcpy(out[i].mac, list.sta[i].mac, sizeof(out[i].mac));
        out[i].rssi = list.sta[i].rssi;
    }
    return n;
}
