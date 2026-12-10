#ifndef ANCHOR_NODE_H
#define ANCHOR_NODE_H

#include "Location_config.h"

// 锚节点配置
#if defined(NODE_TYPE_ANCHOR_B)
    #define RADIO_TAG          "ANCHOR_B"
    #define SHORT_ADDRESS      0x5679
    #define TARGET_ADDRESS_STR "5679"
    #define ANCHOR_ADDRESS_STR "5679"
    #define BROADCAST_INTERVAL 1500
#elif defined(NODE_TYPE_ANCHOR_B0)
    #define RADIO_TAG          "ANCHOR_B0"
    #define SHORT_ADDRESS      0x5677
    #define TARGET_ADDRESS_STR "5677"
    #define ANCHOR_ADDRESS_STR "5677"
    #define BROADCAST_INTERVAL 1500
#elif defined(NODE_TYPE_ANCHOR_B1)
    #define RADIO_TAG          "ANCHOR_B1"
    #define SHORT_ADDRESS      0x5680
    #define TARGET_ADDRESS_STR "5680"
    #define ANCHOR_ADDRESS_STR "5680"
    #define BROADCAST_INTERVAL 1500
#endif

// 锚节点函数声明
void anchor_node_init(void);
void anchor_node_process(void);
void anchor_node_receive_handler(uint8_t *frame, void *frame_info);

#endif