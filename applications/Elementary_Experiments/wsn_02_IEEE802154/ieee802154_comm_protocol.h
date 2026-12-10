/**
 * @file ieee802154_comm_protocol.h
 * @brief IEEE 802.15.4 多节点通信实验系统 - 协议层头文件
 * 
 * 本协议层提供基于IEEE 802.15.4 MAC层的通信能力，支持：
 * - 单播（Unicast）
 * - 广播（Broadcast）
 * - 组播（Multicast）
 * - 双向通信（请求-响应）
 */

#ifndef IEEE802154_COMM_PROTOCOL_H_
#define IEEE802154_COMM_PROTOCOL_H_

#include <stdint.h>
#include <stdbool.h>
#include "rtthread.h"

#ifdef __cplusplus
extern "C" {
#endif

/*===========================================================================*/
/*                              宏定义                                        */
/*===========================================================================*/

/* 地址定义 */
#define COMM_BROADCAST_ADDR         0xFFFF      /* 广播地址 */
#define COMM_INVALID_ADDR           0x0000      /* 无效地址 */

/* 节点地址预定义（可修改） */
#define COMM_SENDER_ADDR            0x0001      /* 发送节点地址 */
#define COMM_RECEIVER1_ADDR         0x0002      /* 接收节点1地址 */
#define COMM_RECEIVER2_ADDR         0x0003      /* 接收节点2地址 */
#define COMM_RECEIVER3_ADDR         0x0004      /* 接收节点3地址 */
#define COMM_RECEIVER4_ADDR         0x0005      /* 接收节点4地址 */

/* 组播组定义 */
#define COMM_GROUP_MAX_MEMBERS      8           /* 组播组最大成员数 */
#define COMM_GROUP_ID_1             0x01        /* 组播组1 */
#define COMM_GROUP_ID_2             0x02        /* 组播组2 */

/* 帧相关配置 */
#define COMM_MAX_PAYLOAD_LEN        100         /* 最大有效载荷长度 */
#define COMM_FRAME_HEADER_LEN       8           /* 应用层帧头长度 */

/* 超时配置（毫秒） */
#define COMM_RESPONSE_TIMEOUT_MS    500         /* 响应超时时间 */
#define COMM_MAX_RETRIES            3           /* 最大重试次数 */

/* 状态码 */
#define COMM_STATUS_OK              0x00        /* 成功 */
#define COMM_STATUS_ERROR           0x01        /* 错误 */
#define COMM_STATUS_TIMEOUT         0x02        /* 超时 */
#define COMM_STATUS_INVALID_ADDR    0x03        /* 无效地址 */
#define COMM_STATUS_NOT_IN_GROUP    0x04        /* 不在组播组内 */

/*===========================================================================*/
/*                              枚举定义                                       */
/*===========================================================================*/

/**
 * @brief 通信模式枚举
 */
typedef enum {
    COMM_MODE_UNICAST   = 0x01,     /* 单播模式 */
    COMM_MODE_BROADCAST = 0x02,     /* 广播模式 */
    COMM_MODE_MULTICAST = 0x03,     /* 组播模式 */
} comm_mode_t;

/**
 * @brief 帧类型枚举
 */
typedef enum {
    COMM_FRAME_TYPE_DATA     = 0x01,    /* 数据帧 */
    COMM_FRAME_TYPE_RESPONSE = 0x02,    /* 响应帧 */
    COMM_FRAME_TYPE_ACK      = 0x03,    /* 确认帧 */
} comm_frame_type_t;

/**
 * @brief 节点角色枚举
 */
typedef enum {
    COMM_ROLE_SENDER   = 0x01,      /* 发送节点 */
    COMM_ROLE_RECEIVER = 0x02,      /* 接收节点 */
} comm_role_t;

/*===========================================================================*/
/*                              结构体定义                                     */
/*===========================================================================*/

/**
 * @brief 应用层帧格式
 * 
 * | 字段      | 长度 | 说明     |
 * |-----------|------|----------|
 * | SrcAddr   | 2B   | 源地址   |
 * | DstAddr   | 2B   | 目标地址 |
 * | MsgID     | 2B   | 消息序号 |
 * | Mode      | 1B   | 通信模式 |
 * | FrameType | 1B   | 帧类型   |
 * | Payload   | N    | 数据内容 |
 */
typedef struct __attribute__((packed)) {
    uint16_t src_addr;              /* 源地址 */
    uint16_t dst_addr;              /* 目标地址（组播时为组ID） */
    uint16_t msg_id;                /* 消息序号 */
    uint8_t  mode;                  /* 通信模式 */
    uint8_t  frame_type;            /* 帧类型 */
    uint8_t  payload[COMM_MAX_PAYLOAD_LEN]; /* 有效载荷 */
} comm_frame_t;

/**
 * @brief 响应帧结构
 */
typedef struct __attribute__((packed)) {
    uint16_t src_addr;              /* 响应源地址（节点地址） */
    uint16_t dst_addr;              /* 响应目标地址 */
    uint16_t msg_id;                /* 原始消息编号 */
    uint8_t  mode;                  /* 通信模式 */
    uint8_t  frame_type;            /* 帧类型（RESPONSE） */
    uint8_t  status;                /* 状态码 */
    int8_t   rssi;                  /* RSSI值 */
    uint8_t  data[COMM_MAX_PAYLOAD_LEN - 2]; /* 响应数据 */
} comm_response_t;

/**
 * @brief 组播组结构
 */
typedef struct {
    uint8_t  group_id;                          /* 组ID */
    uint8_t  member_count;                      /* 成员数量 */
    uint16_t members[COMM_GROUP_MAX_MEMBERS];   /* 成员地址列表 */
} comm_multicast_group_t;

/**
 * @brief 接收数据包信息
 */
typedef struct {
    comm_frame_t frame;             /* 接收到的帧 */
    uint8_t      payload_len;       /* 有效载荷长度 */
    int8_t       rssi;              /* RSSI值 */
    uint8_t      lqi;               /* 链路质量指示 */
    uint32_t     timestamp;         /* 接收时间戳 */
} comm_rx_packet_t;

/**
 * @brief 通信统计结构
 */
typedef struct {
    uint32_t tx_count;              /* 发送计数 */
    uint32_t tx_success;            /* 发送成功计数 */
    uint32_t tx_failed;             /* 发送失败计数 */
    uint32_t rx_count;              /* 接收计数 */
    uint32_t response_count;        /* 响应计数 */
    uint32_t timeout_count;         /* 超时计数 */
    uint32_t duplicate_count;       /* 重复包计数 */
} comm_statistics_t;

/**
 * @brief 通信配置结构
 */
typedef struct {
    uint16_t local_addr;            /* 本地地址 */
    comm_role_t role;               /* 节点角色 */
    uint32_t response_timeout_ms;   /* 响应超时时间 */
    uint8_t  max_retries;           /* 最大重试次数 */
    bool     enable_ack;            /* 是否启用ACK */
    bool     enable_auto_response;  /* 是否自动响应 */
} comm_config_t;

/*===========================================================================*/
/*                              回调函数类型                                   */
/*===========================================================================*/

/**
 * @brief 数据接收回调函数类型
 * @param packet 接收到的数据包
 */
typedef void (*comm_rx_callback_t)(comm_rx_packet_t *packet);

/**
 * @brief 响应接收回调函数类型
 * @param response 接收到的响应
 */
typedef void (*comm_response_callback_t)(comm_response_t *response);

/*===========================================================================*/
/*                              API接口                                       */
/*===========================================================================*/

/**
 * @brief 初始化通信协议层
 * @param config 通信配置
 * @return RT_EOK 成功，其他失败
 */
rt_err_t comm_protocol_init(comm_config_t *config);

/**
 * @brief 设置本地地址
 * @param addr 本地地址
 */
void comm_set_local_addr(uint16_t addr);

/**
 * @brief 获取本地地址
 * @return 本地地址
 */
uint16_t comm_get_local_addr(void);

/**
 * @brief 设置数据接收回调
 * @param callback 回调函数
 */
void comm_set_rx_callback(comm_rx_callback_t callback);

/**
 * @brief 设置响应接收回调
 * @param callback 回调函数
 */
void comm_set_response_callback(comm_response_callback_t callback);

/**
 * @brief 单播发送
 * @param dst_addr 目标地址
 * @param data 数据
 * @param len 数据长度
 * @return RT_EOK 成功，其他失败
 */
rt_err_t comm_send_unicast(uint16_t dst_addr, const uint8_t *data, uint8_t len);

/**
 * @brief 广播发送
 * @param data 数据
 * @param len 数据长度
 * @return RT_EOK 成功，其他失败
 */
rt_err_t comm_send_broadcast(const uint8_t *data, uint8_t len);

/**
 * @brief 组播发送
 * @param group 组播组
 * @param data 数据
 * @param len 数据长度
 * @return RT_EOK 成功，其他失败
 */
rt_err_t comm_send_multicast(comm_multicast_group_t *group, const uint8_t *data, uint8_t len);

/**
 * @brief 发送响应
 * @param rx_packet 收到的原始数据包
 * @param status 状态码
 * @param data 响应数据（可选）
 * @param len 响应数据长度
 * @return RT_EOK 成功，其他失败
 */
rt_err_t comm_send_response(comm_rx_packet_t *rx_packet, uint8_t status, const uint8_t *data, uint8_t len);

/**
 * @brief 处理接收到的帧（供中断回调调用）
 * @param frame 原始802.15.4帧
 * @param frame_len 帧长度
 * @param rssi RSSI值
 */
void comm_on_receive(uint8_t *frame, uint8_t frame_len, int8_t rssi);

/**
 * @brief 检查本节点是否在指定组播组内
 * @param group 组播组
 * @return true 在组内，false 不在组内
 */
bool comm_is_in_multicast_group(comm_multicast_group_t *group);

/**
 * @brief 添加本地节点到组播组
 * @param group 组播组
 * @return RT_EOK 成功，其他失败
 */
rt_err_t comm_join_multicast_group(comm_multicast_group_t *group);

/**
 * @brief 从组播组移除本地节点
 * @param group 组播组
 * @return RT_EOK 成功，其他失败
 */
rt_err_t comm_leave_multicast_group(comm_multicast_group_t *group);

/**
 * @brief 创建组播组
 * @param group_id 组ID
 * @param members 成员地址数组
 * @param member_count 成员数量
 * @param group 输出的组播组结构
 * @return RT_EOK 成功，其他失败
 */
rt_err_t comm_create_multicast_group(uint8_t group_id, uint16_t *members, uint8_t member_count, 
                                      comm_multicast_group_t *group);

/**
 * @brief 获取通信统计信息
 * @param stats 输出的统计信息
 */
void comm_get_statistics(comm_statistics_t *stats);

/**
 * @brief 重置通信统计信息
 */
void comm_reset_statistics(void);

/**
 * @brief 获取当前消息ID
 * @return 当前消息ID
 */
uint16_t comm_get_current_msg_id(void);

/**
 * @brief 打印帧信息（调试用）
 * @param frame 帧数据
 * @param prefix 前缀字符串
 */
void comm_print_frame(comm_frame_t *frame, const char *prefix);

/**
 * @brief 打印统计信息
 */
void comm_print_statistics(void);

/*===========================================================================*/
/*                              日志宏定义                                     */
/*===========================================================================*/

#define COMM_LOG_TAG    "802154_COMM"

#define COMM_LOG_I(fmt, ...)    rt_kprintf("[%s][I] " fmt "\n", COMM_LOG_TAG, ##__VA_ARGS__)
#define COMM_LOG_W(fmt, ...)    rt_kprintf("[%s][W] " fmt "\n", COMM_LOG_TAG, ##__VA_ARGS__)
#define COMM_LOG_E(fmt, ...)    rt_kprintf("[%s][E] " fmt "\n", COMM_LOG_TAG, ##__VA_ARGS__)
#define COMM_LOG_D(fmt, ...)    rt_kprintf("[%s][D] " fmt "\n", COMM_LOG_TAG, ##__VA_ARGS__)

/* 发送日志 */
#define COMM_LOG_TX(mode, dst, msg_id) \
    rt_kprintf("[TX] Mode=%s To=0x%04X MsgID=%u\n", \
               (mode == COMM_MODE_UNICAST) ? "Unicast" : \
               ((mode == COMM_MODE_BROADCAST) ? "Broadcast" : "Multicast"), \
               dst, msg_id)

/* 接收日志 */
#define COMM_LOG_RX(src, msg_id, rssi) \
    rt_kprintf("[RX] From=0x%04X MsgID=%u RSSI=%d\n", src, msg_id, rssi)

/* 响应日志 */
#define COMM_LOG_RESP(src, msg_id, status) \
    rt_kprintf("[RESP] From=0x%04X MsgID=%u Status=%u\n", src, msg_id, status)

/* 错误日志 */
#define COMM_LOG_ERR(err_msg) \
    rt_kprintf("[ERR] %s\n", err_msg)

#ifdef __cplusplus
}
#endif

#endif /* IEEE802154_COMM_PROTOCOL_H_ */
