#include <string.h>
#include <esp_ieee802154.h>
#include <esp_log.h>
#include "rtthread.h"
#include "drv_802154.h"
#include "target_node.h"

#if defined(NODE_TYPE_TARGET_B2)

typedef struct {
    uint16_t addr;
    int8_t b2_to_anchor;
} anchor_rssi_t;

static anchor_rssi_t anchors[] = {
    {0x5677, -99},  // B0
    {0x5679, -99},  // B
    {0x5680, -99},  // B1
};

// 分离出来的处理函数
static void process_anchor_frame(uint16_t anchor_addr, int8_t rssi) {
    for (int i = 0; i < sizeof(anchors)/sizeof(anchors[0]); i++) {
        if (anchors[i].addr == anchor_addr) {
            anchors[i].b2_to_anchor = rssi;
            ESP_EARLY_LOGI(RADIO_TAG, "Updated anchor 0x%04X RSSI: %d", anchor_addr, rssi);
            return;
        }
    }
    ESP_EARLY_LOGW(RADIO_TAG, "Unknown anchor address: 0x%04X", anchor_addr);
}

// 分离出来的帧解析函数
static void parse_received_frame(uint8_t *frame, void *frame_info) {
    esp_ieee802154_frame_info_t *info = (esp_ieee802154_frame_info_t *)frame_info;
    char *payload = (char *)&frame[18];
    
    ESP_EARLY_LOGI(RADIO_TAG, "Received: %s", payload);
    
    // 检查是否是锚点帧
    if (strncmp(payload, "ANCHOR:", 7) == 0) {
        uint16_t anchor_addr;
        if (sscanf(payload + 7, "%4hx", &anchor_addr) == 1) {
            process_anchor_frame(anchor_addr, info->rssi);
        } else {
            ESP_EARLY_LOGW(RADIO_TAG, "Failed to parse anchor address from: %s", payload);
        }
    } else {
        ESP_EARLY_LOGD(RADIO_TAG, "Unknown frame type: %s", payload);
    }
}

void target_node_receive_handler(uint8_t *frame, void *frame_info) {
    parse_received_frame(frame, frame_info);
    esp_ieee802154_receive_handle_done(frame);
}

static void send_target_data(void) {
    for (int i = 0; i < sizeof(anchors)/sizeof(anchors[0]); i++) {
        char payload[PAYLOAD_MAX_LEN];
        snprintf(payload, sizeof(payload), "TARGET:%04X:%d", anchors[i].addr, anchors[i].b2_to_anchor);
        ESP_EARLY_LOGI(RADIO_TAG, "Sending to 0x%04X: %s", anchors[i].addr, payload);
        send_broadcast(payload, strlen(payload));
        rt_thread_mdelay(50);
    }
}

void target_node_init(void) {
    ieee802154_Init(false);
    //esp_ieee802154_set_short_address(SHORT_ADDRESS);
    esp_ieee802154_receive();
    ESP_EARLY_LOGI(RADIO_TAG, "Target node initialized");
}

void target_node_process(void) {
    send_target_data();
    rt_thread_mdelay(REPORT_INTERVAL);
}

#endif