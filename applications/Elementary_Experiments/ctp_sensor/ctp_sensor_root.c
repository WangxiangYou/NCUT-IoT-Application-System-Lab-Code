/**
 * @file ctp_sensor_root.c
 * @brief CTP根节点 - 接收数据并通过串口上传到PC
 * 
 * 功能：
 * 1. 作为CTP根节点接收所有节点的数据
 * 2. 解析数据包中的拓扑信息
 * 3. 通过串口发送给PC (包含拓扑结构信息)
 * 
 * 串口帧格式：
 * [AA][55][类型][长度][数据...][校验][0D]
 */

#include "rtthread.h"
#include "ctp.h"
#include "ctp_protocol.h"
#include <esp_ieee802154.h>
#include <string.h>
#include <rtdevice.h>

/* ============== 根节点配置 ============== */
#define ROOT_ADDR           0x0001      // 根节点地址
#define UART_NAME           "uart"      // 串口设备名 (改为 "uart" 而不是 "uart1")
#define FRAME_BUF_SIZE      128

/* ============== 全局变量 ============== */
static rt_device_t g_uart_dev = RT_NULL;

/* ============== 拓扑表 (记录所有节点的父子关系) ============== */
#define MAX_NODES           16

typedef struct {
    uint16_t node_addr;     // 节点地址
    uint16_t parent_addr;   // 父节点地址
    uint16_t etx;           // ETX值
    uint8_t  hop_count;     // 跳数
    uint32_t last_seen;     // 最后更新时间
    uint8_t  active;        // 是否活跃
} topology_entry_t;

static topology_entry_t g_topology[MAX_NODES];
static uint8_t g_node_count = 0;

/* ============== 消息队列 ============== */
typedef struct {
    uint8_t len;
    uint8_t buf[FRAME_BUF_SIZE];
} radio_msg_t;

static struct rt_messagequeue rx_mq;
static rt_uint8_t rx_mq_pool[10 * sizeof(radio_msg_t)];

/* ============== 线程句柄 ============== */
static rt_thread_t root_tid = RT_NULL;
static rt_thread_t rx_tid = RT_NULL;

/* ============== 串口发送函数 ============== */

/**
 * @brief 通过串口发送数据帧到PC
 */
static void uart_send_frame(const uint8_t *data, uint16_t len)
{
    if (g_uart_dev) {
        rt_device_write(g_uart_dev, 0, data, len);
    }
}

/* ============== 二进制帧函数 ============== */

/**
 * @brief 发送二进制帧到PC
 * 帧格式: [AA][55][TYPE][LEN][DATA...][CHECKSUM][0D]
 */
static void uart_send_binary_frame(uint8_t pkt_type, const uint8_t *data, uint16_t data_len)
{
    if (!g_uart_dev || data_len > 255) {
        return;
    }
    
    /* 计算总长度: 头(2) + 类型(1) + 长度(1) + 数据 + 校验(1) + 尾(1) */
    uint16_t total_len = 2 + 1 + 1 + data_len + 1 + 1;
    uint8_t frame[total_len];
    uint16_t pos = 0;
    
    /* 帧头 */
    frame[pos++] = 0xAA;
    frame[pos++] = 0x55;
    
    /* 类型和长度 */
    frame[pos++] = pkt_type;
    frame[pos++] = data_len;
    
    /* 数据负载 */
    if (data && data_len > 0) {
        memcpy(&frame[pos], data, data_len);
        pos += data_len;
    }
    
    /* 计算校验和 (异或) */
    uint8_t checksum = 0;
    for (uint16_t i = 0; i < pos; i++) {
        checksum ^= frame[i];
    }
    frame[pos++] = checksum;
    
    /* 帧尾 */
    frame[pos++] = 0x0D;
    
    /* 发送 */
    rt_device_write(g_uart_dev, 0, frame, total_len);
}

/**
 * @brief 发送传感器数据帧到PC (二进制格式)
 */
static void uart_send_sensor_data_binary(const ctp_sensor_payload_t *payload, uint8_t ctp_hop)
{
    if (!payload) return;
    
    uint8_t data[18];
    uint16_t pos = 0;
    
    /* 源地址 */
    uint16_t src_addr = payload->src_addr_l | (payload->src_addr_h << 8);
    data[pos++] = src_addr & 0xFF;
    data[pos++] = (src_addr >> 8) & 0xFF;
    
    /* 父节点地址 */
    uint16_t parent_addr = payload->parent_addr_l | (payload->parent_addr_h << 8);
    data[pos++] = parent_addr & 0xFF;
    data[pos++] = (parent_addr >> 8) & 0xFF;
    
    /* ETX值 */
    uint16_t etx = payload->etx_l | (payload->etx_h << 8);
    data[pos++] = etx & 0xFF;
    data[pos++] = (etx >> 8) & 0xFF;
    
    /* 跳数 */
    data[pos++] = ctp_hop;
    
    /* 序列号 */
    data[pos++] = payload->seq_num;
    
    /* 传感器数据 */
    data[pos++] = payload->sensor.adc_value & 0xFF;
    data[pos++] = (payload->sensor.adc_value >> 8) & 0xFF;
    
    data[pos++] = payload->sensor.temperature & 0xFF;
    data[pos++] = (payload->sensor.temperature >> 8) & 0xFF;
    
    data[pos++] = payload->sensor.humidity & 0xFF;
    data[pos++] = (payload->sensor.humidity >> 8) & 0xFF;
    
    data[pos++] = payload->sensor.light & 0xFF;
    data[pos++] = (payload->sensor.light >> 8) & 0xFF;
    
    data[pos++] = payload->sensor.battery & 0xFF;
    data[pos++] = (payload->sensor.battery >> 8) & 0xFF;
    
    /* 发送帧 */
    uart_send_binary_frame(0x01, data, pos);  /* PKT_TYPE_SENSOR_DATA = 0x01 */
}

/**
 * @brief 发送拓扑信息帧到PC (二进制格式)
 */
static void uart_send_topology_binary(uint16_t node_addr, uint16_t parent_addr,
                                      uint16_t etx, uint8_t hop, uint8_t is_root)
{
    uint8_t data[8];
    uint16_t pos = 0;
    
    /* 节点地址 */
    data[pos++] = node_addr & 0xFF;
    data[pos++] = (node_addr >> 8) & 0xFF;
    
    /* 父节点地址 */
    data[pos++] = parent_addr & 0xFF;
    data[pos++] = (parent_addr >> 8) & 0xFF;
    
    /* ETX值 */
    data[pos++] = etx & 0xFF;
    data[pos++] = (etx >> 8) & 0xFF;
    
    /* 跳数 */
    data[pos++] = hop;
    
    /* 是否为根节点 */
    data[pos++] = is_root ? 1 : 0;
    
    /* 发送帧 */
    uart_send_binary_frame(0x02, data, pos);  /* PKT_TYPE_TOPOLOGY = 0x02 */
}

/**
 * @brief 发送传感器数据帧到PC (文本格式)
 */
static void send_sensor_frame_to_pc(const ctp_sensor_payload_t *payload, uint8_t hop)
{
    if (!g_uart_dev) return;
    
    /* 从payload重组16位值 */
    uint16_t src_addr = payload->src_addr_l | (payload->src_addr_h << 8);
    uint16_t parent_addr = payload->parent_addr_l | (payload->parent_addr_h << 8);
    uint16_t etx = payload->etx_l | (payload->etx_h << 8);
    
    /* 发送文本格式的数据帧 */
    char buf[128];
    rt_snprintf(buf, sizeof(buf),
               "[DATA] Seq:%d Node:0x%04X Parent:0x%04X ETX:%d Hop:%d ADC:%d Temp:%d.%d Light:%d\r\n",
               payload->seq_num, src_addr, parent_addr, etx, hop,
               payload->sensor.adc_value,
               payload->sensor.temperature / 10,
               payload->sensor.temperature % 10,
               payload->sensor.light);
    
    rt_device_write(g_uart_dev, 0, buf, rt_strlen(buf));
}

/**
 * @brief 发送拓扑信息帧到PC
 */
static void send_topology_frame_to_pc(uint16_t node, uint16_t parent, 
                                       uint16_t etx, uint8_t hop, uint8_t is_root)
{
    if (!g_uart_dev) return;
    
    char buf[96];
    if (is_root) {
        rt_snprintf(buf, sizeof(buf),
                   "[TOPO] Root:0x%04X\r\n", node);
    } else {
        rt_snprintf(buf, sizeof(buf),
                   "[TOPO] Node:0x%04X Parent:0x%04X ETX:%d Hop:%d\r\n",
                   node, parent, etx, hop);
    }
    
    rt_device_write(g_uart_dev, 0, buf, rt_strlen(buf));
}

/* ============== 拓扑管理函数 ============== */

/**
 * @brief 更新拓扑表
 */
static void update_topology(uint16_t node, uint16_t parent, uint16_t etx, uint8_t hop)
{
    int i;
    int free_slot = -1;
    
    /* 查找是否已存在 */
    for (i = 0; i < MAX_NODES; i++) {
        if (g_topology[i].active && g_topology[i].node_addr == node) {
            /* 更新现有条目 */
            if (g_topology[i].parent_addr != parent) {
                rt_kprintf("[TOPO] 节点 0x%04X 父节点变更: 0x%04X -> 0x%04X\n",
                           node, g_topology[i].parent_addr, parent);
                /* 文本格式日志 */
                send_topology_frame_to_pc(node, parent, etx, hop, 0);
            }
            g_topology[i].parent_addr = parent;
            g_topology[i].etx = etx;
            g_topology[i].hop_count = hop;
            g_topology[i].last_seen = rt_tick_get();
            return;
        }
        if (!g_topology[i].active && free_slot < 0) {
            free_slot = i;
        }
    }
    
    /* 新节点加入 */
    if (free_slot >= 0) {
        g_topology[free_slot].node_addr   = node;
        g_topology[free_slot].parent_addr = parent;
        g_topology[free_slot].etx         = etx;
        g_topology[free_slot].hop_count   = hop;
        g_topology[free_slot].last_seen   = rt_tick_get();
        g_topology[free_slot].active      = 1;
        g_node_count++;
        
        rt_kprintf("[ROOT] 新节点加入: 0x%04X, 父节点: 0x%04X, 跳数: %d\n",
                   node, parent, hop);
        
        /* 文本格式日志 */
        send_topology_frame_to_pc(node, parent, etx, hop, 0);
    }
}

/**
 * @brief 打印当前拓扑结构
 */
static void print_topology(void)
{
    rt_kprintf("\n=== CTP Network Topology ===\n");
    rt_kprintf("Root: 0x%04X\n", ROOT_ADDR);
    rt_kprintf("Total Nodes: %d\n", g_node_count);
    rt_kprintf("\nTree Structure:\n");
    rt_kprintf("0x%04X (Root)\n", ROOT_ADDR);
    
    /* 打印所有直接连接到根节点的节点 */
    for (int i = 0; i < MAX_NODES; i++) {
        if (g_topology[i].active && g_topology[i].parent_addr == ROOT_ADDR) {
            rt_kprintf("|-- 0x%04X (Parent:0x%04X ETX:%d Hop:%d)\n",
                       g_topology[i].node_addr,
                       g_topology[i].parent_addr,
                       g_topology[i].etx,
                       g_topology[i].hop_count);
        }
    }
    
    rt_kprintf("\nNode Details:\n");
    rt_kprintf("-------------------------------------------\n");
    rt_kprintf("Node     Parent   ETX    Hop    LastSeen\n");
    rt_kprintf("-------------------------------------------\n");
    
    for (int i = 0; i < MAX_NODES; i++) {
        if (g_topology[i].active) {
            uint32_t elapsed = rt_tick_get() - g_topology[i].last_seen;
            rt_kprintf("0x%04X   0x%04X   %5d  %3d    %ums ago\n",
                       g_topology[i].node_addr,
                       g_topology[i].parent_addr,
                       g_topology[i].etx,
                       g_topology[i].hop_count,
                       elapsed);
        }
    }
    rt_kprintf("-------------------------------------------\n\n");
}

/* ============== 数据接收处理 ============== */

/**
 * @brief 处理接收到的传感器数据包
 * 格式: [seq][src_l][src_h][parent_l][parent_h][etx_l][etx_h][hop][sensor_data...]
 */
static void process_sensor_data(uint8_t *payload, uint8_t len, uint8_t hop)
{
    if (len < 18) {  // 8字节头 + 10字节传感器数据
        rt_kprintf("[SENSOR] 数据包太短: %d\n", len);
        return;
    }
    
    /* 解析数据包 */
    uint8_t seq_num      = payload[0];
    uint16_t src_addr    = payload[1] | (payload[2] << 8);
    uint16_t parent_addr = payload[3] | (payload[4] << 8);
    uint16_t etx         = payload[5] | (payload[6] << 8);
    uint8_t hop_count    = payload[7];
    
    /* 传感器数据从第8字节开始 */
    sensor_data_t *sensor = (sensor_data_t *)&payload[8];
    
    rt_kprintf("[SENSOR] Node:0x%04X Parent:0x%04X ETX:%d Hop:%d Seq:%d\n",
               src_addr, parent_addr, etx, hop_count, seq_num);
    rt_kprintf("[SENSOR] ADC:%d Temp:%d.%d Hum:%d.%d Bat:%dmV\n",
               sensor->adc_value,
               sensor->temperature / 10, sensor->temperature % 10,
               sensor->humidity / 10, sensor->humidity % 10,
               sensor->battery);
    
    /* 更新拓扑表 */
    update_topology(src_addr, parent_addr, etx, hop_count);
    
    /* 构造 CTP 传感器负载并发送到 PC */
    ctp_sensor_payload_t ctp_payload;
    ctp_payload.pkt_type     = PKT_TYPE_SENSOR_DATA;
    ctp_payload.seq_num      = seq_num;
    ctp_payload.src_addr_l   = src_addr & 0xFF;
    ctp_payload.src_addr_h   = (src_addr >> 8) & 0xFF;
    ctp_payload.parent_addr_l = parent_addr & 0xFF;
    ctp_payload.parent_addr_h = (parent_addr >> 8) & 0xFF;
    ctp_payload.etx_l        = etx & 0xFF;
    ctp_payload.etx_h        = (etx >> 8) & 0xFF;
    ctp_payload.hop_count    = hop_count;
    ctp_payload.sensor       = *sensor;
    
    /* 文本格式日志 */
    send_sensor_frame_to_pc(&ctp_payload, hop);
}

/* ============== 802.15.4 回调函数 ============== */

void esp_ieee802154_receive_done(uint8_t *frame, esp_ieee802154_frame_info_t *frame_info)
{
    radio_msg_t msg;
    msg.len = frame[0];
    if (msg.len > FRAME_BUF_SIZE)
        msg.len = FRAME_BUF_SIZE;
    memcpy(msg.buf, frame, msg.len);
    
    rt_mq_send(&rx_mq, &msg, sizeof(msg));
    esp_ieee802154_receive_handle_done(frame);
}

void esp_ieee802154_transmit_done(const uint8_t *frame, const uint8_t *ack,
                                   esp_ieee802154_frame_info_t *ack_frame_info)
{
    if (ack)
        esp_ieee802154_receive_handle_done(ack);
}

void esp_ieee802154_transmit_failed(const uint8_t *frame, esp_ieee802154_tx_error_t error)
{
    /* 根节点主要接收，发送失败可忽略 */
}

void esp_ieee802154_receive_failed(uint16_t error)
{
    /* 可选处理 */
}

/* ============== 自定义数据帧处理 (重写) ============== */

/**
 * @brief 根节点处理数据帧 - 提取传感器数据和拓扑信息
 */
void root_handle_data_frame(uint8_t *frame, uint8_t *payload, uint8_t payloadlen)
{
    /* 获取CTP头部 */
    ctp_data_header_t *hdr = (ctp_data_header_t *)payload;
    uint8_t hop = hdr->thl;  // THL记录跳数
    
    /* 提取用户数据 (跳过CTP头部) */
    uint8_t *user_data = payload + sizeof(ctp_data_header_t);
    uint8_t user_len = payloadlen - sizeof(ctp_data_header_t);
    
    /* 处理传感器数据 */
    process_sensor_data(user_data, user_len, hop);
}

/* ============== 接收线程 ============== */
static void rx_thread_entry(void *param)
{
    radio_msg_t msg;
    
    while (1) {
        if (rt_mq_recv(&rx_mq, &msg, sizeof(msg), RT_WAITING_FOREVER) > 0) {
            if (msg.len < 12) continue;
            
            uint16_t dest_addr = (msg.buf[7] << 8) | msg.buf[6];
            void *payload = &msg.buf[12];
            uint8_t payload_len = msg.buf[0] - 11 - 2;
            
            if (dest_addr == 0xFFFF) {
                /* 路由信标 */
                handle_routing_frame(msg.buf, payload, payload_len);
            } else {
                /* 数据帧 - 使用自定义处理 */
                handle_data_frame(msg.buf, payload, payload_len);
                /* 额外处理：提取拓扑信息发送到PC */
                root_handle_data_frame(msg.buf, payload, payload_len);
            }
        }
    }
}

/* ============== 主线程 ============== */
static void root_thread_entry(void *param)
{
    /* 初始化串口 */
    rt_kprintf("[ROOT] 尝试打开串口 '%s'...\n", UART_NAME);
    g_uart_dev = rt_device_find(UART_NAME);
    if (g_uart_dev) {
        rt_err_t ret = rt_device_open(g_uart_dev, RT_DEVICE_OFLAG_RDWR);
        if (ret == RT_EOK) {
            rt_kprintf("[ROOT] 串口 '%s' 已打开\n", UART_NAME);
        } else {
            rt_kprintf("[ROOT] 串口打开失败, ret=%d\n", ret);
            g_uart_dev = RT_NULL;
        }
    } else {
        rt_kprintf("[ROOT] 串口设备 '%s' 未找到!\n", UART_NAME);
    }
    
    /* 初始化拓扑表 */
    memset(g_topology, 0, sizeof(g_topology));
    
    /* 初始化CTP */
    node_init(ROOT_ADDR);
    radio_init();
    ctp_init();
    ctp_set_root();
    
    rt_kprintf("[ROOT] 根节点启动, 地址: 0x%04X\n", ROOT_ADDR);
    
    /* 发送根节点拓扑信息 */
    send_topology_frame_to_pc(ROOT_ADDR, 0x0000, 0, 0, 1);
    
    if (ctp_start() != SUCCESS) {
        rt_kprintf("[ROOT] CTP启动失败!\n");
        return;
    }
    
    /* 主循环：定时打印拓扑 */
    uint32_t count = 0;
    while (1) {
        rt_thread_mdelay(30000);  // 30秒
        count++;
        print_topology();
        
        /* 定时发送完整拓扑到PC */
        for (int i = 0; i < MAX_NODES; i++) {
            if (g_topology[i].active) {
                send_topology_frame_to_pc(g_topology[i].node_addr,
                                          g_topology[i].parent_addr,
                                          g_topology[i].etx,
                                          g_topology[i].hop_count, 0);
            }
        }
    }
}

/* ============== 入口函数 ============== */
int main(void)
{
    /* 初始化消息队列 */
    rt_mq_init(&rx_mq, "rx_mq", rx_mq_pool, sizeof(radio_msg_t),
               sizeof(rx_mq_pool), RT_IPC_FLAG_PRIO);
    
    /* 创建线程 */
    root_tid = rt_thread_create("ctp_root", root_thread_entry, RT_NULL,
                                 4096, 20, 10);
    rx_tid = rt_thread_create("rx_thd", rx_thread_entry, RT_NULL,
                               2048, 21, 10);
    
    if (root_tid) rt_thread_startup(root_tid);
    if (rx_tid)   rt_thread_startup(rx_tid);
    
    return 0;
}
