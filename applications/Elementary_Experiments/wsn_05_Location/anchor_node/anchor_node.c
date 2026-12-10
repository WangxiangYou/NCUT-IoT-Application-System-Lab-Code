#include <string.h>
#include <esp_ieee802154.h>
#include <esp_log.h>
#include "rtthread.h"
#include "drv_802154.h"
#include "anchor_node.h"

#if defined(NODE_TYPE_ANCHOR_B) || defined(NODE_TYPE_ANCHOR_B0) || defined(NODE_TYPE_ANCHOR_B1)

typedef struct {
    int8_t local_to_b2;
    int8_t b2_to_local;
} rssi_data_t;

static rssi_data_t rssi = {-99, -99};

/* 接收回调：处理B2发来的TARGET包 */
void anchor_node_receive_handler(uint8_t *frame, void *frame_info) {
    esp_ieee802154_frame_info_t *info = (esp_ieee802154_frame_info_t *)frame_info;
    char *payload = (char *)&frame[18];
    char target_header[16];
    
    snprintf(target_header, sizeof(target_header), "TARGET:%s", TARGET_ADDRESS_STR);
    
    if (strncmp(payload, target_header, strlen(target_header)) == 0) {
        rssi.local_to_b2 = info->rssi;
        
        char *rssi_str = strchr(payload + strlen(target_header), ':');
        if (rssi_str) {
            size_t payload_len = strlen(payload);
            if (payload_len > 1) {
                rssi_str[payload_len - 1] = '\0';
            }
            rssi.b2_to_local = atoi(rssi_str + 1);
        }
        
        ESP_EARLY_LOGI(RADIO_TAG, "B2→%s RSSI = %d %s→B2 RSSI = %d", 
                       RADIO_TAG, rssi.b2_to_local, RADIO_TAG, rssi.local_to_b2);
    }
    esp_ieee802154_receive_handle_done(frame);
}

/* 发送ANCHOR数据包 */
static void send_anchor_data(void) {
    char payload[PAYLOAD_MAX_LEN];
    snprintf(payload, sizeof(payload), "ANCHOR:%s:%d:%d", 
             ANCHOR_ADDRESS_STR, rssi.b2_to_local, rssi.local_to_b2);
    send_broadcast(payload, strlen(payload));
}

void anchor_node_init(void) {
    ieee802154_Init(false);
    esp_ieee802154_set_short_address(SHORT_ADDRESS);
    esp_ieee802154_receive();
    ESP_EARLY_LOGI(RADIO_TAG, "Anchor node initialized");
}

void anchor_node_process(void) {
    send_anchor_data();
    rt_thread_mdelay(BROADCAST_INTERVAL);
}

#endif