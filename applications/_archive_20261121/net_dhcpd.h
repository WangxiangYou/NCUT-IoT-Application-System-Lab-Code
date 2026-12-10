/*****************************************************************************
 *  帧级 DHCP/ARP 服务器 —— 接口头文件
 *
 *  实现文件沿用 ap_dhcpd.c(参考例程提供, 逻辑已经验证可用, 本次不重写)。
 *  这里只补一个正式的头文件, 让上层不用再写 extern 声明。
 *
 *  为什么 AP 侧必须同时实现 DHCP 和 ARP:
 *    DHCP 只负责"给地址", 客户端拿到 10.10.0.100 之后, 要访问网关 10.10.0.1
 *    (也就是浏览器打开配网页面) 还得先 ARP 问"10.10.0.1 的 MAC 是多少"。
 *    如果只回 DHCP 不应答 ARP, 客户端会一直卡在"正在解析主机", 页面打不开。
 *****************************************************************************/
#ifndef __NET_DHCPD_H__
#define __NET_DHCPD_H__

#include <rtthread.h>

/* 初始化 DHCP/ARP 服务器(会创建发送线程)。ap_mac 传 AP 接口的 MAC。 */
void ap_dhcpd_init(const rt_uint8_t *ap_mac);

/* AP 数据帧入口(弱符号, 由 drivers/drv_wifi.c 的 wifi_ap_receive 调用) */
void ap_dhcpd_rx(void *buffer, rt_uint16_t len);

#endif /* __NET_DHCPD_H__ */
