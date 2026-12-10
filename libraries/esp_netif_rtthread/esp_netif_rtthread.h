// components/esp_netif_rtthread/esp_netif_rtthread.h
// 创建RT-Thread版本的netif抽象

#ifndef ESP_NETIF_RTTHREAD_H
#define ESP_NETIF_RTTHREAD_H

#include <rtthread.h>
#include <netif/ethernetif.h>  // RT-Thread网卡接口

#ifdef __cplusplus
extern "C" {
#endif

// 网卡状态回调类型
typedef enum {
    ESP_NETIF_EVENT_START,
    ESP_NETIF_EVENT_STOP,
    ESP_NETIF_EVENT_CONNECTED,
    ESP_NETIF_EVENT_DISCONNECTED,
    ESP_NETIF_EVENT_GOT_IP,
    ESP_NETIF_EVENT_LOST_IP,
} esp_netif_event_t;

typedef void (*esp_netif_callback_t)(esp_netif_event_t event, void *ctx);

// 简化的netif结构体，对接RT-Thread eth_device
typedef struct esp_netif_rtthread {
    struct eth_device parent;           // 继承RT-Thread网卡设备
    char name[RT_NAME_MAX];
    
    // WiFi特定配置
    wifi_interface_t wifi_if;           // STA或AP
    
    // 回调
    esp_netif_callback_t event_cb;
    void *event_ctx;
    
    // 状态
    rt_bool_t is_up;
    rt_uint8_t mac_addr[6];
    
} esp_netif_rtthread_t;

// API接口
esp_err_t esp_netif_rtthread_init(void);
esp_netif_rtthread_t* esp_netif_create_default_wifi_sta(void);
esp_netif_rtthread_t* esp_netif_create_default_wifi_ap(void);

// 数据包收发（直接对接RT-Thread）
rt_err_t esp_netif_input(esp_netif_rtthread_t *netif, void *buffer, rt_uint16_t len);
rt_err_t esp_netif_output(esp_netif_rtthread_t *netif, struct pbuf *p);

#ifdef __cplusplus
}
#endif

#endif