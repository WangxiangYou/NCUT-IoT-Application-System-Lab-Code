/*****************************************************************************
 *  WiFi 驱动封装层 —— 头文件
 *
 *  设计目的:
 *    把 rt_wlan_* 与 esp_wifi_* 的调用全部收在这一个模块里。三个应用(AP/STA/配网)
 *    只跟本模块打交道, 不直接碰 rt_wlan 句柄和设备名, 将来换平台只改这里。
 *
 *  注意: 文件名用 wifi_drv 而不是 drv_wifi ——  BSP 里已经有 drivers/drv_wifi.c,
 *        重名会让人误以为要改驱动, 也容易在构建里混淆。
 *****************************************************************************/
#ifndef __WIFI_DRV_H__
#define __WIFI_DRV_H__

#include <rtthread.h>

/* 应用关心的事件(由本模块把 rt_wlan 的十来种事件归并成这 6 种) */
typedef enum
{
    WIFI_EVT_AP_STARTED = 0,    /* 热点启动完成 */
    WIFI_EVT_AP_STA_JOIN,       /* 有设备连上热点(参数 = MAC 字符串) */
    WIFI_EVT_AP_STA_LEAVE,      /* 有设备断开 */
    WIFI_EVT_STA_CONNECTED,     /* 连上外部热点(参数 = SSID) */
    WIFI_EVT_STA_FAIL,          /* 连接失败(参数 = SSID) */
    WIFI_EVT_STA_LOST,          /* 连接断开 */
} wifi_evt_t;

typedef void (*wifi_evt_cb_t)(wifi_evt_t evt, const char *arg);

/* 初始化: 查找 wlan0/wlan1 设备、注册事件、关闭省电。
 * 必须在任何 start/connect 之前调用一次。 */
rt_err_t wifi_drv_init(void);

/* 注册应用层事件回调(只允许一个, 后注册的覆盖先注册的) */
void wifi_drv_set_evt_cb(wifi_evt_cb_t cb);

/* AP 模式: 启动热点(ssid/pwd/channel), pwd 传 NULL 或空串则开开放热点 */
rt_err_t wifi_drv_ap_start(const char *ssid, const char *pwd, int channel);
rt_err_t wifi_drv_ap_stop(void);

/* STA 模式: 连接外部热点(内部自动扫描), 带重试 */
rt_err_t wifi_drv_sta_connect(const char *ssid, const char *pwd);
rt_err_t wifi_drv_sta_disconnect(void);

/* 取 AP 的 MAC(配网/DHCP 服务器需要) */
rt_err_t wifi_drv_get_ap_mac(rt_uint8_t mac[6]);

/* 当前是否已连上外部热点 */
rt_bool_t wifi_drv_sta_is_connected(void);

/* ================= 编程练习 (4)：可观测性与低功耗（2026-11-17） =================
 * 三个能力都只读/只写 WiFi 运行参数，不参与模式状态机，失败只返回错误码。
 * 头文件不暴露 ESP-IDF 类型（公共约定），wifi_ps_type_t 用等级号映射。 */

/* 一个 AP 客户端：只保留演示需要的 MAC 与信号强度 */
typedef struct
{
    rt_uint8_t mac[6];
    rt_int8_t  rssi;        /* dBm，负值 */
} wifi_client_t;

/* 省电等级：与 ESP-IDF wifi_ps_type_t 的取值一一对应（0/1/2） */
#define WIFI_DRV_PS_NONE        0   /* 关闭省电：收包最及时，本工程默认 */
#define WIFI_DRV_PS_MIN_MODEM   1   /* 每个 DTIM 周期醒来收 beacon */
#define WIFI_DRV_PS_MAX_MODEM   2   /* 按 listen_interval 醒来，最省电、延迟最大 */

/* 设置省电等级并保存；返回 RT_EOK 仅代表调用成功，实际生效用 get 回读 */
rt_err_t wifi_drv_set_ps(int level);

/* 回读实际生效等级（esp_wifi_get_ps）；-1 = WiFi 尚未初始化 */
int wifi_drv_get_ps(void);

/* 重新下发已保存的等级：上电 init 时 WiFi 可能未就绪（0x3001），
 * 连接成功后由 wifi_app 再调一次，保证等级真正落地。 */
rt_err_t wifi_drv_apply_ps(void);

/* STA 已连接时取自身到 AP 的 RSSI（dBm）；未连接返回 -RT_ERROR */
int wifi_drv_sta_get_rssi(int *rssi);

/* AP 模式下取已连接客户端列表，返回个数（<=max），失败返回负错误码。
 * 只在 AP/NEXT 模式调用（否则底层返回 ESP_ERR_WIFI_MODE）。 */
int wifi_drv_ap_get_clients(wifi_client_t *out, int max);

#endif /* __WIFI_DRV_H__ */
