/**
 * @file ctp_protocol.h
 * @brief CTP协议数据包定义 - 支持传感器数据和拓扑信息
 * 
 * 数据包格式设计用于PC端解析拓扑结构
 */

#ifndef CTP_PROTOCOL_H
#define CTP_PROTOCOL_H

#include <stdint.h>

/* ============== 数据包类型定义 ============== */
#define PKT_TYPE_SENSOR_DATA    0x01    // 传感器数据包
#define PKT_TYPE_TOPOLOGY       0x02    // 拓扑信息包
#define PKT_TYPE_HEARTBEAT      0x03    // 心跳包

/* ============== 帧头标识 ============== */
#define FRAME_HEADER_1          0xAA    // 帧头1
#define FRAME_HEADER_2          0x55    // 帧头2
#define FRAME_TAIL              0x0D    // 帧尾 '\r'

/* ============== 传感器数据包结构 ============== */
/* 
 * 串口上传格式 (用于PC解析):
 * [帧头AA][帧头55][类型][长度][数据...][校验][帧尾0D]
 */

#pragma pack(push, 1)

/**
 * @brief 传感器数据结构 (节点采集的数据)
 */
typedef struct {
    uint16_t adc_value;         // ADC采样值
    int16_t  temperature;       // 温度 (x10, 如 256 = 25.6°C)
    uint16_t humidity;          // 湿度 (x10, 如 650 = 65.0%)
    uint16_t light;             // 光照强度
    uint16_t battery;           // 电池电压 (mV)
} sensor_data_t;

/**
 * @brief CTP数据包负载 (包含拓扑信息)
 * 这是通过无线发送的数据结构
 * 注意：为避免对齐问题，将所有uint16_t拆分为两个uint8_t
 */
typedef struct {
    uint8_t  pkt_type;          // 数据包类型
    uint8_t  seq_num;           // 序列号
    uint8_t  src_addr_l;        // 源节点地址低字节
    uint8_t  src_addr_h;        // 源节点地址高字节
    uint8_t  parent_addr_l;     // 父节点地址低字节
    uint8_t  parent_addr_h;     // 父节点地址高字节
    uint8_t  etx_l;             // ETX低字节
    uint8_t  etx_h;             // ETX高字节
    uint8_t  hop_count;         // 跳数
    sensor_data_t sensor;       // 传感器数据
} ctp_sensor_payload_t;

/**
 * @brief 串口上传帧格式 (根节点发给PC)
 */
typedef struct {
    uint8_t  header1;           // 0xAA
    uint8_t  header2;           // 0x55
    uint8_t  pkt_type;          // 数据包类型
    uint8_t  length;            // 数据长度
    uint16_t src_addr;          // 源节点地址
    uint16_t parent_addr;       // 父节点地址
    uint16_t etx;               // ETX值
    uint8_t  hop_count;         // 跳数
    uint8_t  seq_num;           // 序列号
    sensor_data_t sensor;       // 传感器数据
    uint8_t  checksum;          // 校验和
    uint8_t  tail;              // 0x0D
} uart_frame_t;

/**
 * @brief 拓扑信息包 (专门用于拓扑更新)
 */
typedef struct {
    uint8_t  header1;           // 0xAA
    uint8_t  header2;           // 0x55
    uint8_t  pkt_type;          // PKT_TYPE_TOPOLOGY
    uint8_t  length;            // 数据长度
    uint16_t node_addr;         // 节点地址
    uint16_t parent_addr;       // 父节点地址
    uint16_t etx;               // ETX值
    uint8_t  hop_count;         // 跳数
    uint8_t  is_root;           // 是否为根节点
    uint8_t  checksum;          // 校验和
    uint8_t  tail;              // 0x0D
} uart_topology_frame_t;

#pragma pack(pop)

/* ============== 辅助函数 ============== */

/**
 * @brief 计算校验和
 * @param data 数据指针
 * @param len 数据长度
 * @return 校验和
 */
static inline uint8_t calc_checksum(const uint8_t *data, uint16_t len)
{
    uint8_t sum = 0;
    for (uint16_t i = 0; i < len; i++) {
        sum ^= data[i];
    }
    return sum;
}

#endif /* CTP_PROTOCOL_H */
