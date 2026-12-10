/*****************************************************************************
 *  帧级 HTTP 配网服务器 —— 头文件
 *
 *  本 BSP 没有 lwIP, 所以这里在以太网帧之上自己实现最小 TCP + HTTP:
 *    - 监听 80 端口, 处理 SYN / PSH+ACK / FIN 三种关键状态
 *    - 浏览器 GET / 返回配网表单页面
 *    - 浏览器 POST / 提交 ssid=xxx&password=yyy, 做 URL 解码后回调给应用
 *
 *  数据入口: drv_wifi.c 的 wifi_ap_receive() 会把 AP 收到的帧分发给弱符号
 *            ap_http_rx(), 本模块实现该符号。
 *****************************************************************************/
#ifndef __NET_HTTPD_H__
#define __NET_HTTPD_H__

#include <rtthread.h>

/* 收到配网表单后的回调(ssid/pwd 已做过 URL 解码) */
typedef void (*httpd_saved_cb_t)(const char *ssid, const char *pwd);

/* 初始化: 记录 AP 的 MAC(构造回包用) 与回调 */
void httpd_init(const rt_uint8_t ap_mac[6], httpd_saved_cb_t cb);

#endif /* __NET_HTTPD_H__ */
