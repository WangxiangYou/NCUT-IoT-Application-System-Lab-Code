#ifndef GATEWAY_NODE_H
#define GATEWAY_NODE_H

#include "Location_config.h"

#if defined(NODE_TYPE_GATEWAY_A)
    #define RADIO_TAG       "GATEWAY_A"
    #define SHORT_ADDRESS   0x4444
    #define UART_DEV_NAME   RT_CONSOLE_DEVICE_NAME  /* 跟随控制台配置（uart0），勿硬编码 */
    #define MAX_UART_MSG_LEN 64
#endif

// 网关节点函数声明
void gateway_node_init(void);
void gateway_node_process(void);
void gateway_node_receive_handler(uint8_t *frame, void *frame_info);

#endif