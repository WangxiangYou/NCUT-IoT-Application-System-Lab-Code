#include <string.h>
#include <esp_log.h>
#include <esp_ieee802154.h>
#include "rtthread.h"
#include "drv_802154.h"
#include "drv_uart.h"
#include "gateway_node.h"

#if defined(NODE_TYPE_GATEWAY_A)

static rt_device_t uart_dev;

static void uart_send(const char *data) {
    if (!uart_dev) {
        ESP_EARLY_LOGW(RADIO_TAG, "UART not ready, drop: %s", data);
        return;
    }
    rt_size_t len = strlen(data);
    if (len > MAX_UART_MSG_LEN - 2) {
        ESP_EARLY_LOGI(RADIO_TAG, "UART message too long");
        return;
    }
    
    char buf[MAX_UART_MSG_LEN];
    snprintf(buf, sizeof(buf), "%s\r\n", data);
    rt_device_write(uart_dev, 0, buf, strlen(buf));
    ESP_EARLY_LOGI(RADIO_TAG, "UART Sent: %s", buf);
}

static void process_anchor_data(char *payload) {
    char *addr_start = payload + 7;
    char *addr_end = strchr(addr_start, ':');
    char *rssi1_end = strchr(addr_end + 1, ':');
    
    if (!addr_end || !rssi1_end) {
        ESP_EARLY_LOGI(RADIO_TAG, "Invalid ANCHOR format");
        return;
    }
    
    *addr_end = *rssi1_end = '\0';
    uint16_t addr = strtoul(addr_start, NULL, 16);
    int8_t b_to_b2 = (int8_t)strtol(addr_end + 1, NULL, 10);
    int8_t b2_to_b = (int8_t)strtol(rssi1_end + 1, NULL, 10);
    int8_t avg_rssi = (b_to_b2 + b2_to_b) / 2;
    
    char uart_msg[MAX_UART_MSG_LEN];
    snprintf(uart_msg, sizeof(uart_msg), "ANCHOR %04X %d %d %d", addr, b_to_b2, b2_to_b, avg_rssi);
    *addr_end = *rssi1_end = ':';
    
    uart_send(uart_msg);
}

void gateway_node_receive_handler(uint8_t *frame, void *frame_info) {
    char *payload = (char *)&frame[18];
    if (strncmp(payload, "ANCHOR:", 7) == 0) {
        process_anchor_data(payload);
    }
    esp_ieee802154_receive_handle_done(frame);
}

void gateway_node_init(void) {
    ieee802154_Init(true);
    esp_ieee802154_set_short_address(SHORT_ADDRESS);
    
    uart_dev = rt_device_find(UART_DEV_NAME);
    if (!uart_dev) {
        ESP_EARLY_LOGI(RADIO_TAG, "UART device not found");
        return;
    }
    /* M5：打开控制台设备必须带 RT_DEVICE_FLAG_INT_RX。
     * rt_serial_open() 会执行 dev->open_flag = oflag & 0xff，把 INT_RX(0x100) 擦掉；
     * 之后 rt_serial_read() 退化为 _serial_poll_rx()（直读硬件 FIFO，而数据已被 ISR
     * 搬进环形缓冲）→ 控制台表现为“只能发不能收”。这里向框架查询控制台推荐的 oflag。 */
    {
        rt_uint16_t oflag = RT_DEVICE_FLAG_RDWR | RT_DEVICE_FLAG_INT_RX | RT_DEVICE_FLAG_STREAM;

        rt_device_control(uart_dev, RT_DEVICE_CTRL_CONSOLE_OFLAG, &oflag);
        rt_device_open(uart_dev, oflag);
    }
    esp_ieee802154_receive();
    
    ESP_EARLY_LOGI(RADIO_TAG, "Gateway node initialized");
}

void gateway_node_process(void) {
    rt_thread_mdelay(1000);  // 网关节点主要靠接收中断工作
}

#endif