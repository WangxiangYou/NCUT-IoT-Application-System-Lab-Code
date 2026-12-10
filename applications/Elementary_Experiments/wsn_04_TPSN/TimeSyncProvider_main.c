/**************************************************************************
   第4个实验，WSN的时间同步实验，基于TPSN算法
   功能：多个从节点（TimeSyncRequester）通过UART1接收上位机的时间同步命令,
        向主节点（TimeSyncProvider）发送时间同步请求, 
        将T1(发送时间同步请求时刻),T2,T3和T4(接收到主节点消息时刻)
        代入时间偏移结算函数计算和主节点的时间偏移量,
        然后对本节点进行时间校准和同步

    主节点编译烧入ESP32C6，上电运行后, RGB灯会以0.5秒亮暗交替闪烁，    
    并接收从节点的同步请求,将本节点的T2(接收时刻),T3(向从节点发送前的时刻)
    打包向从节点发送,在从节点端实现时间偏移的计算和同步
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
#include "drivers/ieee802154.h"
#include "rtthread.h"
#include <rtdevice.h>
#include "driver/gpio.h"
#include "led_strip.h" 
#include "timestamp_utils.h"

#define TAG "main"
#define RADIO_TAG "ieee802154"

#define PANID 0x4242
#define CHANNEL 19


#define SHORT_TEST_SENDER 0x1111     // 源短地址
#define LOCAL_ID  0x11               //源id
#define LOCAL_NUM 1111               //源序列号
#define PACKET_TYPE_HEARTBEAT  0xac  // 心跳包

//配置引脚
#define BLINK_GPIO BLINK_STRIP_GPIO  // 定义控制引脚，通过menuconfig配置
#define LED_BLINK_INTERVAL_MS 500  // LED闪烁间隔500ms 

// 心跳包数据结构
typedef struct __attribute__((packed)) {
    uint8_t packet_type;      // 包类型
    uint8_t node_id;          // 节点ID
    uint16_t sequence_num;    // 序列号
    uint32_t timestamp;      // 时间戳
} heartbeat_packet_t;


// LED控制结构
typedef struct {
    led_strip_handle_t strip;
    uint8_t led_state;
    int64_t last_toggle_time;
    uint32_t blink_interval_us;
    uint8_t red;
    uint8_t green;
    uint8_t blue;
} rgb_controller_t;

// 全局变量声明
static uint8_t packet[257] = {0};
static uint8_t size = 1;
static int64_t reply_data[3]={0};
static int dataflag=0;//同步包发送标志
static int resetflag=0;
static int64_t time_offset = 52000;
//主节点硬件精准时间戳存储
static int64_t t2_hardware = 0;

static rgb_controller_t rgb_ctrl = {
    .led_state = 1,
    .last_toggle_time = 0,
    .blink_interval_us = LED_BLINK_INTERVAL_MS * 1000,
    .red = 0,
    .green = 0,
    .blue = 16
};
// 获取包含所有偏移的总时间
int64_t get_total_time_with_offset(void)
{
    int64_t result=get_hardware_timestamp_us();
    return (result-time_offset);
}
/* ==================== IEEE 802.15.4 回调函数 ==================== */

void esp_ieee802154_receive_done(uint8_t *frame, esp_ieee802154_frame_info_t *frame_info)
{
    t2_hardware = get_total_time_with_offset();//接收时刻硬件精准时间戳
    ESP_EARLY_LOGI(RADIO_TAG, "rx OK, received %d bytes", frame[0]);
    uint8_t header_length = 15; // 根据实际帧格式调整
    uint8_t data_start = 1 + header_length; // 跳过长度字节和头部
    packet[0] = frame[0];
    size = 1;
    if (data_start < frame[0]) {
        for (uint8_t idx = data_start; idx < frame[0]; idx++)
        {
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


/* ==================== LED控制函数 ==================== */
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
    if (resetflag==1) {
        if(rgb_ctrl.led_state)
        {
            rgb_ctrl.led_state=0;
            led_strip_clear(rgb_ctrl.strip);
        }
        if (elapsed >= rgb_ctrl.blink_interval_us*6) //500ms*6=3s重置
        {
            ESP_LOGI(TAG,"总重置时间:%lld",get_total_time_with_offset()-rgb_ctrl.last_toggle_time);
            resetflag=0;//恢复0.5s独立闪烁
            rgb_ctrl.last_toggle_time = current_time;
        }
    } else {
        // 独立闪烁
        if (elapsed >= rgb_ctrl.blink_interval_us) {
            rgb_ctrl.led_state = !rgb_ctrl.led_state;
            if (rgb_ctrl.led_state) {
                rgb_led_set_color(rgb_ctrl.red, rgb_ctrl.green, rgb_ctrl.blue);
            } else {
                led_strip_clear(rgb_ctrl.strip);
            }
            rgb_ctrl.last_toggle_time = current_time;
        }
    }
}

/* ==================== 数据包发送函数 ==================== */

void send_heartbeat_packet(void)
{
    heartbeat_packet_t heartbeat = {
        .packet_type = PACKET_TYPE_HEARTBEAT,
        .node_id = LOCAL_ID,
        .sequence_num = LOCAL_NUM,
        .timestamp = (uint32_t)(get_total_time_with_offset() / 1000)//测试心跳数据
    };
    
    ESP_LOGD(TAG, "发送心跳包: 源节点号=%d, 广播发送", heartbeat.sequence_num);
    
    uint8_t buffer[256];
    uint16_t pan_id=PANID;
    esp_ieee802154_set_panid(pan_id);

    uint8_t eui64[8];
    esp_ieee802154_get_extended_address(eui64);

    ieee802154_address_t src = {
        .mode = ADDR_MODE_LONG,
        .long_address = {eui64[0], eui64[1], eui64[2], eui64[3], eui64[4], eui64[5], eui64[6], eui64[7]}};

    ieee802154_address_t dst = {
        .mode = ADDR_MODE_SHORT,
        .short_address = 0xFFFF};//广播发送心跳包

    uint16_t dst_pan = PANID;

    uint8_t hdr_len = ieee802154_header(&pan_id, &src, &dst_pan, &dst, false, &buffer[1], sizeof(buffer) - 1);
    
    // 复制心跳数据
    memcpy(&buffer[1 + hdr_len], &heartbeat, sizeof(heartbeat_packet_t));
    
    // 设置包长度和结束标记
    buffer[hdr_len + sizeof(heartbeat_packet_t) + 1] = 0xFF;
    buffer[0] = hdr_len + sizeof(heartbeat_packet_t) + 2; //0-size-1的长度

    
    esp_ieee802154_transmit(buffer, false);
    ESP_LOGD(TAG, "发送心跳包，时间戳: %u", heartbeat.timestamp);
}

void send_timesync_packet(uint16_t pan_id, uint16_t dst_short,uint8_t synctype, bool ack,int64_t* data)
{
    ESP_LOGI(TAG, "发送时间同步包到 %04x", dst_short);
    
    uint8_t buffer[256];
    esp_ieee802154_set_panid(pan_id);

    uint8_t eui64[8];
    esp_ieee802154_get_extended_address(eui64);

    ieee802154_address_t src = {
        .mode = ADDR_MODE_LONG,
        .long_address = {eui64[0], eui64[1], eui64[2], eui64[3], eui64[4], eui64[5], eui64[6], eui64[7]}};

    ieee802154_address_t dst = {
        .mode = ADDR_MODE_SHORT,
        .short_address = dst_short};

    uint16_t dst_pan = PANID;

    uint8_t hdr_len = ieee802154_header(&pan_id, &src, &dst_pan, &dst, ack, &buffer[1], sizeof(buffer) - 1);

    // 添加包类型标识
    uint8_t packet_type = synctype;
    memcpy(&buffer[1 + hdr_len], &packet_type, 1);
    
    // 复制时间数据
    uint8_t data_size = sizeof(int64_t) * 3;
    memcpy(&buffer[1 + hdr_len + 1], data, data_size);

    // 设置包长度和结束标记
    buffer[1+hdr_len + data_size + 1] = 0xFF;
    buffer[0] = hdr_len + data_size + 3;
        
    esp_ieee802154_transmit(buffer, false);
}

/* ==================== 数据处理任务 ==================== */

static void payload_handler_task(void *parameter)
{ 
    while (1) {
        if (size > 1) {
                uint8_t data_length = size-2-1;//去除长度，数据包类型，尾部
                uint8_t packet_type = packet[1];
    
                if (packet_type == PACKET_TYPE_HEARTBEAT && data_length+1 >= sizeof(heartbeat_packet_t)) {
                    // 处理心跳包
                        heartbeat_packet_t *hb = (heartbeat_packet_t *)&packet[1];//心跳包数据，包含数据类型
                        
                        ESP_LOGI(TAG, "收到心跳包: 来自节点0x%02X, 序列号=%d", 
                                hb->node_id, hb->sequence_num);
                    
                } 
                else if (packet_type == 0x71||packet_type == 0x72||packet_type == 0x73||packet_type == 0x74) {
                    // 确保数据长度是uint64_t的整数倍   
                    if (data_length >= sizeof(int64_t) && (data_length % sizeof(int64_t) == 0)) {
                        uint8_t data_count = data_length / sizeof(int64_t);
                        int64_t *received = (int64_t*)&packet[2];//不包含数据类型
                        int64_t t1_from_slave = received[0];  // 从从节点获取T1
                        int64_t t2 = t2_hardware;  // 主节点接收时间(T2)
                        
                        
                        // 在回复中包含T1、T2、T3
                        reply_data[0]=t1_from_slave;
                        reply_data[1]=t2;
                        
                        ESP_LOGI(TAG, "时间同步请求处理:");
                        ESP_LOGI(TAG, "T1(从节点发送) = %lld us", t1_from_slave);
                        ESP_LOGI(TAG, "T2(本节点接收) = %lld us", t2);
                       

                        uint16_t dis_short=0x5600+packet_type;
                        resetflag = 1;//开启led闪烁重置
                        reply_data[2] = get_total_time_with_offset();
                        ESP_LOGI(TAG, "T3(本节点发送) = %lld us", reply_data[2]);
                        send_timesync_packet(PANID, dis_short, packet_type,false,reply_data);
                        time_offset +=52000;//每次同步包发送时间偏移大概52ms

                        ESP_LOGI(TAG, "T1、T2、T3数据回传结束");
                    }
                } else {
                    ESP_LOGW(TAG, "未知包类型: 0x%02X", packet_type);
                }
            
            size = 1; // 重置接收缓冲区

        }
        rt_thread_mdelay(3);
    }
}

/* ==================== 心跳包发送线程 ==================== */
static void heartbeat_thread_entry(void *parameter) {
    while (1) {
        if (dataflag == 0) {
            send_heartbeat_packet();
        }
        rt_thread_mdelay(5000);  // 每5秒发送一次心跳
    }
}

/* ==================== 主函数 ==================== */

int main(void)
{
    /* 802.15.4 路径不经过 drv_wlan_init——esp_timer 需在此提前初始化
       （phy_track_pll_init 依赖 esp_timer_create，未初始化时 abort） */
    {
        extern int esp_timer_init(void);
        esp_timer_init();
    }
    ESP_LOGI(TAG, "主节点启动");
    // 初始化时间戳模块
    timestamp_demo_init();

    // 初始化RGB LED
    rgb_led_init();
    
    // 初始化IEEE 802.15.4无线通信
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
    
    // 打印网络配置信息
    uint8_t extended_address[8];
    esp_ieee802154_get_extended_address(extended_address);
    ESP_LOGI(TAG, "网络就绪, PANID=0x%04x, 信道=%d, 长地址=%02x:%02x:%02x:%02x:%02x:%02x:%02x:%02x, 短地址=%04x",
             esp_ieee802154_get_panid(), esp_ieee802154_get_channel(),
             extended_address[0], extended_address[1], extended_address[2], extended_address[3],
             extended_address[4], extended_address[5], extended_address[6], extended_address[7],
             esp_ieee802154_get_short_address());

    // 创建数据处理任务
    rt_thread_t payload_tid = rt_thread_create("payload_handler", payload_handler_task, NULL, 4096, 8, 5);
    if (payload_tid != RT_NULL) {
        rt_thread_startup(payload_tid);
        ESP_LOGI(TAG, "数据处理任务启动成功");
    } else {
        ESP_LOGE(TAG, "数据处理任务创建失败");
    }

    //保持连接心跳包任务,多节点时可开启用于保持连接
    // rt_thread_t heartbeat_tid = rt_thread_create("heartbeat", heartbeat_thread_entry,
    //                                               NULL, 2048, 5, 20);
    // if (heartbeat_tid != RT_NULL) {
    //     rt_thread_startup(heartbeat_tid);
    //     ESP_LOGI(TAG, "心跳包任务启动成功");
    // }

    // 主循环 - 根据节点类型执行不同逻辑
    ESP_LOGI(TAG, "系统初始化完成，进入主循环");
    
    uint32_t counter = 0;
    while (1) {
        // 更新LED状态
        rgb_led_update();
        
        // 每2秒打印一次状态
        if (counter++ % 200 == 0) {
            counter=1;
            int64_t current_time = get_total_time_with_offset();
            ESP_LOGI(TAG, "主节点运行中，LED状态: %d, 时间: %lld us", 
                    rgb_ctrl.led_state, current_time);
            // ===================== 适配上位机 =====================
            printf("【MASTER: %lld us】\r\n",current_time); //标准化主节点时间戳打印，供Python解析
        }
        
        rt_thread_mdelay(10);
    }
    
    
    return 0;
}