#ifndef TARGET_NODE_H
#define TARGET_NODE_H

#include "Location_config.h"

#if defined(NODE_TYPE_TARGET_B2)
    #define RADIO_TAG      "TARGET_B2"
    #define SHORT_ADDRESS  0x5678
    #define REPORT_INTERVAL 1000
#endif

// 目标节点函数声明
void target_node_init(void);
void target_node_process(void);
void target_node_receive_handler(uint8_t *frame, void *frame_info);

#endif