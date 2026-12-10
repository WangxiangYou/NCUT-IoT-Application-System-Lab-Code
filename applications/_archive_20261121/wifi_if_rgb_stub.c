/*****************************************************************************
 * MQTT 工程专用的 RGB 空实现
 *
 * 实验四分支编译真实 common/driver/drv_rgb.c；MQTT 分支不需要板载 RGB，
 * 又必须满足 common/thread/wifi_app.c 对 rgb_* 的链接需求，故用本文件代替。
 *****************************************************************************/
#include <rtthread.h>
#include "drv_rgb.h"

rt_err_t rgb_init(void)                 { return RT_EOK; }
void rgb_off(void)                      { }
void rgb_show_client_count(int clients) { (void)clients; }
void rgb_show_rssi(int rssi)            { (void)rssi; }
