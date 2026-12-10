/**
 * @file ctp_sensor_node.c
 * @brief CTP传感器节点 - 采集真实传感器数据并上传
 * 
 * 功能：
 * 1. 通过ADC采集光敏电阻(GPIO2)和热敏电阻(GPIO6)数据
 * 2. 打包成CTP数据包发送到根节点
 * 3. 数据包包含拓扑信息(父节点、ETX、跳数)
 */

#include "rtthread.h"
#include "ctp.h"
#include "ctp_protocol.h"
#include <esp_ieee802154.h>
#include <rtdevice.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>

/* ============== 节点配置 ============== */
#define NODE_ADDR           0x0002      // 节点地址 (每个节点不同)
#define SEND_INTERVAL_MS    5000        // 发送间隔 (ms)
#define FRAME_BUF_SIZE      128

/* ============== ADC传感器配置 (匹配电路图) ============== */
#define LIGHT_SENSOR_GPIO   2           // 光敏电阻→GPIO2
#define TEMP_SENSOR_GPIO    6           // 热敏电阻→GPIO6
#define VCC_VOLTAGE         3300        // 3.3V电源 (mV)
#define DIVIDER_RESISTOR    10000       // 分压电阻10kΩ

/* 热敏电阻参数 */
#define NTC_R25             62500       // 25℃时阻值
#define NTC_BETA            3950        // B值

/* ============== 全局变量 ============== */
static uint8_t g_seq_num = 0;                           // 序列号
static struct rt_adc_device *adc_dev = RT_NULL;         // ADC设备指针

/* ============== 消息队列 ============== */
typedef struct {
    uint8_t len;
    uint8_t buf[FRAME_BUF_SIZE];
} radio_msg_t;

static struct rt_messagequeue rx_mq;
static rt_uint8_t rx_mq_pool[8 * sizeof(radio_msg_t)];

static struct rt_messagequeue tx_mq;
static rt_uint8_t tx_mq_pool[8 * sizeof(radio_msg_t)];

/* ============== 线程句柄 ============== */
static rt_thread_t node_tid = RT_NULL;
static rt_thread_t rx_tid = RT_NULL;
static rt_thread_t tx_tid = RT_NULL;

/* ============== 真实传感器采集函数 ============== */

/**
 * @brief 初始化ADC设备
 */
static rt_err_t sensor_adc_init(void)
{
    rt_kprintf("[SENSOR] 开始初始化ADC...\n");
    
    /* 等待一下，确保系统完全初始化 */
    rt_thread_mdelay(100);
    
    /* 直接查找 "adc" 设备 */
    adc_dev = (struct rt_adc_device *)rt_device_find("adc");
    
    if (adc_dev == RT_NULL) {
        rt_kprintf("[SENSOR] 错误: ADC设备 'adc' 未找到!\n");
        rt_kprintf("[SENSOR] 请确认 RT_USING_ADC 已启用且驱动已初始化\n");
        rt_kprintf("[SENSOR] 将使用模拟数据\n");
        return -RT_ERROR;
    }
    
    rt_kprintf("[SENSOR] ADC设备 'adc' 找到成功!\n");
    
    /* 延迟等待ADC稳定 */
    rt_thread_mdelay(50);
    
    /* 测试读取光敏通道 */
    rt_kprintf("[SENSOR] 测试ADC通道 %d (光敏)...\n", LIGHT_SENSOR_GPIO);
    rt_err_t ret = rt_adc_enable(adc_dev, LIGHT_SENSOR_GPIO);
    if (ret != RT_EOK) {
        rt_kprintf("[SENSOR] 警告: 启用ADC通道%d失败, ret=%d\n", LIGHT_SENSOR_GPIO, ret);
    } else {
        rt_uint32_t test_val = rt_adc_read(adc_dev, LIGHT_SENSOR_GPIO);
        rt_kprintf("[SENSOR] ADC通道%d 读取值: %d\n", LIGHT_SENSOR_GPIO, test_val);
        rt_adc_disable(adc_dev, LIGHT_SENSOR_GPIO);
    }
    
    /* 延迟 */
    rt_thread_mdelay(50);
    
    /* 测试读取温度通道 */
    rt_kprintf("[SENSOR] 测试ADC通道 %d (温度)...\n", TEMP_SENSOR_GPIO);
    ret = rt_adc_enable(adc_dev, TEMP_SENSOR_GPIO);
    if (ret != RT_EOK) {
        rt_kprintf("[SENSOR] 警告: 启用ADC通道%d失败, ret=%d\n", TEMP_SENSOR_GPIO, ret);
    } else {
        rt_uint32_t test_val = rt_adc_read(adc_dev, TEMP_SENSOR_GPIO);
        rt_kprintf("[SENSOR] ADC通道%d 读取值: %d\n", TEMP_SENSOR_GPIO, test_val);
        rt_adc_disable(adc_dev, TEMP_SENSOR_GPIO);
    }
    
    rt_kprintf("[SENSOR] ADC初始化完成\n");
    return RT_EOK;
}

/**
 * @brief 读取光照强度 (Lux)
 * 根据GT36516光敏电阻特性计算
 */
static uint16_t read_light(void)
{
    if (adc_dev == RT_NULL) {
        return 0;  // ADC 未初始化
    }
    
    rt_adc_enable(adc_dev, LIGHT_SENSOR_GPIO);
    rt_uint32_t adc_value = rt_adc_read(adc_dev, LIGHT_SENSOR_GPIO);
    rt_adc_disable(adc_dev, LIGHT_SENSOR_GPIO);
    
    if (adc_value == 0 || adc_value >= 4095) {
        return adc_value;  // 返回原始值
    }
    
    /* 计算光敏电阻阻值 */
    float voltage = (float)adc_value * 3.3f / 4095.0f;
    float ldr_r = voltage / (3.3f - voltage) * DIVIDER_RESISTOR;
    
    /* 根据光敏电阻特性计算Lux */
    uint16_t lux = (uint16_t)(40000.0f * powf(ldr_r, -0.6021f));
    
    return lux;
}

/**
 * @brief 读取温度 (x10, 如 256 = 25.6°C)
 * 根据NTC热敏电阻特性使用Steinhart-Hart方程计算
 */
static int16_t read_temperature(void)
{
    if (adc_dev == RT_NULL) {
        return 0;  // ADC 未初始化
    }
    
    rt_adc_enable(adc_dev, TEMP_SENSOR_GPIO);
    rt_uint32_t adc_value = rt_adc_read(adc_dev, TEMP_SENSOR_GPIO);
    rt_adc_disable(adc_dev, TEMP_SENSOR_GPIO);
    
    if (adc_value == 0 || adc_value >= 4095) {
        return (int16_t)adc_value;  // 返回原始值
    }
    
    /* 计算NTC阻值 */
    float voltage = (float)adc_value * VCC_VOLTAGE / 4095.0f;
    float ntc_r = DIVIDER_RESISTOR * voltage / (VCC_VOLTAGE - voltage);
    
    /* Steinhart-Hart方程计算温度 */
    float steinhart = logf(ntc_r / NTC_R25);
    steinhart /= NTC_BETA;
    steinhart += 1.0f / 298.15f;
    float temp_k = 1.0f / steinhart;
    
    /* 转换为摄氏度 x10 */
    int16_t temp_x10 = (int16_t)((temp_k - 273.15f) * 10.0f);
    
    return temp_x10;
}

/**
 * @brief 读取ADC原始值 (用于调试)
 */
static uint16_t read_adc_value(void)
{
    if (adc_dev == RT_NULL) return 0;
    
    rt_adc_enable(adc_dev, LIGHT_SENSOR_GPIO);
    rt_uint32_t value = rt_adc_read(adc_dev, LIGHT_SENSOR_GPIO);
    rt_adc_disable(adc_dev, LIGHT_SENSOR_GPIO);
    
    return (uint16_t)value;
}

/**
 * @brief 读取湿度 (x10)
 * 注：当前硬件无湿度传感器，返回固定值
 */
static uint16_t read_humidity(void)
{
    /* 如果有湿度传感器，在此添加读取代码 */
    return 500;  // 50.0% 固定值
}

/**
 * @brief 读取电池电压 (mV)
 * 注：可通过ADC读取电池分压，当前返回固定值
 */
static uint16_t read_battery(void)
{
    /* 如果有电池电压检测电路，在此添加读取代码 */
    return 3300;  // 3.3V 固定值
}

/**
 * @brief 采集所有传感器数据
 */
static void collect_sensor_data(sensor_data_t *data)
{
    data->adc_value   = read_adc_value();
    data->temperature = read_temperature();
    data->humidity    = read_humidity();
    data->light       = read_light();
    data->battery     = read_battery();
}

/* ============== 数据发送函数 ============== */

/**
 * @brief 发送传感器数据包
 */
static void send_sensor_packet(void)
{
    ctp_sensor_payload_t payload;
    uint16_t etx = 0;
    uint16_t parent = ctp_get_parent();
    
    /* 填充数据包 - 使用字节方式避免对齐问题 */
    payload.pkt_type     = PKT_TYPE_SENSOR_DATA;
    payload.seq_num      = g_seq_num++;
    payload.src_addr_l   = NODE_ADDR & 0xFF;
    payload.src_addr_h   = (NODE_ADDR >> 8) & 0xFF;
    payload.parent_addr_l = parent & 0xFF;
    payload.parent_addr_h = (parent >> 8) & 0xFF;
    
    /* 获取ETX值 */
    if (CtpInfo_getEtx(&etx) == SUCCESS) {
        payload.etx_l = etx & 0xFF;
        payload.etx_h = (etx >> 8) & 0xFF;
    } else {
        payload.etx_l = 0xFF;
        payload.etx_h = 0xFF;
    }
    
    payload.hop_count = 1;  // 初始跳数
    
    /* 采集传感器数据 */
    collect_sensor_data(&payload.sensor);
    
    /* 调试：打印要发送的原始数据 */
    rt_kprintf("[NODE_DEBUG] 发送数据 (len=%d): ", sizeof(ctp_sensor_payload_t));
    for (int i = 0; i < sizeof(ctp_sensor_payload_t) && i < 32; i++) {
        rt_kprintf("%02X ", ((uint8_t *)&payload)[i]);
    }
    rt_kprintf("\n");
    
    /* 通过CTP发送 */
    ctp_send_data((uint8_t *)&payload, sizeof(ctp_sensor_payload_t));
    
    /* 本地打印调试信息 */
    int16_t temp = payload.sensor.temperature;
    int temp_int = temp / 10;
    int temp_frac = (temp < 0) ? -(temp % 10) : (temp % 10);
    
    rt_kprintf("[NODE 0x%04X] #%d Temp:%d.%d°C Light:%dLux ADC:%d Parent:0x%04X ETX:%d\n",
               NODE_ADDR, payload.seq_num,
               temp_int, temp_frac,
               payload.sensor.light,
               payload.sensor.adc_value,
               parent, etx);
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
    radio_msg_t msg;
    msg.len = frame[0];
    if (msg.len > FRAME_BUF_SIZE)
        msg.len = FRAME_BUF_SIZE;
    memcpy(msg.buf, frame, msg.len);
    rt_mq_send(&tx_mq, &msg, sizeof(msg));
    
    if (ack)
        esp_ieee802154_receive_handle_done(ack);
}

void esp_ieee802154_transmit_failed(const uint8_t *frame, esp_ieee802154_tx_error_t error)
{
    radio_msg_t msg;
    msg.len = 0xFF;  // 标记失败
    memcpy(msg.buf, frame, FRAME_BUF_SIZE);
    rt_mq_send(&tx_mq, &msg, sizeof(msg));
}

void esp_ieee802154_receive_failed(uint16_t error)
{
    /* 可选处理 */
}

/* ============== 接收线程 ============== */
static void rx_thread_entry(void *param)
{
    radio_msg_t msg;
    
    while (1) {
        if (rt_mq_recv(&rx_mq, &msg, sizeof(msg), RT_WAITING_FOREVER) > 0) {
            uint16_t dest_addr = (msg.buf[7] << 8) | msg.buf[6];
            void *payload = &msg.buf[12];
            uint8_t payload_len = msg.buf[0] - 11 - 2;
            
            if (dest_addr == 0xFFFF) {
                handle_routing_frame(msg.buf, payload, payload_len);
            } else {
                handle_data_frame(msg.buf, payload, payload_len);
            }
        }
    }
}

/* ============== 发送结果处理线程 ============== */
static void tx_thread_entry(void *param)
{
    radio_msg_t msg;
    
    while (1) {
        if (rt_mq_recv(&tx_mq, &msg, sizeof(msg), RT_WAITING_FOREVER) > 0) {
            uint16_t dest_addr = (msg.buf[7] << 8) | msg.buf[6];
            
            if (dest_addr == 0xFFFF)
                continue;
            
            if (msg.len == 0xFF)
                sendDone_failed(msg.buf);
            else
                sendDone_success(msg.buf);
        }
    }
}

/* ============== 主线程 ============== */
static void node_thread_entry(void *param)
{
    rt_kprintf("[NODE] ========== 节点线程启动 ==========\n");
    
    /* 列出所有设备，方便调试 */
    rt_kprintf("[NODE] 正在查找ADC设备...\n");
    
    /* 初始化ADC传感器 */
    if (sensor_adc_init() != RT_EOK) {
        rt_kprintf("[NODE] ADC初始化失败，将使用模拟值\n");
    } else {
        rt_kprintf("[NODE] ADC初始化成功!\n");
    }
    
    /* 初始化CTP */
    node_init(NODE_ADDR);
    radio_init();
    ctp_init();
    
    rt_kprintf("[NODE] 传感器节点启动, 地址: 0x%04X\n", NODE_ADDR);
    rt_kprintf("[NODE] 光敏ADC通道:%d, 热敏ADC通道:%d\n", LIGHT_SENSOR_GPIO, TEMP_SENSOR_GPIO);
    
    if (ctp_start() != SUCCESS) {
        rt_kprintf("[NODE] CTP启动失败!\n");
        return;
    }
    
    /* 等待网络建立 */
    rt_thread_mdelay(3000);
    
    /* 主循环：定时发送传感器数据 */
    while (1) {
        rt_thread_mdelay(SEND_INTERVAL_MS);
        
        if (ctp_get_parent() != 0xFFFF) {
            send_sensor_packet();
        } else {
            rt_kprintf("[NODE] 等待加入网络...\n");
        }
    }
}

/* ============== 入口函数 ============== */
int main(void)
{
    /* 802.15.4 路径不经过 drv_wlan_init——esp_timer 需在此提前初始化
       （PHY PLL 跟踪定时器 phy_track_pll_init 依赖 esp_timer_create，
       未初始化时返回 ESP_ERR_INVALID_STATE 并经 ESP_ERROR_CHECK 触发 abort） */
    {
        extern int esp_timer_init(void);
        esp_timer_init();
    }
    /* 初始化消息队列 */
    rt_mq_init(&rx_mq, "rx_mq", rx_mq_pool, sizeof(radio_msg_t),
               sizeof(rx_mq_pool), RT_IPC_FLAG_PRIO);
    rt_mq_init(&tx_mq, "tx_mq", tx_mq_pool, sizeof(radio_msg_t),
               sizeof(tx_mq_pool), RT_IPC_FLAG_PRIO);
    
    /* 创建线程 */
    node_tid = rt_thread_create("ctp_node", node_thread_entry, RT_NULL,
                                 4096, 20, 10);
    rx_tid = rt_thread_create("rx_thd", rx_thread_entry, RT_NULL,
                               2048, 21, 10);
    tx_tid = rt_thread_create("tx_thd", tx_thread_entry, RT_NULL,
                               2048, 22, 10);
    
    if (node_tid) rt_thread_startup(node_tid);
    if (rx_tid)   rt_thread_startup(rx_tid);
    if (tx_tid)   rt_thread_startup(tx_tid);
    
    return 0;
}
