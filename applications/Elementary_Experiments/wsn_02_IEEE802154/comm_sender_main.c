/**
 * @file comm_sender_main.c
 * @brief IEEE 802.15.4 多节点通信实验系统 - 发送端主程序
 * 
 * 功能说明：
 * 1. 支持单播、广播、组播三种通信模式
 * 2. 支持串口命令切换模式
 * 3. 支持响应接收和统计
 * 4. 支持实验流程自动运行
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

#define SENDER_TAG          "SENDER"

/* 发送节点地址 */
#define LOCAL_ADDR          COMM_SENDER_ADDR    /* 0x0001 */

/* 目标节点地址 */
#define RECEIVER1_ADDR      COMM_RECEIVER1_ADDR /* 0x0002 */
#define RECEIVER2_ADDR      COMM_RECEIVER2_ADDR /* 0x0003 */
#define RECEIVER3_ADDR      COMM_RECEIVER3_ADDR /* 0x0004 */

/* 通信间隔（毫秒） */
#define SEND_INTERVAL_MS    3000

/* 响应等待时间（毫秒） */
#define RESPONSE_WAIT_MS    1000

/* 每种模式的发送次数 */
#define SEND_COUNT_PER_MODE 3

/*===========================================================================*/
/*                              全局变量                                       */
/*===========================================================================*/

/* 当前通信模式 */
static comm_mode_t g_current_mode = COMM_MODE_UNICAST;

/* 当前单播目标地址 */
static uint16_t g_unicast_target = RECEIVER1_ADDR;

/* 组播组定义 */
static comm_multicast_group_t g_multicast_group;

/* 响应计数器 */
static volatile uint32_t g_response_count = 0;
static volatile uint32_t g_expected_responses = 0;

/* 命令处理信号量 */
static struct rt_semaphore g_cmd_sem;

/* 自动实验模式 */
static bool g_auto_experiment = false;

/* 实验运行标志 */
static bool g_running = true;

/*===========================================================================*/
/*                              函数声明                                       */
/*===========================================================================*/

static void sender_response_callback(comm_response_t *response);
static void sender_rx_callback(comm_rx_packet_t *packet);
static void print_help(void);
static void run_unicast_experiment(void);
static void run_broadcast_experiment(void);
static void run_multicast_experiment(void);
static void process_command(char *cmd);
static void cmd_thread_entry(void *parameter);
static void experiment_thread_entry(void *parameter);

/*===========================================================================*/
/*                              802.15.4回调函数                               */
/*===========================================================================*/

/**
 * @brief 802.15.4接收完成回调
 */
void esp_ieee802154_receive_done(uint8_t *frame, esp_ieee802154_frame_info_t *frame_info)
{
    ESP_EARLY_LOGI(SENDER_TAG, "rx OK, %d bytes, rssi=%d", frame[0], frame_info->rssi);
    
    /* 转发到协议层 */
    comm_on_receive(frame, frame[0] + 1, frame_info->rssi);
    
    esp_ieee802154_receive_handle_done(frame);
}

/**
 * @brief 802.15.4接收失败回调
 */
void esp_ieee802154_receive_failed(uint16_t error)
{
    ESP_EARLY_LOGI(SENDER_TAG, "rx failed, error %d", error);
}

/**
 * @brief 802.15.4发送完成回调
 */
void esp_ieee802154_transmit_done(const uint8_t *frame, const uint8_t *ack, 
                                   esp_ieee802154_frame_info_t *ack_frame_info)
{
    ESP_EARLY_LOGI(SENDER_TAG, "tx OK, sent %d bytes, ack=%d", frame[0], ack != RT_NULL);
    
    if (ack != RT_NULL) {
        esp_ieee802154_receive_handle_done(ack);
    }
}

/**
 * @brief 802.15.4发送失败回调
 */
void esp_ieee802154_transmit_failed(const uint8_t *frame, esp_ieee802154_tx_error_t error)
{
    ESP_EARLY_LOGI(SENDER_TAG, "tx failed, error %d", error);
}

/*===========================================================================*/
/*                              回调函数实现                                   */
/*===========================================================================*/

/**
 * @brief 响应接收回调
 */
static void sender_response_callback(comm_response_t *response)
{
    rt_kprintf("[Response] From=0x%04X MsgID=%u Status=%u RSSI=%d dBm\n",
               response->src_addr, response->msg_id, response->status, response->rssi);
    g_response_count++;
}

/**
 * @brief 数据接收回调（用于接收其他节点发来的数据）
 */
static void sender_rx_callback(comm_rx_packet_t *packet)
{
    rt_kprintf("\n[RX] Data from 0x%04X, MsgID=%u, RSSI=%d\n",
               packet->frame.src_addr, packet->frame.msg_id, packet->rssi);
}

/*===========================================================================*/
/*                              实验函数                                       */
/*===========================================================================*/

/**
 * @brief 运行单播实验
 */
static void run_unicast_experiment(void)
{
    rt_kprintf("\n[Experiment] Starting Unicast Test\n");
    
    uint16_t targets[] = {RECEIVER1_ADDR, RECEIVER2_ADDR, RECEIVER3_ADDR};
    int target_count = sizeof(targets) / sizeof(targets[0]);
    
    for (int t = 0; t < target_count && g_running; t++) {
        rt_kprintf("\n--- Sending to Node 0x%04X ---\n", targets[t]);
        
        for (int i = 0; i < SEND_COUNT_PER_MODE && g_running; i++) {
            char payload[32];
            rt_snprintf(payload, sizeof(payload), "Unicast Test #%d", i + 1);
            
            g_response_count = 0;
            g_expected_responses = 1;
            
            rt_kprintf("[Sender] Sending unicast to 0x%04X: \"%s\"\n", targets[t], payload);
            comm_send_unicast(targets[t], (uint8_t *)payload, strlen(payload));
            
            /* 等待响应 */
            rt_thread_mdelay(RESPONSE_WAIT_MS);
            
            if (g_response_count > 0) {
                rt_kprintf("[Result] Received %lu response(s)\n", g_response_count);
            } else {
                rt_kprintf("[Result] TIMEOUT - No response received\n");
            }
            
            rt_thread_mdelay(SEND_INTERVAL_MS - RESPONSE_WAIT_MS);
        }
    }
    
    rt_kprintf("\n[Unicast Experiment Complete]\n");
    comm_print_statistics();
}

/**
 * @brief 运行广播实验
 */
static void run_broadcast_experiment(void)
{
    rt_kprintf("\n[Experiment] Starting Broadcast Test\n");
    
    for (int i = 0; i < SEND_COUNT_PER_MODE && g_running; i++) {
        char payload[32];
        rt_snprintf(payload, sizeof(payload), "Broadcast Test #%d", i + 1);
        
        g_response_count = 0;
        g_expected_responses = 3;  /* 期望3个节点响应 */
        
        rt_kprintf("[Sender] Broadcasting: \"%s\"\n", payload);
        comm_send_broadcast((uint8_t *)payload, strlen(payload));
        
        /* 等待所有节点响应 */
        rt_thread_mdelay(RESPONSE_WAIT_MS * 2);  /* 广播等待时间更长 */
        
        rt_kprintf("[Result] Received %lu/%lu response(s)\n", 
                   g_response_count, g_expected_responses);
        
        rt_thread_mdelay(SEND_INTERVAL_MS);
    }
    
    rt_kprintf("\n[Broadcast Experiment Complete]\n");
    comm_print_statistics();
}

/**
 * @brief 运行组播实验
 */
static void run_multicast_experiment(void)
{
    rt_kprintf("\n[Experiment] Starting Multicast Test\n");
    
    /* 创建组播组（包含Receiver1和Receiver2） */
    uint16_t group_members[] = {RECEIVER1_ADDR, RECEIVER2_ADDR};
    comm_create_multicast_group(COMM_GROUP_ID_1, group_members, 2, &g_multicast_group);
    
    rt_kprintf("[Setup] Multicast Group %u: 0x%04X, 0x%04X\n", 
               g_multicast_group.group_id,
               g_multicast_group.members[0],
               g_multicast_group.members[1]);
    
    for (int i = 0; i < SEND_COUNT_PER_MODE && g_running; i++) {
        char payload[32];
        rt_snprintf(payload, sizeof(payload), "Multicast Test #%d", i + 1);
        
        g_response_count = 0;
        g_expected_responses = g_multicast_group.member_count;
        
        rt_kprintf("[Sender] Multicasting to Group %u: \"%s\"\n", 
                   g_multicast_group.group_id, payload);
        comm_send_multicast(&g_multicast_group, (uint8_t *)payload, strlen(payload));
        
        /* 等待组成员响应 */
        rt_thread_mdelay(RESPONSE_WAIT_MS * 2);
        
        rt_kprintf("[Result] Received %lu/%lu response(s)\n", 
                   g_response_count, g_expected_responses);
        
        rt_thread_mdelay(SEND_INTERVAL_MS);
    }
    
    rt_kprintf("\n[Multicast Experiment Complete]\n");
    comm_print_statistics();
}

/*===========================================================================*/
/*                              命令处理                                       */
/*===========================================================================*/

/**
 * @brief 打印帮助信息
 */
static void print_help(void)
{
    rt_kprintf("\n");
    rt_kprintf("======================================================\n");
    rt_kprintf("  IEEE 802.15.4 Communication Experiment - Sender   \n");
    rt_kprintf("======================================================\n");
    rt_kprintf("  Commands:\n");
    rt_kprintf("    u <addr> <msg>          - Send unicast to address\n");
    rt_kprintf("    b <msg>                 - Send broadcast\n");
    rt_kprintf("    m <msg>                 - Send multicast\n");
    rt_kprintf("    t <addr>                - Set unicast target address\n");
    rt_kprintf("    exp 1                   - Run unicast experiment\n");
    rt_kprintf("    exp 2                   - Run broadcast experiment\n");
    rt_kprintf("    exp 3                   - Run multicast experiment\n");
    rt_kprintf("    exp all                 - Run all experiments\n");
    rt_kprintf("    s                       - Show statistics\n");
    rt_kprintf("    r                       - Reset statistics\n");
    rt_kprintf("    h                       - Show this help\n");
    rt_kprintf("    q                       - Stop current experiment\n");
    rt_kprintf("======================================================\n");
    rt_kprintf("\n");
    rt_kprintf("Current Mode: %s\n", 
               g_current_mode == COMM_MODE_UNICAST ? "Unicast" :
               g_current_mode == COMM_MODE_BROADCAST ? "Broadcast" : "Multicast");
    rt_kprintf("Unicast Target: 0x%04X\n", g_unicast_target);
    rt_kprintf("Local Address: 0x%04X\n", comm_get_local_addr());
    rt_kprintf("\n");
}

/**
 * @brief 处理命令
 */
static void process_command(char *cmd)
{
    char payload[64];
    uint16_t addr;
    
    if (cmd[0] == '1') {
        g_current_mode = COMM_MODE_UNICAST;
        rt_kprintf("[Mode] Switched to Unicast\n");
    }
    else if (cmd[0] == '2') {
        g_current_mode = COMM_MODE_BROADCAST;
        rt_kprintf("[Mode] Switched to Broadcast\n");
    }
    else if (cmd[0] == '3') {
        g_current_mode = COMM_MODE_MULTICAST;
        rt_kprintf("[Mode] Switched to Multicast\n");
    }
    else if (cmd[0] == 'u' && cmd[1] == ' ') {
        /* 解析: u <addr> <msg> */
        if (sscanf(cmd + 2, "%hx %63s", &addr, payload) >= 1) {
            if (strlen(payload) == 0) {
                strcpy(payload, "Hello");
            }
            rt_kprintf("[Send] Unicast to 0x%04X: %s\n", addr, payload);
            g_response_count = 0;
            g_expected_responses = 1;
            comm_send_unicast(addr, (uint8_t *)payload, strlen(payload));
        }
    }
    else if (cmd[0] == 'b' && (cmd[1] == ' ' || cmd[1] == '\0')) {
        /* 解析: b <msg> */
        if (cmd[1] == ' ' && strlen(cmd + 2) > 0) {
            strncpy(payload, cmd + 2, sizeof(payload) - 1);
        } else {
            strcpy(payload, "Broadcast Hello");
        }
        rt_kprintf("[Send] Broadcast: %s\n", payload);
        g_response_count = 0;
        g_expected_responses = 3;
        comm_send_broadcast((uint8_t *)payload, strlen(payload));
    }
    else if (cmd[0] == 'm' && (cmd[1] == ' ' || cmd[1] == '\0')) {
        /* 解析: m <msg> */
        if (cmd[1] == ' ' && strlen(cmd + 2) > 0) {
            strncpy(payload, cmd + 2, sizeof(payload) - 1);
        } else {
            strcpy(payload, "Multicast Hello");
        }
        rt_kprintf("[Send] Multicast: %s\n", payload);
        g_response_count = 0;
        g_expected_responses = g_multicast_group.member_count;
        comm_send_multicast(&g_multicast_group, (uint8_t *)payload, strlen(payload));
    }
    else if (cmd[0] == 't' && cmd[1] == ' ') {
        /* 解析: t <addr> */
        if (sscanf(cmd + 2, "%hx", &addr) == 1) {
            g_unicast_target = addr;
            rt_kprintf("[Config] Unicast target set to 0x%04X\n", addr);
        }
    }
    else if (cmd[0] == 'a') {
        rt_kprintf("\n=== Running All Experiments ===\n");
        g_running = true;
        comm_reset_statistics();
        run_unicast_experiment();
        if (g_running) run_broadcast_experiment();
        if (g_running) run_multicast_experiment();
        rt_kprintf("\n=== All Experiments Complete ===\n");
    }
    else if (strcmp(cmd, "exp1") == 0) {
        g_running = true;
        comm_reset_statistics();
        run_unicast_experiment();
    }
    else if (strcmp(cmd, "exp2") == 0) {
        g_running = true;
        comm_reset_statistics();
        run_broadcast_experiment();
    }
    else if (strcmp(cmd, "exp3") == 0) {
        g_running = true;
        comm_reset_statistics();
        run_multicast_experiment();
    }
    else if (cmd[0] == 's') {
        comm_print_statistics();
    }
    else if (cmd[0] == 'r') {
        comm_reset_statistics();
        rt_kprintf("[Stats] Statistics reset\n");
    }
    else if (cmd[0] == 'q') {
        g_running = false;
        rt_kprintf("[Control] Stopping experiment...\n");
    }
    else if (cmd[0] == 'h' || cmd[0] == '?') {
        print_help();
    }
    else {
        rt_kprintf("[Error] Unknown command: %s (type 'h' for help)\n", cmd);
    }
}

/**
 * @brief 命令处理线程（简化版，使用finsh命令代替）
 */
static void cmd_thread_entry(void *parameter)
{
    /* 这里可以实现非阻塞的命令读取 */
    /* 当前实现使用finsh命令，所以此线程仅作为占位 */
    while (1) {
        rt_thread_mdelay(1000);
    }
}

/*===========================================================================*/
/*                              MSH命令导出                                   */
/*===========================================================================*/

/**
 * @brief MSH命令：发送单播
 */
static int cmd_unicast(int argc, char **argv)
{
    uint16_t addr = g_unicast_target;
    char *msg = "Hello";
    
    if (argc >= 2) {
        addr = strtol(argv[1], NULL, 16);
    }
    if (argc >= 3) {
        msg = argv[2];
    }
    
    rt_kprintf("[Send] Unicast to 0x%04X: %s\n", addr, msg);
    g_response_count = 0;
    comm_send_unicast(addr, (uint8_t *)msg, strlen(msg));
    
    return 0;
}
MSH_CMD_EXPORT_ALIAS(cmd_unicast, u, Send unicast message: u [addr] [msg]);
MSH_CMD_EXPORT_ALIAS(cmd_unicast, unicast, Send unicast message: unicast [addr] [msg]);

/**
 * @brief MSH命令：发送广播
 */
static int cmd_broadcast(int argc, char **argv)
{
    char *msg = "Broadcast Hello";
    
    if (argc >= 2) {
        msg = argv[1];
    }
    
    rt_kprintf("[Send] Broadcast: %s\n", msg);
    g_response_count = 0;
    comm_send_broadcast((uint8_t *)msg, strlen(msg));
    
    return 0;
}
MSH_CMD_EXPORT_ALIAS(cmd_broadcast, b, Send broadcast message: b [msg]);
MSH_CMD_EXPORT_ALIAS(cmd_broadcast, broadcast, Send broadcast message: broadcast [msg]);

/**
 * @brief MSH命令：发送组播
 */
static int cmd_multicast(int argc, char **argv)
{
    char *msg = "Multicast Hello";
    
    if (argc >= 2) {
        msg = argv[1];
    }
    
    rt_kprintf("[Send] Multicast to Group %u: %s\n", g_multicast_group.group_id, msg);
    g_response_count = 0;
    comm_send_multicast(&g_multicast_group, (uint8_t *)msg, strlen(msg));
    
    return 0;
}
MSH_CMD_EXPORT_ALIAS(cmd_multicast, m, Send multicast message: m [msg]);
MSH_CMD_EXPORT_ALIAS(cmd_multicast, multicast, Send multicast message: multicast [msg]);

/**
 * @brief MSH命令：运行实验
 */
static int cmd_exp(int argc, char **argv)
{
    if (argc < 2) {
        rt_kprintf("Usage:\n");
        rt_kprintf("  exp 1\n");
        rt_kprintf("  exp 2\n");
        rt_kprintf("  exp 3\n");
        rt_kprintf("  exp all\n");
        rt_kprintf("  1 - Unicast experiment\n");
        rt_kprintf("  2 - Broadcast experiment\n");
        rt_kprintf("  3 - Multicast experiment\n");
        rt_kprintf("  all - Run all experiments\n");
        return 0;
    }
    
    g_running = true;
    comm_reset_statistics();
    
    if (strcmp(argv[1], "1") == 0) {
        run_unicast_experiment();
    } else if (strcmp(argv[1], "2") == 0) {
        run_broadcast_experiment();
    } else if (strcmp(argv[1], "3") == 0) {
        run_multicast_experiment();
    } else if (strcmp(argv[1], "all") == 0) {
        run_unicast_experiment();
        if (g_running) run_broadcast_experiment();
        if (g_running) run_multicast_experiment();
    }
    
    return 0;
}
MSH_CMD_EXPORT_ALIAS(cmd_exp, exp, Run experiment: exp 1 | exp 2 | exp 3 | exp all);

/**
 * @brief MSH命令：运行全部实验
 */
static int cmd_exp_all(int argc, char **argv)
{
    g_running = true;
    comm_reset_statistics();
    run_unicast_experiment();
    if (g_running) run_broadcast_experiment();
    if (g_running) run_multicast_experiment();
    return 0;
}

/**
 * @brief MSH命令：显示统计
 */
static int cmd_stats(int argc, char **argv)
{
    comm_print_statistics();
    return 0;
}
MSH_CMD_EXPORT_ALIAS(cmd_stats, s, Show communication statistics);
MSH_CMD_EXPORT_ALIAS(cmd_stats, stats, Show communication statistics);

/**
 * @brief MSH命令：重置统计
 */
static int cmd_reset(int argc, char **argv)
{
    comm_reset_statistics();
    rt_kprintf("[Stats] Statistics reset\n");
    return 0;
}
MSH_CMD_EXPORT_ALIAS(cmd_reset, r, Reset communication statistics);
MSH_CMD_EXPORT_ALIAS(cmd_reset, reset, Reset communication statistics);

/**
 * @brief MSH命令：停止实验
 */
static int cmd_stop(int argc, char **argv)
{
    g_running = false;
    rt_kprintf("[Control] Stopping...\n");
    return 0;
}
MSH_CMD_EXPORT_ALIAS(cmd_stop, q, Stop current experiment);
MSH_CMD_EXPORT_ALIAS(cmd_stop, stop, Stop current experiment);

/**
 * @brief MSH命令：设置目标地址
 */
static int cmd_target(int argc, char **argv)
{
    if (argc < 2) {
        rt_kprintf("Current unicast target: 0x%04X\n", g_unicast_target);
        rt_kprintf("Usage: target <addr>\n");
        return 0;
    }
    
    g_unicast_target = strtol(argv[1], NULL, 16);
    rt_kprintf("[Config] Unicast target set to 0x%04X\n", g_unicast_target);
    return 0;
}
MSH_CMD_EXPORT_ALIAS(cmd_target, t, Set unicast target: t <addr>);
MSH_CMD_EXPORT_ALIAS(cmd_target, target, Set unicast target: target <addr>);

/**
 * @brief MSH命令：显示帮助
 */
static int cmd_comm_help(int argc, char **argv)
{
    print_help();
    return 0;
}
MSH_CMD_EXPORT_ALIAS(cmd_comm_help, h, Show communication commands help);

/*===========================================================================*/
/*                              主函数                                        */
/*===========================================================================*/

int main(void)
{
    /* 802.15.4 路径不经过 drv_wlan_init——esp_timer 需在此提前初始化
       （PHY PLL 跟踪定时器 phy_track_pll_init 依赖 esp_timer_create，
       未初始化时返回 ESP_ERR_INVALID_STATE 并经 ESP_ERROR_CHECK 触发 abort） */
    {
        extern int esp_timer_init(void);
        esp_timer_init();
    }
    rt_kprintf("\n[Sender] IEEE 802.15.4 Multi-Node Communication System\n\n");
    
    /* 配置通信参数 */
    comm_config_t config = {
        .local_addr = LOCAL_ADDR,
        .role = COMM_ROLE_SENDER,
        .response_timeout_ms = RESPONSE_WAIT_MS,
        .max_retries = 3,
        .enable_ack = true,
        .enable_auto_response = false,  /* Sender不自动响应 */
    };
    
    /* 初始化通信协议 */
    if (comm_protocol_init(&config) != RT_EOK) {
        rt_kprintf("[Error] Failed to init communication protocol!\n");
        return -1;
    }
    
    /* 设置回调函数 */
    comm_set_response_callback(sender_response_callback);
    comm_set_rx_callback(sender_rx_callback);
    
    /* 创建默认组播组 */
    uint16_t default_group_members[] = {RECEIVER1_ADDR, RECEIVER2_ADDR};
    comm_create_multicast_group(COMM_GROUP_ID_1, default_group_members, 2, &g_multicast_group);
    
    rt_kprintf("\n");
    rt_kprintf("[Init] Sender initialized successfully!\n");
    rt_kprintf("[Init] Local Address: 0x%04X\n", LOCAL_ADDR);
    rt_kprintf("[Init] Receiver addresses: 0x%04X, 0x%04X, 0x%04X\n", 
               RECEIVER1_ADDR, RECEIVER2_ADDR, RECEIVER3_ADDR);
    rt_kprintf("[Init] Default multicast group: %u (members: 0x%04X, 0x%04X)\n",
               g_multicast_group.group_id,
               g_multicast_group.members[0],
               g_multicast_group.members[1]);
    rt_kprintf("\n");
    rt_kprintf("Type 'h' or 'comm_help' for available commands\n\n");
    
    /* 主循环 */
    while (1) {
        rt_thread_mdelay(5000);
        
        /* 可以在这里添加自动发送逻辑 */
        if (g_auto_experiment) {
            /* 自动实验模式 */
        }
    }
    
    return 0;
}
