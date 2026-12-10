// components/esp_netif_rtthread/esp_netif_rtthread.c

#include "esp_netif_rtthread.h"
#include <rtdevice.h>

// 注册到RT-Thread的设备操作
static rt_err_t rt_wifi_init(struct eth_device *dev)
{
    return RT_EOK;
}

static rt_err_t rt_wifi_open(struct eth_device *dev, rt_uint16_t oflag)
{
    return RT_EOK;
}

static rt_err_t rt_wifi_close(struct eth_device *dev)
{
    return RT_EOK;
}

// 关键：从RT-Thread协议栈接收数据，发送到WiFi
static rt_err_t rt_wifi_tx(struct eth_device *dev, struct pbuf *p)
{
    esp_netif_rtthread_t *wifi_netif = (esp_netif_rtthread_t *)dev;
    
    // 调用ESP-IDF的底层发送函数
    // 绕过esp_wifi_internal_tx，直接调用更底层的接口
    return esp_wifi_tx(wifi_netif->wifi_if, p->payload, p->tot_len, false);
}

// WiFi底层接收到数据，调用此函数上传到RT-Thread
rt_err_t esp_netif_input(esp_netif_rtthread_t *netif, void *buffer, rt_uint16_t len)
{
    struct pbuf *p;
    
    // 分配pbuf
    p = pbuf_alloc(PBUF_RAW, len, PBUF_POOL);
    if (p == NULL) return RT_ENOMEM;
    
    // 拷贝数据
    pbuf_take(p, buffer, len);
    
    // 提交给RT-Thread协议栈
    return netif->parent.linkoutput(&netif->parent, p);
}

esp_netif_rtthread_t* esp_netif_create_default_wifi_sta(void)
{
    esp_netif_rtthread_t *netif = rt_malloc(sizeof(esp_netif_rtthread_t));
    if (!netif) return NULL;
    
    rt_memset(netif, 0, sizeof(*netif));
    
    // 初始化RT-Thread网卡设备
    netif->parent.parent.init = rt_wifi_init;
    netif->parent.parent.open = rt_wifi_open;
    netif->parent.parent.close = rt_wifi_close;
    netif->parent.eth_tx = rt_wifi_tx;
    netif->parent.eth_rx = NULL; // 轮询或中断接收
    
    rt_strncpy(netif->parent.parent.name, "w0", RT_NAME_MAX);
    netif->parent.parent.type = RT_Device_Class_NetIf;
    
    // 注册到RT-Thread
    eth_device_init(&netif->parent, "w0");
    
    netif->wifi_if = WIFI_IF_STA;
    
    return netif;
}