/**
 * @file ieee802154_comm_protocol.c
 * @brief IEEE 802.15.4 多节点通信实验系统 - 协议层实现
 */

#include <string.h>
#include "ieee802154_comm_protocol.h"
#include "drv_802154.h"
#include "esp_ieee802154.h"
#include "esp_log.h"
#include "802154_proto.h"

/*===========================================================================*/
/*                              私有变量                                       */
/*===========================================================================*/

/* 通信配置 */
static comm_config_t g_comm_config = {
    .local_addr = COMM_SENDER_ADDR,
    .role = COMM_ROLE_SENDER,
    .response_timeout_ms = COMM_RESPONSE_TIMEOUT_MS,
    .max_retries = COMM_MAX_RETRIES,
    .enable_ack = true,
    .enable_auto_response = true,
};

/* 消息ID计数器 */
static uint16_t g_msg_id = 0;

/* 上次接收的消息ID（用于重复检测） */
static uint16_t g_last_rx_msg_id = 0xFFFF;
static uint16_t g_last_rx_src_addr = 0;

/* 通信统计 */
static comm_statistics_t g_statistics = {0};

/* 回调函数 */
static comm_rx_callback_t g_rx_callback = RT_NULL;
static comm_response_callback_t g_response_callback = RT_NULL;

/* 本地组播组成员资格（最多支持4个组） */
#define MAX_LOCAL_GROUPS    4
static comm_multicast_group_t g_local_groups[MAX_LOCAL_GROUPS];
static uint8_t g_local_group_count = 0;

/* 接收线程相关 */
static struct rt_semaphore g_rx_sem;
static uint8_t g_shared_frame[257] = {0};
static uint8_t g_shared_frame_len = 0;
static int8_t g_shared_rssi = 0;
static rt_thread_t g_rx_thread = RT_NULL;

/*===========================================================================*/
/*                              私有函数声明                                   */
/*===========================================================================*/

static void rx_handler_thread(void *parameter);
static void process_received_frame(uint8_t *raw_frame, uint8_t frame_len, int8_t rssi);
static rt_err_t send_frame(comm_frame_t *frame, uint8_t payload_len, uint16_t dst_short_addr);
static bool is_duplicate_packet(uint16_t src_addr, uint16_t msg_id);
static bool check_address_match(comm_frame_t *frame);
static uint8_t extract_payload_from_raw(uint8_t *raw_frame, uint8_t frame_len, comm_frame_t *out_frame);

/*===========================================================================*/
/*                              API实现                                       */
/*===========================================================================*/

rt_err_t comm_protocol_init(comm_config_t *config)
{
    rt_err_t result;
    
    if (config != RT_NULL) {
        memcpy(&g_comm_config, config, sizeof(comm_config_t));
    }
    
    /* 初始化信号量 */
    result = rt_sem_init(&g_rx_sem, "comm_sem", 0, RT_IPC_FLAG_PRIO);
    if (result != RT_EOK) {
        COMM_LOG_E("Failed to init semaphore");
        return result;
    }
    
    /* 创建接收处理线程 */
    g_rx_thread = rt_thread_create("comm_rx",
                                    rx_handler_thread,
                                    RT_NULL,
                                    4096,
                                    20,
                                    10);
    if (g_rx_thread != RT_NULL) {
        rt_thread_startup(g_rx_thread);
    } else {
        COMM_LOG_E("Failed to create rx thread");
        return -RT_ERROR;
    }
    
    /* 初始化802.15.4驱动 */
    bool is_receiver = (g_comm_config.role == COMM_ROLE_RECEIVER);
    ieee802154_Init(is_receiver);
    
    /* 设置短地址 */
    esp_ieee802154_set_short_address(g_comm_config.local_addr);
    
    /* 重置统计 */
    comm_reset_statistics();
    
    COMM_LOG_I("Protocol initialized, local_addr=0x%04X, role=%s", 
               g_comm_config.local_addr,
               is_receiver ? "Receiver" : "Sender");
    
    return RT_EOK;
}

void comm_set_local_addr(uint16_t addr)
{
    g_comm_config.local_addr = addr;
    esp_ieee802154_set_short_address(addr);
    COMM_LOG_I("Local address set to 0x%04X", addr);
}

uint16_t comm_get_local_addr(void)
{
    return g_comm_config.local_addr;
}

void comm_set_rx_callback(comm_rx_callback_t callback)
{
    g_rx_callback = callback;
}

void comm_set_response_callback(comm_response_callback_t callback)
{
    g_response_callback = callback;
}

rt_err_t comm_send_unicast(uint16_t dst_addr, const uint8_t *data, uint8_t len)
{
    comm_frame_t frame;
    
    if (dst_addr == COMM_INVALID_ADDR || dst_addr == COMM_BROADCAST_ADDR) {
        COMM_LOG_E("Invalid unicast address: 0x%04X", dst_addr);
        return -RT_EINVAL;
    }
    
    if (len > COMM_MAX_PAYLOAD_LEN) {
        COMM_LOG_E("Payload too long: %u > %u", len, COMM_MAX_PAYLOAD_LEN);
        return -RT_EINVAL;
    }
    
    memset(&frame, 0, sizeof(frame));
    frame.src_addr = g_comm_config.local_addr;
    frame.dst_addr = dst_addr;
    frame.msg_id = ++g_msg_id;
    frame.mode = COMM_MODE_UNICAST;
    frame.frame_type = COMM_FRAME_TYPE_DATA;
    
    if (data != RT_NULL && len > 0) {
        memcpy(frame.payload, data, len);
    }
    
    COMM_LOG_TX(COMM_MODE_UNICAST, dst_addr, frame.msg_id);
    
    return send_frame(&frame, len, dst_addr);
}

rt_err_t comm_send_broadcast(const uint8_t *data, uint8_t len)
{
    comm_frame_t frame;
    
    if (len > COMM_MAX_PAYLOAD_LEN) {
        COMM_LOG_E("Payload too long: %u > %u", len, COMM_MAX_PAYLOAD_LEN);
        return -RT_EINVAL;
    }
    
    memset(&frame, 0, sizeof(frame));
    frame.src_addr = g_comm_config.local_addr;
    frame.dst_addr = COMM_BROADCAST_ADDR;
    frame.msg_id = ++g_msg_id;
    frame.mode = COMM_MODE_BROADCAST;
    frame.frame_type = COMM_FRAME_TYPE_DATA;
    
    if (data != RT_NULL && len > 0) {
        memcpy(frame.payload, data, len);
    }
    
    COMM_LOG_TX(COMM_MODE_BROADCAST, COMM_BROADCAST_ADDR, frame.msg_id);
    
    /* 广播使用底层广播函数 */
    uint8_t total_len = COMM_FRAME_HEADER_LEN + len;
    send_broadcast(&frame, total_len);
    
    g_statistics.tx_count++;
    g_statistics.tx_success++;
    
    return RT_EOK;
}

rt_err_t comm_send_multicast(comm_multicast_group_t *group, const uint8_t *data, uint8_t len)
{
    comm_frame_t frame;
    
    if (group == RT_NULL || group->member_count == 0) {
        COMM_LOG_E("Invalid multicast group");
        return -RT_EINVAL;
    }
    
    if (len > COMM_MAX_PAYLOAD_LEN) {
        COMM_LOG_E("Payload too long: %u > %u", len, COMM_MAX_PAYLOAD_LEN);
        return -RT_EINVAL;
    }
    
    memset(&frame, 0, sizeof(frame));
    frame.src_addr = g_comm_config.local_addr;
    frame.dst_addr = group->group_id;  /* 组播模式下dst_addr存储组ID */
    frame.msg_id = ++g_msg_id;
    frame.mode = COMM_MODE_MULTICAST;
    frame.frame_type = COMM_FRAME_TYPE_DATA;
    
    if (data != RT_NULL && len > 0) {
        memcpy(frame.payload, data, len);
    }
    
    COMM_LOG_TX(COMM_MODE_MULTICAST, group->group_id, frame.msg_id);
    
    /* 组播通过广播方式发送，接收端根据组ID过滤 */
    uint8_t total_len = COMM_FRAME_HEADER_LEN + len;
    send_broadcast(&frame, total_len);
    
    g_statistics.tx_count++;
    g_statistics.tx_success++;
    
    return RT_EOK;
}

rt_err_t comm_send_response(comm_rx_packet_t *rx_packet, uint8_t status, const uint8_t *data, uint8_t len)
{
    comm_response_t response;
    
    if (rx_packet == RT_NULL) {
        COMM_LOG_E("Invalid rx_packet");
        return -RT_EINVAL;
    }
    
    if (len > sizeof(response.data)) {
        len = sizeof(response.data);
    }
    
    memset(&response, 0, sizeof(response));
    response.src_addr = g_comm_config.local_addr;
    response.dst_addr = rx_packet->frame.src_addr;
    response.msg_id = rx_packet->frame.msg_id;
    response.mode = rx_packet->frame.mode;
    response.frame_type = COMM_FRAME_TYPE_RESPONSE;
    response.status = status;
    response.rssi = rx_packet->rssi;
    
    if (data != RT_NULL && len > 0) {
        memcpy(response.data, data, len);
    }
    
    COMM_LOG_RESP(g_comm_config.local_addr, response.msg_id, status);
    
    /* 发送响应 */
    uint8_t total_len = COMM_FRAME_HEADER_LEN + 2 + len; /* +2 for status and rssi */
    send_direct_short(&response, total_len, response.dst_addr, g_comm_config.enable_ack);
    
    g_statistics.response_count++;
    
    return RT_EOK;
}

void comm_on_receive(uint8_t *frame, uint8_t frame_len, int8_t rssi)
{
    /* 将数据复制到共享缓冲区并通知处理线程 */
    if (frame_len > 0 && frame_len <= sizeof(g_shared_frame)) {
        memcpy(g_shared_frame, frame, frame_len);
        g_shared_frame_len = frame_len;
        g_shared_rssi = rssi;
        rt_sem_release(&g_rx_sem);
    }
}

bool comm_is_in_multicast_group(comm_multicast_group_t *group)
{
    if (group == RT_NULL) {
        return false;
    }
    
    for (uint8_t i = 0; i < group->member_count; i++) {
        if (group->members[i] == g_comm_config.local_addr) {
            return true;
        }
    }
    
    return false;
}

rt_err_t comm_join_multicast_group(comm_multicast_group_t *group)
{
    if (group == RT_NULL) {
        return -RT_EINVAL;
    }
    
    if (g_local_group_count >= MAX_LOCAL_GROUPS) {
        COMM_LOG_E("Max local groups reached");
        return -RT_EFULL;
    }
    
    /* 检查是否已经在该组 */
    for (uint8_t i = 0; i < g_local_group_count; i++) {
        if (g_local_groups[i].group_id == group->group_id) {
            return RT_EOK; /* 已经在组内 */
        }
    }
    
    /* 添加到本地组列表 */
    memcpy(&g_local_groups[g_local_group_count], group, sizeof(comm_multicast_group_t));
    g_local_group_count++;
    
    COMM_LOG_I("Joined multicast group %u", group->group_id);
    
    return RT_EOK;
}

rt_err_t comm_leave_multicast_group(comm_multicast_group_t *group)
{
    if (group == RT_NULL) {
        return -RT_EINVAL;
    }
    
    for (uint8_t i = 0; i < g_local_group_count; i++) {
        if (g_local_groups[i].group_id == group->group_id) {
            /* 移除组（移动后面的组填补空位） */
            for (uint8_t j = i; j < g_local_group_count - 1; j++) {
                memcpy(&g_local_groups[j], &g_local_groups[j + 1], sizeof(comm_multicast_group_t));
            }
            g_local_group_count--;
            COMM_LOG_I("Left multicast group %u", group->group_id);
            return RT_EOK;
        }
    }
    
    return -RT_ENOSYS; /* 不在该组内 */
}

rt_err_t comm_create_multicast_group(uint8_t group_id, uint16_t *members, uint8_t member_count, 
                                      comm_multicast_group_t *group)
{
    if (group == RT_NULL || members == RT_NULL) {
        return -RT_EINVAL;
    }
    
    if (member_count > COMM_GROUP_MAX_MEMBERS) {
        COMM_LOG_E("Too many members: %u > %u", member_count, COMM_GROUP_MAX_MEMBERS);
        return -RT_EINVAL;
    }
    
    group->group_id = group_id;
    group->member_count = member_count;
    memcpy(group->members, members, member_count * sizeof(uint16_t));
    
    COMM_LOG_I("Created multicast group %u with %u members", group_id, member_count);
    
    return RT_EOK;
}

void comm_get_statistics(comm_statistics_t *stats)
{
    if (stats != RT_NULL) {
        memcpy(stats, &g_statistics, sizeof(comm_statistics_t));
    }
}

void comm_reset_statistics(void)
{
    memset(&g_statistics, 0, sizeof(comm_statistics_t));
}

uint16_t comm_get_current_msg_id(void)
{
    return g_msg_id;
}

void comm_print_frame(comm_frame_t *frame, const char *prefix)
{
    if (frame == RT_NULL) {
        return;
    }
    
    const char *mode_str = "Unknown";
    switch (frame->mode) {
        case COMM_MODE_UNICAST:   mode_str = "Unicast";   break;
        case COMM_MODE_BROADCAST: mode_str = "Broadcast"; break;
        case COMM_MODE_MULTICAST: mode_str = "Multicast"; break;
    }
    
    const char *type_str = "Unknown";
    switch (frame->frame_type) {
        case COMM_FRAME_TYPE_DATA:     type_str = "Data";     break;
        case COMM_FRAME_TYPE_RESPONSE: type_str = "Response"; break;
        case COMM_FRAME_TYPE_ACK:      type_str = "ACK";      break;
    }
    
    rt_kprintf("[%s] Src=0x%04X Dst=0x%04X MsgID=%u Mode=%s Type=%s\n",
               prefix, frame->src_addr, frame->dst_addr, frame->msg_id, mode_str, type_str);
}

void comm_print_statistics(void)
{
    rt_kprintf("\n[Statistics]\n");
    rt_kprintf("  TX Count:    %lu\n", g_statistics.tx_count);
    rt_kprintf("  TX Success:  %lu\n", g_statistics.tx_success);
    rt_kprintf("  TX Failed:   %lu\n", g_statistics.tx_failed);
    rt_kprintf("  RX Count:    %lu\n", g_statistics.rx_count);
    rt_kprintf("  Response:    %lu\n", g_statistics.response_count);
    rt_kprintf("  Timeout:     %lu\n", g_statistics.timeout_count);
    rt_kprintf("  Duplicate:   %lu\n", g_statistics.duplicate_count);
    rt_kprintf("\n");
}

/*===========================================================================*/
/*                              私有函数实现                                   */
/*===========================================================================*/

static void rx_handler_thread(void *parameter)
{
    rt_err_t result;
    
    while (1) {
        result = rt_sem_take(&g_rx_sem, RT_WAITING_FOREVER);
        if (result == RT_EOK) {
            process_received_frame(g_shared_frame, g_shared_frame_len, g_shared_rssi);
        }
    }
}

static void process_received_frame(uint8_t *raw_frame, uint8_t frame_len, int8_t rssi)
{
    comm_rx_packet_t rx_packet;
    uint8_t payload_len;
    
    memset(&rx_packet, 0, sizeof(rx_packet));
    
    /* 从原始帧中提取应用层数据 */
    payload_len = extract_payload_from_raw(raw_frame, frame_len, &rx_packet.frame);
    if (payload_len == 0) {
        COMM_LOG_D("Failed to extract payload or not our frame");
        return;
    }
    
    rx_packet.payload_len = payload_len;
    rx_packet.rssi = rssi;
    rx_packet.timestamp = rt_tick_get();
    
    g_statistics.rx_count++;
    
    /* 检查是否是重复包 */
    if (is_duplicate_packet(rx_packet.frame.src_addr, rx_packet.frame.msg_id)) {
        g_statistics.duplicate_count++;
        COMM_LOG_D("Duplicate packet from 0x%04X, MsgID=%u", 
                   rx_packet.frame.src_addr, rx_packet.frame.msg_id);
        return;
    }
    
    /* 
     * 对于响应帧，跳过地址过滤
     * 响应帧的目标地址是原始请求的源地址，直接接收
     */
    if (rx_packet.frame.frame_type != COMM_FRAME_TYPE_RESPONSE) {
        /* 检查地址是否匹配（仅对数据帧） */
        if (!check_address_match(&rx_packet.frame)) {
            COMM_LOG_D("Address mismatch, ignoring");
            return;
        }
    }
    
    /* 打印接收日志 */
    COMM_LOG_RX(rx_packet.frame.src_addr, rx_packet.frame.msg_id, rssi);
    comm_print_frame(&rx_packet.frame, "RX");
    
    /* 根据帧类型处理 */
    if (rx_packet.frame.frame_type == COMM_FRAME_TYPE_RESPONSE) {
        /* 收到响应帧 */
        if (g_response_callback != RT_NULL) {
            g_response_callback((comm_response_t *)&rx_packet.frame);
        }
    } else if (rx_packet.frame.frame_type == COMM_FRAME_TYPE_DATA) {
        /* 收到数据帧 */
        if (g_rx_callback != RT_NULL) {
            g_rx_callback(&rx_packet);
        }
        
        /* 自动响应 */
        if (g_comm_config.enable_auto_response && g_comm_config.role == COMM_ROLE_RECEIVER) {
            comm_send_response(&rx_packet, COMM_STATUS_OK, RT_NULL, 0);
        }
    }
    
    /* 更新上次接收信息 */
    g_last_rx_msg_id = rx_packet.frame.msg_id;
    g_last_rx_src_addr = rx_packet.frame.src_addr;
}

static rt_err_t send_frame(comm_frame_t *frame, uint8_t payload_len, uint16_t dst_short_addr)
{
    uint8_t total_len = COMM_FRAME_HEADER_LEN + payload_len;
    
    g_statistics.tx_count++;
    
    /* 使用短地址发送 */
    send_direct_short(frame, total_len, dst_short_addr, g_comm_config.enable_ack);
    
    g_statistics.tx_success++;
    
    return RT_EOK;
}

static bool is_duplicate_packet(uint16_t src_addr, uint16_t msg_id)
{
    return (src_addr == g_last_rx_src_addr && msg_id == g_last_rx_msg_id);
}

static bool check_address_match(comm_frame_t *frame)
{
    uint16_t local_addr = g_comm_config.local_addr;
    
    switch (frame->mode) {
        case COMM_MODE_UNICAST:
            /* 单播：目标地址必须匹配本地地址 */
            return (frame->dst_addr == local_addr);
            
        case COMM_MODE_BROADCAST:
            /* 广播：所有节点接收 */
            return true;
            
        case COMM_MODE_MULTICAST:
            /* 组播：检查是否在组内 */
            for (uint8_t i = 0; i < g_local_group_count; i++) {
                if (g_local_groups[i].group_id == frame->dst_addr) {
                    /* 在该组的成员列表中查找本地地址 */
                    for (uint8_t j = 0; j < g_local_groups[i].member_count; j++) {
                        if (g_local_groups[i].members[j] == local_addr) {
                            return true;
                        }
                    }
                }
            }
            return false;
            
        default:
            return false;
    }
}

/**
 * @brief 从原始802.15.4帧中提取应用层数据
 * 
 * 802.15.4帧结构：
 * [长度(1B)][MAC头(7-23B)][应用数据(NB)][FCS(2B)]
 * 
 * MAC头包含：
 * - FC (2B): 帧控制字段
 * - SeqNum (1B): 序列号  
 * - DstPAN (2B): 目标PAN ID
 * - DstAddr (2B or 8B): 目标地址（根据FC中的地址模式）
 * - SrcPAN (2B): 源PAN ID（如果PAN未压缩）
 * - SrcAddr (2B or 8B): 源地址（根据FC中的地址模式）
 */
static uint8_t extract_payload_from_raw(uint8_t *raw_frame, uint8_t frame_len, comm_frame_t *out_frame)
{
    if (raw_frame == RT_NULL || out_frame == RT_NULL || frame_len < 12) {
        return 0;
    }
    
    uint8_t fcs_len = 2;
    uint8_t total_len = raw_frame[0];
    
    if (total_len < COMM_FRAME_HEADER_LEN + fcs_len) {
        return 0;
    }
    
    /* 解析帧控制字段 (FC) */
    uint8_t pos = 1;
    mac_fcs_t *fcs = (mac_fcs_t *)&raw_frame[pos];
    pos += 2;
    
    uint8_t dst_addr_mode = fcs->destAddrType;
    uint8_t src_addr_mode = fcs->srcAddrType;
    bool pan_compressed = fcs->panIdCompressed;
    
    /* 跳过序列号 */
    if (!fcs->sequenceNumberSuppression) {
        pos += 1;
    }
    
    /* 解析目标PAN ID和地址 */
    if (dst_addr_mode != ADDR_MODE_NONE) {
        pos += 2;  /* DstPAN */
        if (dst_addr_mode == ADDR_MODE_SHORT) {
            pos += 2;
        } else if (dst_addr_mode == ADDR_MODE_LONG) {
            pos += 8;
        }
    }
    
    /* 解析源PAN ID和地址 */
    if (src_addr_mode != ADDR_MODE_NONE) {
        /* 仅在未压缩时添加源PAN ID */
        if (!pan_compressed) {
            pos += 2;  /* SrcPAN */
        }
        if (src_addr_mode == ADDR_MODE_SHORT) {
            pos += 2;
        } else if (src_addr_mode == ADDR_MODE_LONG) {
            pos += 8;
        }
    }
    
    /* pos 现在指向应用数据的起点 */
    uint8_t mac_header_len = pos - 1;  /* 减去长度字节 */
    
    /* 验证帧长度 */
    if (total_len < mac_header_len + COMM_FRAME_HEADER_LEN + fcs_len) {
        COMM_LOG_D("Frame too short: total=%u, needed=%u", 
                   total_len, mac_header_len + COMM_FRAME_HEADER_LEN + fcs_len);
        return 0;
    }
    
    /* 应用数据起始位置和长度 */
    uint8_t *app_data = &raw_frame[pos];
    uint8_t app_data_len = total_len - mac_header_len - fcs_len;
    
    if (app_data_len < COMM_FRAME_HEADER_LEN) {
        COMM_LOG_D("Application data too short: %u < %u", app_data_len, COMM_FRAME_HEADER_LEN);
        return 0;
    }
    
    /* 复制帧头 */
    memcpy(out_frame, app_data, COMM_FRAME_HEADER_LEN);
    
    /* 复制有效载荷 */
    uint8_t payload_len = app_data_len - COMM_FRAME_HEADER_LEN;
    if (payload_len > 0 && payload_len <= COMM_MAX_PAYLOAD_LEN) {
        memcpy(out_frame->payload, app_data + COMM_FRAME_HEADER_LEN, payload_len);
    }
    
    COMM_LOG_D("Frame extracted: MAC=%u, AppData=%u, Payload=%u", 
               mac_header_len, app_data_len, payload_len);
    
    return payload_len;
}

/*===========================================================================*/
/*                              802.15.4回调函数                               */
/*===========================================================================*/

/**
 * @brief 802.15.4接收完成回调（供外部调用）
 */
void comm_ieee802154_receive_done(uint8_t *frame, esp_ieee802154_frame_info_t *frame_info)
{
    ESP_EARLY_LOGI(COMM_LOG_TAG, "rx OK, received %d bytes, rssi=%d", frame[0], frame_info->rssi);
    
    /* 转发到协议层处理 */
    comm_on_receive(frame, frame[0] + 1, frame_info->rssi);
    
    esp_ieee802154_receive_handle_done(frame);
}

/**
 * @brief 802.15.4接收失败回调
 */
void comm_ieee802154_receive_failed(uint16_t error)
{
    ESP_EARLY_LOGI(COMM_LOG_TAG, "rx failed, error %d", error);
}

/**
 * @brief 802.15.4发送完成回调
 */
void comm_ieee802154_transmit_done(const uint8_t *frame, const uint8_t *ack, 
                                    esp_ieee802154_frame_info_t *ack_frame_info)
{
    ESP_EARLY_LOGI(COMM_LOG_TAG, "tx OK, sent %d bytes, ack=%d", frame[0], ack != RT_NULL);
    
    if (ack != RT_NULL) {
        esp_ieee802154_receive_handle_done(ack);
    }
}

/**
 * @brief 802.15.4发送失败回调
 */
void comm_ieee802154_transmit_failed(const uint8_t *frame, esp_ieee802154_tx_error_t error)
{
    ESP_EARLY_LOGI(COMM_LOG_TAG, "tx failed, error %d", error);
    g_statistics.tx_failed++;
}
