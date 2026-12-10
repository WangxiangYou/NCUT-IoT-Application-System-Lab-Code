#ifndef WIFI_LOW_LEVEL_H
#define WIFI_LOW_LEVEL_H

#include <stdint.h>
#include <rtthread.h>

// 接收回调类型：buffer=数据, len=长度, eb=ESP缓冲区句柄（必须释放）
typedef void (*wifi_rx_cb_t)(void *buffer, uint16_t len, void *eb);

// 基础接口
int wifi_low_level_init(void);
int wifi_low_level_tx(void *buffer, uint16_t len);
void wifi_low_level_register_rx(wifi_rx_cb_t handler);

#endif