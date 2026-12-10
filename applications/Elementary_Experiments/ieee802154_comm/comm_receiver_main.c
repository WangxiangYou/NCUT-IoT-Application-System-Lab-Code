/**
 * @file comm_receiver_main.c
 * @brief IEEE 802.15.4 多节点通信实验系统 - 接收端主程序
 * 
 * 功能说明：
 * 1. 接收单播、广播、组播消息
 * 2. 根据地址过滤消息
 * 3. 自动发送响应
 * 4. 支持组播组管理
 * 
 * 使用方法：
 * 1. 修改 LOCAL_ADDR 为当前节点的地址（如 0x0002, 0x0003, 0x0004）
 * 2. 编译并烧录到接收节点
 * 3. 节点自动接收数据并返回响应
 */

#include <string.h>
#include <stdlib.h>
#include <esp_ieee802154.h>
#include <esp_log.h>
#include "rtthread.h"
#include "ieee802154_comm_protocol.h"

/*===========================================================================*/
/*                              配置定义                                       */
/*===========================================================================*/

#define RECEIVER_TAG        "RECEIVER"

/* 
 * 重要：修改此地址来区分不同的接收节点！
 * 节点1: 0x0002 (COMM_RECEIVER1_ADDR)
 * 节点2: 0x0003 (COMM_RECEIVER2_ADDR)
 * 节点3: 0x0004 (COMM_RECEIVER3_ADDR)
 */
#define LOCAL_ADDR          0x0003  /* 修改此值 */

/* 响应延迟（毫秒）- 避免多节点同时响应冲突 */
#define RESPONSE_DELAY_BASE_MS  50

/*===========================================================================*/
/*                              全局变量                                       */
/*===========================================================================*/

/* 本地组播组列表 */
static comm_multicast_group_t g_local_groups[4];
static uint8_t g_local_group_count = 0;

/* 统计信息 */
static uint32_t g_unicast_rx_count = 0;
static uint32_t g_broadcast_rx_count = 0;
static uint32_t g_multicast_rx_count = 0;
static uint32_t g_response_sent_count = 0;

/*===========================================================================*/
/*                              函数声明                                       */
/*===========================================================================*/

static void receiver_rx_callback(comm_rx_packet_t *packet);
static void print_receiver_help(void);
static bool is_in_local_group(uint8_t group_id);
static void add_to_local_group(uint8_t group_id, uint16_t *members, uint8_t count);

/*===========================================================================*/
/*                              802.15.4回调函数                               */
/*===========================================================================*/

/**
 * @brief 802.15.4接收完成回调
 */
void esp_ieee802154_receive_done(uint8_t *frame, esp_ieee802154_frame_info_t *frame_info)
{
    ESP_EARLY_LOGI(RECEIVER_TAG, "rx OK, %d bytes, rssi=%d", frame[0], frame_info->rssi);
    
    /* 打印原始帧数据 */
    for (uint8_t idx = 1; idx < frame[0] && idx < 32; idx += 8) {
        ESP_EARLY_LOGI(RECEIVER_TAG, "%02x %02x %02x %02x %02x %02x %02x %02x",
                       frame[idx], frame[idx + 1], frame[idx + 2], frame[idx + 3],
                       frame[idx + 4], frame[idx + 5], frame[idx + 6], frame[idx + 7]);
    }
    
    /* 转发到协议层 */
    comm_on_receive(frame, frame[0] + 1, frame_info->rssi);
    
    esp_ieee802154_receive_handle_done(frame);
}

/**
 * @brief 802.15.4接收失败回调
 */
void esp_ieee802154_receive_failed(uint16_t error)
{
    ESP_EARLY_LOGI(RECEIVER_TAG, "rx failed, error %d", error);
}

/**
 * @brief 802.15.4发送完成回调
 */
void esp_ieee802154_transmit_done(const uint8_t *frame, const uint8_t *ack, 
                                   esp_ieee802154_frame_info_t *ack_frame_info)
{
    ESP_EARLY_LOGI(RECEIVER_TAG, "tx OK, sent %d bytes, ack=%d", frame[0], ack != RT_NULL);
    
    if (ack != RT_NULL) {
        esp_ieee802154_receive_handle_done(ack);
    }
}

/**
 * @brief 802.15.4发送失败回调
 */
void esp_ieee802154_transmit_failed(const uint8_t *frame, esp_ieee802154_tx_error_t error)
{
    ESP_EARLY_LOGI(RECEIVER_TAG, "tx failed, error %d", error);
}

/*===========================================================================*/
/*                              回调函数实现                                   */
/*===========================================================================*/

/**
 * @brief 数据接收回调
 * 
 * 处理流程：
 * 1. 根据通信模式过滤消息
 * 2. 打印接收信息
 * 3. 发送响应
 */
static void receiver_rx_callback(comm_rx_packet_t *packet)
{
    bool should_process = false;
    const char *mode_str = "Unknown";
    
    /* 根据模式判断是否处理 */
    switch (packet->frame.mode) {
        case COMM_MODE_UNICAST:
            /* 单播：检查目标地址 */
            if (packet->frame.dst_addr == comm_get_local_addr()) {
                should_process = true;
                g_unicast_rx_count++;
                mode_str = "Unicast";
            }
            break;
            
        case COMM_MODE_BROADCAST:
            /* 广播：所有节点都处理 */
            should_process = true;
            g_broadcast_rx_count++;
            mode_str = "Broadcast";
            break;
            
        case COMM_MODE_MULTICAST:
            /* 组播：检查是否在组内 */
            if (is_in_local_group(packet->frame.dst_addr)) {
                should_process = true;
                g_multicast_rx_count++;
                mode_str = "Multicast";
            }
            break;
            
        default:
            break;
    }
    
    if (!should_process) {
        rt_kprintf("[Filter] Message not for this node, ignoring\n");
        return;
    }
    
    /* 打印接收信息 */
    rt_kprintf("[RX] Mode=%s From=0x%04X To=0x%04X MsgID=%u RSSI=%d dBm\n", 
               mode_str, packet->frame.src_addr, packet->frame.dst_addr, 
               packet->frame.msg_id, packet->rssi);
    
    /* 打印有效载荷 */
    rt_kprintf("[Payload] ");
    for (uint8_t i = 0; i < packet->payload_len && i < 32; i++) {
        char c = packet->frame.payload[i];
        if (c >= 32 && c < 127) {
            rt_kprintf("%c", c);
        } else {
            rt_kprintf(".");
        }
    }
    rt_kprintf("\n");
    
    /* 根据本节点地址计算响应延迟，避免多节点同时响应造成冲突 */
    uint16_t delay = RESPONSE_DELAY_BASE_MS * (comm_get_local_addr() - COMM_SENDER_ADDR);
    rt_thread_mdelay(delay);
    
    /* 发送响应 */
    char response_data[32];
    rt_snprintf(response_data, sizeof(response_data), "ACK from 0x%04X", comm_get_local_addr());
    
    rt_kprintf("[TX-Response] To=0x%04X MsgID=%u\n", packet->frame.src_addr, packet->frame.msg_id);
    comm_send_response(packet, COMM_STATUS_OK, (uint8_t *)response_data, strlen(response_data));
    g_response_sent_count++;
}

/*===========================================================================*/
/*                              辅助函数                                       */
/*===========================================================================*/

/**
 * @brief 检查是否在本地组播组内
 */
static bool is_in_local_group(uint8_t group_id)
{
    for (uint8_t i = 0; i < g_local_group_count; i++) {
        if (g_local_groups[i].group_id == group_id) {
            /* 检查本地地址是否在该组的成员列表中 */
            for (uint8_t j = 0; j < g_local_groups[i].member_count; j++) {
                if (g_local_groups[i].members[j] == comm_get_local_addr()) {
                    return true;
                }
            }
        }
    }
    return false;
}

/**
 * @brief 添加到本地组播组
 */
static void add_to_local_group(uint8_t group_id, uint16_t *members, uint8_t count)
{
    if (g_local_group_count >= 4) {
        return;
    }
    
    g_local_groups[g_local_group_count].group_id = group_id;
    g_local_groups[g_local_group_count].member_count = count;
    memcpy(g_local_groups[g_local_group_count].members, members, count * sizeof(uint16_t));
    g_local_group_count++;
    
    /* 同时加入协议层的组播组 */
    comm_join_multicast_group(&g_local_groups[g_local_group_count - 1]);
}

/**
 * @brief 打印帮助信息
 */
static void print_receiver_help(void)
{
    rt_kprintf("\n");
    rt_kprintf("======================================================\n");
    rt_kprintf("  IEEE 802.15.4 Communication Experiment - Receiver \n");
    rt_kprintf("======================================================\n");
    rt_kprintf("  Commands:\n");
    rt_kprintf("    info   - Show node information\n");
    rt_kprintf("    stats  - Show statistics\n");
    rt_kprintf("    groups - Show multicast groups\n");
    rt_kprintf("    join <gid> - Join multicast group\n");
    rt_kprintf("    leave <gid> - Leave multicast group\n");
    rt_kprintf("    reset  - Reset statistics\n");
    rt_kprintf("    help   - Show this help\n");
    rt_kprintf("======================================================\n\n");
}

/*===========================================================================*/
/*                              MSH命令                                       */
/*===========================================================================*/

/**
 * @brief 显示节点信息
 */
static int cmd_rx_info(int argc, char **argv)
{
    rt_kprintf("\n");
    rt_kprintf("======== Receiver Node Info ========\n");
    rt_kprintf("Local Address:    0x%04X\n", comm_get_local_addr());
    rt_kprintf("Role:             Receiver\n");
    rt_kprintf("Multicast Groups: %u\n", g_local_group_count);
    for (uint8_t i = 0; i < g_local_group_count; i++) {
        rt_kprintf("  Group %u: ", g_local_groups[i].group_id);
        for (uint8_t j = 0; j < g_local_groups[i].member_count; j++) {
            rt_kprintf("0x%04X ", g_local_groups[i].members[j]);
        }
        rt_kprintf("\n");
    }
    rt_kprintf("====================================\n\n");
    return 0;
}
MSH_CMD_EXPORT_ALIAS(cmd_rx_info, rx_info, Show receiver node information);

/**
 * @brief 显示统计信息
 */
static int cmd_rx_stats(int argc, char **argv)
{
    comm_statistics_t stats;
    comm_get_statistics(&stats);
    
    rt_kprintf("\n");
    rt_kprintf("======== Receiver Statistics ========\n");
    rt_kprintf("Unicast RX:     %lu\n", g_unicast_rx_count);
    rt_kprintf("Broadcast RX:   %lu\n", g_broadcast_rx_count);
    rt_kprintf("Multicast RX:   %lu\n", g_multicast_rx_count);
    rt_kprintf("Response Sent:  %lu\n", g_response_sent_count);
    rt_kprintf("Total RX:       %lu\n", stats.rx_count);
    rt_kprintf("Duplicates:     %lu\n", stats.duplicate_count);
    rt_kprintf("=====================================\n\n");
    return 0;
}
MSH_CMD_EXPORT_ALIAS(cmd_rx_stats, rx_stats, Show receiver statistics);

/**
 * @brief 显示组播组
 */
static int cmd_rx_groups(int argc, char **argv)
{
    rt_kprintf("\n");
    rt_kprintf("======== Multicast Groups ========\n");
    if (g_local_group_count == 0) {
        rt_kprintf("No multicast groups joined\n");
    } else {
        for (uint8_t i = 0; i < g_local_group_count; i++) {
            rt_kprintf("Group %u: ", g_local_groups[i].group_id);
            for (uint8_t j = 0; j < g_local_groups[i].member_count; j++) {
                rt_kprintf("0x%04X ", g_local_groups[i].members[j]);
                if (g_local_groups[i].members[j] == comm_get_local_addr()) {
                    rt_kprintf("(me) ");
                }
            }
            rt_kprintf("\n");
        }
    }
    rt_kprintf("==================================\n\n");
    return 0;
}
MSH_CMD_EXPORT_ALIAS(cmd_rx_groups, rx_groups, Show multicast groups);

/**
 * @brief 重置统计
 */
static int cmd_rx_reset(int argc, char **argv)
{
    g_unicast_rx_count = 0;
    g_broadcast_rx_count = 0;
    g_multicast_rx_count = 0;
    g_response_sent_count = 0;
    comm_reset_statistics();
    rt_kprintf("[Stats] Statistics reset\n");
    return 0;
}
MSH_CMD_EXPORT_ALIAS(cmd_rx_reset, rx_reset, Reset receiver statistics);

/**
 * @brief 显示帮助
 */
static int cmd_rx_help(int argc, char **argv)
{
    print_receiver_help();
    return 0;
}
MSH_CMD_EXPORT_ALIAS(cmd_rx_help, rx_help, Show receiver help);

/**
 * @brief 设置本节点地址
 */
static int cmd_set_addr(int argc, char **argv)
{
    if (argc < 2) {
        rt_kprintf("Usage: set_addr <address>\n");
        rt_kprintf("Current address: 0x%04X\n", comm_get_local_addr());
        return 0;
    }
    
    uint16_t addr = strtol(argv[1], NULL, 16);
    comm_set_local_addr(addr);
    rt_kprintf("[Config] Address set to 0x%04X\n", addr);
    return 0;
}
MSH_CMD_EXPORT_ALIAS(cmd_set_addr, set_addr, Set local address: set_addr <hex_addr>);

/*===========================================================================*/
/*                              主函数                                        */
/*===========================================================================*/

int main(void)
{
    rt_kprintf("\n[Receiver] IEEE 802.15.4 Multi-Node Communication System\n\n");
    
    /* 配置通信参数 */
    comm_config_t config = {
        .local_addr = LOCAL_ADDR,
        .role = COMM_ROLE_RECEIVER,
        .response_timeout_ms = 500,
        .max_retries = 3,
        .enable_ack = true,
        .enable_auto_response = false,  /* 使用自定义响应逻辑 */
    };
    
    /* 初始化通信协议 */
    if (comm_protocol_init(&config) != RT_EOK) {
        rt_kprintf("[Error] Failed to init communication protocol!\n");
        return -1;
    }
    
    /* 设置接收回调 */
    comm_set_rx_callback(receiver_rx_callback);
    
    /* 加入默认组播组 */
    /* 组1: 包含 Receiver1 和 Receiver2 */
    uint16_t group1_members[] = {COMM_RECEIVER1_ADDR, COMM_RECEIVER2_ADDR};
    add_to_local_group(COMM_GROUP_ID_1, group1_members, 2);
    
    /* 组2: 包含 Receiver2 和 Receiver3 */
    uint16_t group2_members[] = {COMM_RECEIVER2_ADDR, COMM_RECEIVER3_ADDR};
    add_to_local_group(COMM_GROUP_ID_2, group2_members, 2);
    
    rt_kprintf("\n");
    rt_kprintf("[Init] Receiver initialized successfully!\n");
    rt_kprintf("[Init] Local Address: 0x%04X\n", LOCAL_ADDR);
    rt_kprintf("[Init] Joined multicast groups:\n");
    for (uint8_t i = 0; i < g_local_group_count; i++) {
        rt_kprintf("       Group %u: ", g_local_groups[i].group_id);
        bool in_group = false;
        for (uint8_t j = 0; j < g_local_groups[i].member_count; j++) {
            rt_kprintf("0x%04X ", g_local_groups[i].members[j]);
            if (g_local_groups[i].members[j] == LOCAL_ADDR) {
                in_group = true;
            }
        }
        rt_kprintf("%s\n", in_group ? "(member)" : "(not member)");
    }
    rt_kprintf("\n");
    rt_kprintf("[Ready] Waiting for messages...\n");
    rt_kprintf("Type 'rx_help' for available commands\n\n");
    
    /* 主循环 - 保持运行 */
    while (1) {
        rt_thread_mdelay(5000);
        
        /* 定期输出心跳 */
        rt_kprintf("[Heartbeat] Node 0x%04X alive, RX: U=%lu B=%lu M=%lu\n",
                   comm_get_local_addr(),
                   g_unicast_rx_count,
                   g_broadcast_rx_count,
                   g_multicast_rx_count);
    }
    
    return 0;
}
