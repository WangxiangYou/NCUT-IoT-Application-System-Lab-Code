/*****************************************************************************
 *  net_port —— WiFi 数据面端口（组件内部接口，不对外暴露给 app）
 *
 *  一、为什么必须有这一层
 *  BSP 的 drivers/drv_wifi.c 用弱符号 sta_netif_rx() 把收到的每一帧交给应用，
 *  全固件只能有**一个**定义。而现在的下行帧至少有三个消费者：
 *      ARP          —— 解析网关 MAC
 *      DHCP 客户端   —— UDP 目的端口 68
 *      TCP/MQTT     —— 目的端口 = 本地动态端口
 *  如果 net_sta 和 mqtt_client 各自定义 sta_netif_rx，链接直接冲突；
 *  如果都指望对方，就没有人收帧。
 *  所以由 net_port 独占这个符号，按"以太网类型 -> IP 协议 -> 目的端口"
 *  分发给注册过的消费者。
 *
 *  二、为什么分发只做粗过滤
 *  目的端口由消费者自己判断更可靠：
 *    - DHCP 关心的是**源端口** 67（服务器回包），不是目的端口 68；
 *    - TCP 的本地端口每次重连都变，注册表若写死端口就得反复更新，容易出现
 *      "注册了旧端口、新连接收不到包"这类难查的问题。
 *  因此允许用 NET_PORT_ANY_PORT 注册（只按协议号分流），细过滤留给消费者。
 *
 *  三、TX 的路径
 *  走 esp_wifi_internal_tx()，这是 kb/facts/capabilities.md 记录的
 *  "ops->wlan_send_raw_frame 缺失"导致的必要破例；私有 API 只出现在本文件，
 *  接口层与设备组件都不接触 esp_wifi 类型。
 *
 *  四、RX 缓冲的释放
 *  BSP 的 wifi_sta_receive() 在调用 sta_netif_rx() 之后自己调用
 *  esp_wifi_internal_free_rx_buffer(eb)（drv_wifi.c:178）。本层**不得**再释放，
 *  也不得长期持有 buffer 指针——回调返回后该内存即失效。
 *****************************************************************************/
#ifndef __NET_PORT_H__
#define __NET_PORT_H__

#include <rtthread.h>

/* IP 协议号。不引入 netdb.h，避免为一个常量把整个网络头拖进来。 */
#define NET_PORT_PROTO_TCP      6u
#define NET_PORT_PROTO_UDP      17u

/* 通配目的端口：只按协议号分流，端口过滤由消费者自己做。 */
#define NET_PORT_ANY_PORT       0u

/* IP 帧回调：ip 指向 IP 头首字节（不含以太网头），ip_len 为 IP 部分长度。
 * 返回 RT_TRUE 表示已消费（当前实现不据此做后续分发，保留给将来多消费者场景）。 */
typedef rt_bool_t (*net_port_ip_fn)(const rt_uint8_t *ip, rt_size_t ip_len);

/* ARP 帧回调：arp 指向 ARP 头首字节，arp_len 为 ARP 部分长度。 */
typedef rt_bool_t (*net_port_arp_fn)(const rt_uint8_t *arp, rt_size_t arp_len);

/* 初始化。wifi_if 取 WIFI_IF_STA / WIFI_IF_AP（esp_wifi_types.h）。
 * 幂等：重复调用只返回 RT_EOK，不重复初始化——装配阶段 net_sta 与
 * net_ap 互斥，正常也只会被调一次。 */
rt_err_t net_port_init(rt_uint8_t wifi_if);

/* 注册 IP 帧消费者。tag 只用于日志（谁注册的）。
 * 同一 (proto, fn) 重复注册视为幂等，返回 RT_EOK。
 * 表满返回 -RT_EFULL —— 不静默丢弃，否则会出现"注册了但收不到"的排查地狱。 */
rt_err_t net_port_rx_register(rt_uint8_t proto, rt_uint16_t dport,
                              const char *tag, net_port_ip_fn fn);

/* 注册 ARP 消费者。只有一个槽位，重复注册后覆盖（ARP 解析天然单实例）。 */
rt_err_t net_port_arp_register(const char *tag, net_port_arp_fn fn);

/* 发送一帧完整以太网帧（含 14 字节头）。 */
rt_err_t net_port_tx(const rt_uint8_t *frame, rt_size_t len);

/* ==========================================================================
 *  L3 信息通道
 *
 *  为什么需要：mqtt_client 组 TCP 帧时必须知道「本机 IP」与「网关 MAC」
 *  （MAC 用作以太网目的地址）。这两个值是 net_sta 在 DHCP/ARP 过程中得到的。
 *  若让 mqtt_client 直接 include net_sta 的头并调用其函数，就形成
 *  "客户端依赖客户端"——换个网络设备（比如以后上蜂窝）就得改 mqtt_client。
 *  放在 net_port 是合理的：它本来就是两者共同的底层数据面。
 *
 *  写者只有网络设备组件（net_sta / net_ap），读者是协议客户端。
 *  读写都不在中断上下文，普通结构体拷贝即可。
 * ========================================================================== */
typedef struct
{
    rt_uint32_t ip;         /* 本机 IP，网络序 */
    rt_uint32_t gw;         /* 网关 IP，网络序 */
    rt_uint8_t  gw_mac[6];  /* 网关 MAC（ARP 解析结果） */
    rt_bool_t   gw_mac_ok;  /* MAC 是否有效；FALSE 时不得用于组帧 */
} net_l3_t;

void      net_port_set_l3(const net_l3_t *l3);
rt_err_t  net_port_get_l3(net_l3_t *out);

/* 远端 MAC 解析（同网段直连用，由 net_sta 驱动 ARP，独立于 L3 保存） */
void      net_port_request_peer(rt_uint32_t ip);   /* 请求解析；异步 */
rt_uint32_t net_port_get_peer_req(void);           /* 当前请求的 IP，0=无 */
void      net_port_set_peer_mac(const rt_uint8_t *mac);
rt_bool_t net_port_get_peer_mac(rt_uint32_t ip, rt_uint8_t *out);

/* 取当前接口 MAC。未连接/未起热点时可能返回 -RT_ERROR，调用方应容错。 */
rt_err_t net_port_get_mac(rt_uint8_t mac[6]);

/* ==========================================================================
 *  字节序与校验和工具
 *
 *  为什么要放在这里而不是各消费者各写一份：
 *  DHCP（net_sta）要 IP/UDP 校验和，TCP/MQTT（mqtt_client）要 IP/TCP 校验和，
 *  两者都会用到同一套大端读写。历史实现里 mqtt_main.c 同时持有 rd32/wr32/
 *  ip_checksum/tcp_checksum/udp_checksum 五个函数，抽成客户端时必然要么复制、
 *  要么制造一条"客户端依赖客户端"的怪关系。放在数据面端口是它们共同的底层，
 *  依赖方向自然。
 *
 *  全部按大端（网络序）读写，与主机字节序无关。
 * ========================================================================== */

rt_uint16_t net_port_rd16(const rt_uint8_t *p);
rt_uint32_t net_port_rd32(const rt_uint8_t *p);
void        net_port_wr16(rt_uint8_t *p, rt_uint16_t v);
void        net_port_wr32(rt_uint8_t *p, rt_uint32_t v);

/* 通用 16 位反码和校验。data 为大端字节流，len 为字节数。 */
rt_uint16_t net_port_csum(const rt_uint8_t *data, rt_size_t len);

/* L4 校验和（含伪头）。ip 指向 IP 头首字节，l4 指向 TCP/UDP 头首字节，
 * proto 取 NET_PORT_PROTO_TCP / NET_PORT_PROTO_UDP。
 * 返回的 0 值对 UDP 需要调用方填 0xFFFF（RFC 768），对 TCP 则原样使用。 */
rt_uint16_t net_port_csum_l4(const rt_uint8_t *ip, const rt_uint8_t *l4,
                             rt_size_t l4_len, rt_uint8_t proto);

#endif /* __NET_PORT_H__ */
