/**************************************************************************
   第4个实验，WSN的时间同步实验，基于TPSN算法
   功能：多个从节点（TimeSyncRequester）通过UART1接收上位机的时间同步命令,
        向主节点（TimeSyncProvider）发送时间同步请求, 
        将T1(发送时间同步请求时刻),T2,T3和T4(接收到主节点消息时刻)
        代入时间偏移结算函数计算和主节点的时间偏移量,
        然后对本节点进行时间校准和同步

    从节点编译烧入ESP32C6后, RGB灯会以0.5秒亮暗交替闪烁    
***************************************************************************/

/**************************************************************************
    注意！！！
        
    编译烧写不同的从节点时，需要修改 ID、序列号 等4个数据，分别是：
    #define SHORT_TEST_SENDER 0x5671     // 源短地址，0x5672，0x5673，0x5674
    #define LOCAL_ID  0x71               //源id，0x72，0x73，0x74
    #define LOCAL_NUM 5671               //源序列号，5672，5673，5674
    #define PACKET_TYPE_TIMESYNC   0x71  // 本节点时间同步包，0x72，0x73，0x74

    已有代码是通过UART0接收电脑命令让从节点发起时间同步操作， 具体命令是：
    （1）发送"send"执行发送时间同步请求；
    （2）发送"change+/-"模拟本节点时间偏移。
    也可自行修改代码，改为通过按键发起时间同步、或定时发起时间同步（比如每10分钟）

***************************************************************************/

#include <string.h>
#include <nvs_flash.h>
#include <esp_ieee802154.h>
#include <esp_log.h>
#include <esp_phy_init.h>
#include <esp_mac.h>
#include "802154_proto.h"
#include "sdkconfig.h"
#include "timestamp_utils.h"
#include "drivers/ieee802154.h"
#include "rtthread.h"
#include <rtdevice.h>
#include "driver/gpio.h"
#include "led_strip.h" 
#include "drv_uart.h"

#define TAG "main"
#define RADIO_TAG "ieee802154"

#define PANID 0x4242
#define CHANNEL 19

#define SHORT_TEST_SENDER 0x5671     // 源短地址
#define LOCAL_ID  0x71               // 源id
#define LOCAL_NUM 5671               // 源序列号
#define SHORT_TEST_RECEIVER 0x1111   // 目的短地址

#define PACKET_TYPE_TIMESYNC   0x71  // 本节点时间同步包
#define PACKET_TYPE_HEARTBEAT  0xac  // 公用心跳包

#define BLINK_GPIO BLINK_STRIP_GPIO
#define LED_BLINK_INTERVAL_MS 500

typedef struct __attribute__((packed)) {
    uint8_t packet_type;      
    uint8_t node_id;          
    uint16_t sequence_num;    
    uint32_t timestamp;       
} heartbeat_packet_t;

typedef struct {
    led_strip_handle_t strip;
    uint8_t led_state;
    int64_t last_toggle_time;
    uint32_t blink_interval_us;
    uint8_t red;
    uint8_t green;
    uint8_t blue;
} rgb_controller_t;

static uint8_t packet[257] = {0};
static uint8_t size = 1;
static rt_mutex_t uart_mutex = RT_NULL;
static int64_t manual_offset = 0;
static int64_t time_offset = 0;
static int64_t send_offset = 220000;
static int reset_flag = 0;
static int64_t wait_time = 0;

static rgb_controller_t rgb_ctrl = {
    .led_state = 1,
    .last_toggle_time = 0,
    .blink_interval_us = LED_BLINK_INTERVAL_MS * 1000,
    .red = 0,
    .green = 0,
    .blue = 16
};

static int64_t t4_hardware = 0;

// 获取包含所有偏移的总时间
int64_t get_total_time_with_offset(void)
{
    int64_t result=get_hardware_timestamp_us();
    return result+time_offset+manual_offset-send_offset;
}

void esp_ieee802154_receive_done(uint8_t *frame, esp_ieee802154_frame_info_t *frame_info)
{
    t4_hardware = get_total_time_with_offset();
    ESP_EARLY_LOGI(RADIO_TAG, "rx OK, received %d bytes", frame[0]);
    
    uint8_t header_length = 15;
    uint8_t data_start = 1 + header_length;
    packet[0] = frame[0];
    size = 1;
    
    if (data_start < frame[0] && frame[0] <= 256) {
        for (uint8_t idx = data_start; idx < frame[0]; idx++) {
            packet[size++] = frame[idx];
        }
    }
    esp_ieee802154_receive_handle_done(frame);
}

void esp_ieee802154_receive_failed(uint16_t error)
{
    ESP_EARLY_LOGI(RADIO_TAG, "rx failed, error %d", error);
}

void esp_ieee802154_receive_sfd_done(void)
{
    ESP_EARLY_LOGI(RADIO_TAG, "rx sfd done, Radio state: %d", esp_ieee802154_get_state());
}

void esp_ieee802154_transmit_done(const uint8_t *frame, const uint8_t *ack, esp_ieee802154_frame_info_t *ack_frame_info)
{
    ESP_EARLY_LOGI(RADIO_TAG, "tx OK, sent %d bytes, ack %d", frame[0], ack != NULL);
    if (ack != NULL) {
        ESP_EARLY_LOGI(TAG, "Rx ack %d bytes", ack[0]);
    }
}

void esp_ieee802154_transmit_failed(const uint8_t *frame, esp_ieee802154_tx_error_t error)
{
    ESP_EARLY_LOGI(RADIO_TAG, "tx failed, error %d", error);
}

void esp_ieee802154_transmit_sfd_done(uint8_t *frame)
{
    ESP_EARLY_LOGI(RADIO_TAG, "tx sfd done");
}

void rgb_led_init(void) {
    ESP_LOGI(TAG, "配置RGB LED, GPIO=%d", BLINK_GPIO);
    
    led_strip_config_t strip_config = {
        .strip_gpio_num = BLINK_GPIO,
        .max_leds = 1,
    };
    
    led_strip_rmt_config_t rmt_config = {
        .resolution_hz = 10 * 1000 * 1000,
        .flags.with_dma = false,
    };
    
    ESP_ERROR_CHECK(led_strip_new_rmt_device(&strip_config, &rmt_config, &rgb_ctrl.strip));
    led_strip_clear(rgb_ctrl.strip);
    
    rgb_ctrl.last_toggle_time = get_total_time_with_offset();
    
    ESP_LOGI(TAG, "RGB LED初始化完成");
}

void rgb_led_set_color(uint8_t red, uint8_t green, uint8_t blue) {
    if (rgb_ctrl.strip) {
        led_strip_set_pixel(rgb_ctrl.strip, 0, red, green, blue);
        led_strip_refresh(rgb_ctrl.strip);
    }
}

void rgb_led_update(void) {
    int64_t current_time = get_total_time_with_offset();
    int64_t elapsed = current_time - rgb_ctrl.last_toggle_time;
    
    if (reset_flag == 1) {
        if (rgb_ctrl.led_state) {
            rgb_ctrl.led_state = 0;
            led_strip_clear(rgb_ctrl.strip);
        }
        if (elapsed >= rgb_ctrl.blink_interval_us * 6) {
            ESP_LOGI(TAG, "总重置时间:%lld", get_total_time_with_offset() - rgb_ctrl.last_toggle_time);
            reset_flag = 0;
            rgb_ctrl.last_toggle_time = current_time;
        }
    } else {
        if (elapsed >= rgb_ctrl.blink_interval_us) {
            rgb_ctrl.led_state = !rgb_ctrl.led_state;
            rgb_ctrl.led_state ? rgb_led_set_color(rgb_ctrl.red, rgb_ctrl.green, rgb_ctrl.blue) : led_strip_clear(rgb_ctrl.strip);
            rgb_ctrl.last_toggle_time = current_time;
        }
    }
}

void send_heartbeat_packet(void)
{
    heartbeat_packet_t heartbeat = {
        .packet_type = PACKET_TYPE_HEARTBEAT,
        .node_id = LOCAL_ID,
        .sequence_num = LOCAL_NUM,
        .timestamp = (uint32_t)(get_total_time_with_offset() / 1000)
    };
    
    ESP_LOGD(TAG, "发送心跳包: 源节点号=%d, 发往节点ID=0x%02X", heartbeat.sequence_num, heartbeat.node_id);
    
    uint8_t buffer[256];
    uint16_t pan_id = PANID;
    esp_ieee802154_set_panid(pan_id);

    uint8_t eui64[8];
    esp_ieee802154_get_extended_address(eui64);

    ieee802154_address_t src = {
        .mode = ADDR_MODE_LONG,
        .long_address = {eui64[0], eui64[1], eui64[2], eui64[3], eui64[4], eui64[5], eui64[6], eui64[7]}
    };

    ieee802154_address_t dst = {
        .mode = ADDR_MODE_SHORT,
        .short_address = SHORT_TEST_RECEIVER
    };

    uint16_t dst_pan = PANID;

    uint8_t hdr_len = ieee802154_header(&pan_id, &src, &dst_pan, &dst, false, &buffer[1], sizeof(buffer) - 1);
    
    memcpy(&buffer[1 + hdr_len], &heartbeat, sizeof(heartbeat_packet_t));
    
    buffer[hdr_len + sizeof(heartbeat_packet_t) + 1] = 0xFF;
    buffer[0] = hdr_len + sizeof(heartbeat_packet_t) + 2;

    esp_ieee802154_transmit(buffer, false);
    ESP_LOGD(TAG, "发送心跳包");
}

void send_timesync_packet(uint16_t pan_id, uint16_t dst_short, bool ack)
{
    int64_t send_data[1] = {0};
    send_data[0] = get_total_time_with_offset();
    
    ESP_LOGI(TAG, "发送时间同步请求, T1=%lld us", send_data[0]);
    uint8_t buffer[256];
    esp_ieee802154_set_panid(pan_id);

    uint8_t eui64[8];
    esp_ieee802154_get_extended_address(eui64);

    ieee802154_address_t src = {
        .mode = ADDR_MODE_LONG,
        .long_address = {eui64[0], eui64[1], eui64[2], eui64[3], eui64[4], eui64[5], eui64[6], eui64[7]}
    };

    ieee802154_address_t dst = {
        .mode = ADDR_MODE_SHORT,
        .short_address = dst_short
    };

    uint16_t dst_pan = PANID;

    uint8_t hdr_len = ieee802154_header(&pan_id, &src, &dst_pan, &dst, ack, &buffer[1], sizeof(buffer) - 1);

    uint8_t packet_type = PACKET_TYPE_TIMESYNC;
    memcpy(&buffer[1 + hdr_len], &packet_type, 1);
    
    uint8_t data_size = sizeof(int64_t) * 1;
    memcpy(&buffer[1 + hdr_len + 1], send_data, data_size);

    buffer[1 + hdr_len + data_size + 1] = 0xFF;
    buffer[0] = hdr_len + data_size + 3;
        
    esp_ieee802154_transmit(buffer, false);
}

static void payload_handler_task(void *parameter)
{ 
    while (1) {
        if (size > 1) {
            uint8_t data_length = size - 2 - 1;
            uint8_t packet_type = packet[1];

            if (packet_type == PACKET_TYPE_HEARTBEAT && data_length + 1 >= sizeof(heartbeat_packet_t)) {
                heartbeat_packet_t *hb = (heartbeat_packet_t *)&packet[1];
                
                ESP_LOGI(TAG, "收到心跳包: 来自节点0x%02X, 序列号=%d", 
                        hb->node_id, hb->sequence_num);
            } else if (packet_type == PACKET_TYPE_TIMESYNC) {
                if (data_length >= sizeof(int64_t) && (data_length % sizeof(int64_t) == 0)) {
                    int64_t *received = (int64_t*)&packet[2];
                    int64_t t1 = received[0];
                    int64_t t2 = received[1];
                    int64_t t3 = received[2];
                    int64_t t4 = t4_hardware;
                    
                    int64_t forward_delay = t2 - t1;
                    int64_t reverse_delay = t4 - t3;
                    wait_time = (forward_delay + reverse_delay) / 2;
                    
                    int64_t offset = calculate_time_offset(t1, t2, t3, t4);
                    
                    ESP_LOGI(TAG, "开始重置RGB闪烁！！！");
                    
                    time_offset = offset;

                    reset_flag = 1;

                    ESP_LOGI(TAG, "时间同步计算:");
                    ESP_LOGI(TAG, "T1(本节点发送)=%lld, T2(主节点接收)=%lld", t1, t2);
                    ESP_LOGI(TAG, "T3(主节点发送)=%lld, T4(本节点接收)=%lld", t3, t4);
                    ESP_LOGI(TAG, "计算时间偏移: %lld us", offset);
                    ESP_LOGI(TAG, "传播延迟: %lld us", wait_time);
                    
                    printf("时间偏移:%lld us\r\n", offset);
                    ESP_LOGI(TAG, "时间同步完成");
                }
            } else {
                ESP_LOGW(TAG, "未知包类型: 0x%02X,数据字节：%d", packet_type, data_length);
            }
            
            size = 1;
        }
        rt_thread_mdelay(5);
    }
}

#define UART_BUF_SIZE 256
#define UART_BAUD_RATE 115200

static struct {
    rt_device_t uart_dev;
    char rx_buffer[UART_BUF_SIZE];
    rt_size_t rx_length;
} uart0_ctrl;


static void process_uart_command(const char* command)
{
    if (strncmp(command, "send", 4) == 0) {
        ESP_LOGI(TAG, "收到命令: send - 发送时间同步请求");
        if (rt_mutex_take(uart_mutex, 100) == RT_EOK) {
            send_timesync_packet(PANID, SHORT_TEST_RECEIVER, false);
            rt_mutex_release(uart_mutex);
            send_offset +=220000;
            const char* response = "命令执行: 已发送时间同步请求\n";
            rt_kprintf("%s", response);
        } else {
            ESP_LOGE(TAG, "获取互斥锁超时");
        }
    } else if (strncmp(command, "status", 6) == 0) {
        int64_t current_time = get_total_time_with_offset();
        int64_t total_offset = time_offset + manual_offset;
        char response[128];
        int len = snprintf(response, sizeof(response), 
                         "状态信息:\r\n"
                         "当前时间: %lld us\r\n"
                         "TPSN同步偏移: %lld us\r\n"
                         "手动模拟偏移: %lld us\r\n"
                         "总时间偏移: %lld us\r\n", 
                         current_time, time_offset, manual_offset, total_offset);
        if (len > 0) {
            rt_kprintf("%s", response);
        }
    } else if (strncmp(command, "change+", 7) == 0) {
        ESP_LOGI(TAG, "收到命令: change+ - 手动增加时间偏移3000us");
        manual_offset += 3000;
        char response[80];
        int64_t current_time = get_total_time_with_offset();
        int len = snprintf(response, sizeof(response), 
                         "命令执行: 手动偏移+3000us\r\n"
                         "当前手动偏移: %lld us\r\n"
                         "当前总偏移: %lld us\r\n", 
                         manual_offset, time_offset + manual_offset);
        rt_kprintf("%s", response);
    } else if (strncmp(command, "change-", 7) == 0) {
        ESP_LOGI(TAG, "收到命令: change- - 手动减少时间偏移3000us");
        manual_offset -= 3000;
        char response[80];
        int len = snprintf(response, sizeof(response), 
                         "命令执行: 手动偏移-3000us\r\n"
                         "当前手动偏移: %lld us\r\n"
                         "当前总偏移: %lld us\r\n", 
                         manual_offset, time_offset + manual_offset);
        rt_kprintf("%s", response);
    } else if (strlen(command) > 0) {
        const char* help = 
            "可用命令:\n"
            "status  - 获取时间偏移状态\n"
            "send    - 发送时间同步请求\n"
            "change+ - 时间偏移模拟增加3000us\n"
            "change- - 时间偏移模拟减少3000us\n"
            "输入其他内容显示此帮助\n";
        rt_kprintf("%s", help);
    }
}

/* 命令以 msh 形式提供（与 WSN02 同构）：msh 提示符下输入
   ts_status / ts_send / ts_plus / ts_minus（需以回车结尾）。
   不再独占读取 uart0 设备，避免与 finsh 控制台的读取竞争。 */
static int cmd_ts_status(void) { process_uart_command("status");  return 0; }
static int cmd_ts_send(void)   { process_uart_command("send");    return 0; }
static int cmd_ts_plus(void)   { process_uart_command("change+"); return 0; }
static int cmd_ts_minus(void)  { process_uart_command("change-"); return 0; }
/* 旧名兼容（与此前串口助手使用习惯一致） */
MSH_CMD_EXPORT_ALIAS(cmd_ts_status, status, Show timesync status);
MSH_CMD_EXPORT_ALIAS(cmd_ts_send, send, Send timesync request);
MSH_CMD_EXPORT_ALIAS(cmd_ts_plus, change_plus, Increase manual offset 3000us);
MSH_CMD_EXPORT_ALIAS(cmd_ts_minus, change_minus, Decrease manual offset 3000us);

int main(void)
{
    /* 802.15.4 路径不经过 drv_wlan_init——esp_timer 需在此提前初始化
       （phy_track_pll_init 依赖 esp_timer_create，未初始化时 abort） */
    {
        extern int esp_timer_init(void);
        esp_timer_init();
    }
    /* rt_hw_uart_init() 已由 INIT_DEVICE_EXPORT 自动执行——二次显式调用
       会重复注册 "uart0"（register FAILED）并使设备进入半初始化状态，
       RX 随之失效；此处不再调用 */
    timestamp_demo_init();
    
    uart_mutex = rt_mutex_create("uart_mutex", RT_IPC_FLAG_FIFO);

    rgb_led_init();
    
    ESP_LOGI(TAG, "从节点启动");
    
    ESP_ERROR_CHECK(esp_ieee802154_enable());
    ESP_ERROR_CHECK(esp_ieee802154_set_coordinator(false));
    ESP_ERROR_CHECK(esp_ieee802154_set_promiscuous(false));
    ESP_ERROR_CHECK(esp_ieee802154_set_rx_when_idle(true));
    
    ESP_ERROR_CHECK(esp_ieee802154_set_panid(PANID));
    ESP_ERROR_CHECK(esp_ieee802154_set_channel(CHANNEL));
    
    uint8_t eui64[8] = {0};
    esp_read_mac(eui64, ESP_MAC_IEEE802154);
    esp_ieee802154_set_extended_address(eui64);
    esp_ieee802154_set_short_address(SHORT_TEST_SENDER);
    
    ESP_ERROR_CHECK(esp_ieee802154_receive());
    
    uint8_t extended_address[8];
    esp_ieee802154_get_extended_address(extended_address);
    ESP_LOGI(TAG, "网络就绪, PANID=0x%04x, 信道=%d, 长地址=%02x:%02x:%02x:%02x:%02x:%02x:%02x:%02x, 短地址=%04x",
             esp_ieee802154_get_panid(), esp_ieee802154_get_channel(),
             extended_address[0], extended_address[1], extended_address[2], extended_address[3],
             extended_address[4], extended_address[5], extended_address[6], extended_address[7],
             esp_ieee802154_get_short_address());

    rt_thread_t payload_tid = rt_thread_create("payload_handler", payload_handler_task, NULL, 4096, 8, 5);
    if (payload_tid != RT_NULL) {
        rt_thread_startup(payload_tid);
        ESP_LOGI(TAG, "数据处理任务启动成功");
    } else {
        ESP_LOGE(TAG, "数据处理任务创建失败");
    }
    /* 命令已改为 msh 命令（ts_status/ts_send/ts_plus/ts_minus），不再创建 uart0 读取线程 */

    ESP_LOGI(TAG, "系统初始化完成，进入主循环");
    uint32_t counter = 0;
    while (1) {
        rgb_led_update();
        
        if (counter++ % 200 == 0) {
            counter = 1;
            int64_t current_time = get_total_time_with_offset();
            int64_t total_offset = time_offset + manual_offset;
            ESP_LOGI(TAG, "从节点运行中, LED状态: %d, 时间: %lld us, 总偏移: %lld us", 
                    rgb_ctrl.led_state, current_time, total_offset);
            printf("【SLAVE: %lld us】\r\n", current_time);
        }
        
        rt_thread_mdelay(10);  
    }
    
    return 0;
}