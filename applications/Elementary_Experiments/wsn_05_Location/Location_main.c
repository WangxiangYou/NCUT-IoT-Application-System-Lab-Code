#include <esp_ieee802154.h>
#include "rtthread.h"
#include "Location_config.h"
#include "anchor_node/anchor_node.h"
#include "gateway_node/gateway_node.h"
#include "target_node/target_node.h"

// 统一的接收回调函数，根据节点类型分发到对应的处理函数
void esp_ieee802154_receive_done(uint8_t *frame, esp_ieee802154_frame_info_t *frame_info) {
    #if defined(NODE_TYPE_ANCHOR_B) || defined(NODE_TYPE_ANCHOR_B0) || defined(NODE_TYPE_ANCHOR_B1)
    anchor_node_receive_handler(frame, frame_info);
    #elif defined(NODE_TYPE_GATEWAY_A)
    gateway_node_receive_handler(frame, frame_info);
    #elif defined(NODE_TYPE_TARGET_B2)
    target_node_receive_handler(frame, frame_info);
    #endif
}

int main(void) {
    /* 802.15.4 路径不经过 drv_wlan_init——esp_timer 需在此提前初始化
       （PHY PLL 跟踪定时器 phy_track_pll_init 依赖 esp_timer_create，
       未初始化时返回 ESP_ERR_INVALID_STATE 并经 ESP_ERROR_CHECK 触发 abort） */
    {
        extern int esp_timer_init(void);
        esp_timer_init();
    }
    // 根据节点类型进行初始化
    #if defined(NODE_TYPE_ANCHOR_B) || defined(NODE_TYPE_ANCHOR_B0) || defined(NODE_TYPE_ANCHOR_B1)
    anchor_node_init();
    #elif defined(NODE_TYPE_GATEWAY_A)
    gateway_node_init();
    #elif defined(NODE_TYPE_TARGET_B2)
    target_node_init();
    #else
    #error "No node type defined! Please define one node type in rtconfig.h"
    #endif

    // 主循环
    while (1) {
        #if defined(NODE_TYPE_ANCHOR_B) || defined(NODE_TYPE_ANCHOR_B0) || defined(NODE_TYPE_ANCHOR_B1)
        anchor_node_process();
        #elif defined(NODE_TYPE_GATEWAY_A)
        gateway_node_process();
        #elif defined(NODE_TYPE_TARGET_B2)
        target_node_process();
        #endif
    }
}