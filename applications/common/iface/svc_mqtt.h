/*****************************************************************************
 *  服务接口 —— MQTT 客户端
 *
 *  一、为什么它是第三族（设备类型 / 运行 / 服务）
 *  设备类型接口回答"有什么硬件、能干什么"；运行接口回答"怎么跑"。
 *  MQTT 客户端两者都不是：它不碰引脚，也不建线程/IPC，它是**跑在网络设备
 *  之上的应用协议**。硬塞进任一族都会让那一族的定义变模糊：
 *    - 塞进设备族，就得为它编一套没有硬件对应的 ops；
 *    - 塞进运行族，就得让"线程/日志"这层去认识 MQTT 报文格式。
 *  所以单列"服务接口族"。目前只有它一个成员，但边界清晰比"凑成两类"重要。
 *
 *  二、它依赖谁、不依赖谁
 *  依赖：net_port（取 L3 信息、发帧、字节序/校验和）
 *  不依赖：net_sta（换任何网络设备都不影响本组件）
 *  不依赖：任何传感器、任何线程设施
 *
 *  三、线程模型
 *  本组件**不建线程**。connect/publish/poll 都是调用方主循环里同步调用：
 *    - connect 会阻塞到 CONNACK 或超时（最坏约 13 s），
 *    - publish 会阻塞到 TCP ACK 或重传耗尽，
 *    - poll 非阻塞，负责 keepalive 判定与下行回调。
 *  不建线程是为了让"谁在什么时候访问网络"完全由 app 决定，
 *  而不是又出现一条谁也说不清优先级的后台线程。
 *****************************************************************************/
#ifndef __SVC_MQTT_H__
#define __SVC_MQTT_H__

#include <rtthread.h>

typedef struct
{
    rt_uint32_t server_ip;      /* 网络序 */
    rt_uint16_t server_port;    /* 通常是 1883 */
    const char *client_id;
    const char *username;       /* 允许 RT_NULL（匿名） */
    const char *password;       /* 允许 RT_NULL */
    rt_uint16_t keepalive_s;    /* CONNECT 里的 keepalive，建议 30~60 */
} mqtt_cfg_t;

/* 下行消息回调。topic 与 payload 均为以 '\0' 结尾的字符串，
 * 在收帧上下文被调用——回调内不得阻塞、不得打印（只应转存/投递）。 */
typedef void (*mqtt_down_fn)(const char *topic, const char *payload);

/* 保存配置并复位内部状态。不联网。可重复调用（换 broker 时用）。 */
rt_err_t mqtt_init(const mqtt_cfg_t *cfg);

/* 注册下行回调。RT_NULL 表示不关心下行。 */
rt_err_t mqtt_set_downlink_cb(mqtt_down_fn cb);

/* 覆盖两条下行订阅主题（须在 mqtt_connect 之前调用）。
 * 默认 ThingsCloud：command/send/+ 与 attributes/push。
 * ThingsPanel 需设为 devices/command/<device_number>/+ 与
 * devices/attributes/set/<device_number>/+。字符串会被拷贝，调用方栈变量可用。 */
rt_err_t mqtt_set_subscribe_topics(const char *cmd_topic, const char *att_topic);

/* 建立 TCP + MQTT 会话（阻塞）。成功返回 RT_EOK。
 * 失败原因分得清：-RT_EIO 表示 L3 未就绪（没 IP 或没网关 MAC），
 * -RT_ETIMEOUT 表示 SYN-ACK 或 CONNACK 没等到。 */
rt_err_t mqtt_connect(void);

/* 发布一条 QoS0 消息（阻塞到 TCP ACK 或重传耗尽）。 */
rt_err_t mqtt_publish(const char *topic, const char *payload);

/* 非阻塞发布（QoS0 fire-and-forget）：构造并发帧后立即返回，不等 TCP ACK、
 * 不做组件内重传。适用于调用方自己维护补传缓存的场景——本工程 Proj2 固件的
 * 保连 MQTT 线程用它，避免一次发布把高优先级线程占住 5×3 s = 15 s。
 * 返回 RT_EOK 表示帧已交给 net_port_tx；-RT_EINVAL 参数错；-RT_ERROR 未连接
 * 或底层发送失败。序号照常推进；确认/丢包由应用层补传与重连流程兜底。 */
rt_err_t mqtt_publish_nb(const char *topic, const char *payload);

/* 带重试参数的发布：retry 次，每次最多等 ack_wait_ms。
 * 补传等"链路可能刚刚恢复/仍不稳"的场景用更小的值，
 * 避免一次发布把调用方主循环占满（默认参数最坏 5×3 s = 15 s）。 */
rt_err_t mqtt_publish_ex(const char *topic, const char *payload,
                         rt_uint32_t retry, rt_uint32_t ack_wait_ms);

/* 链路层已断开（WiFi 掉线、换网）：立即把 MQTT 会话标记为不可用。
 * 不做这一步，s_link 会一直停在 UP：上层因此判断"不需要重连"，
 * 同时还会在已失效的 TCP 上反复发布，直到 keepalive 超时
 * （本工程 2×60 s = 120 s）才恢复，表现为"网络早回来了但一直发不出去"。 */
void mqtt_mark_down(void);

/* 周期调用（建议 20~50 ms）。负责：发累积 ACK、keepalive 判定。
 * 返回 RT_EOK 表示会话仍健康；-RT_ERROR 表示已断开，需重新 connect。
 * （RT-Thread 没有 RT_ENOTCONN，"未连接"统一用 -RT_ERROR 表达。） */
rt_err_t mqtt_poll(void);

/* 当前是否处于已连接状态。 */
rt_bool_t mqtt_is_up(void);

/* 诊断快照：收帧计数与端口不匹配计数。定位"TCP 通了但收不到 CONNACK"用。 */
typedef struct
{
    rt_uint32_t rx_tcp;         /* 目的端口匹配本连接的帧数 */
    rt_uint32_t rx_mismatch;    /* IP 匹配但端口不匹配（重连换端口的典型症状） */
    rt_uint32_t connect_fails;  /* 连续建连失败次数 */
} mqtt_diag_t;

void mqtt_get_diag(mqtt_diag_t *out);

#endif /* __SVC_MQTT_H__ */
