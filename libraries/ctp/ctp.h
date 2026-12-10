#ifndef CTP_H
#define CTP_H

// #include "rtthread.h"
#include "esp_mac.h"
#include "ctp-common.h"
#include "ctp-forwarding-engine.h"
#include "ctp-routing-engine.h"
#include "ctp-link-estimate.h"

#define IEEE802154_CONF_PANID 0xABCD
#define C6_RF_CONF_CHANNEL    25
#define PAN_BROADCAST 0xFFFF            //广播发送时的panID
#define SHORT_BROADCAST 0xFFFF         //广播发送时的短地址
#define CHECKSUM_LEN 2

// 核心CTP函数声明
void node_init(am_addr_t node_addr);
void radio_init(void);
void ctp_init(void);
error_t ctp_start(void);
void ctp_data_send(message_t *payload, uint8_t payload_len, uint16_t dst_short, rt_bool_t ack);
void ctp_beacon_send(message_t *payload, uint8_t payload_len);

#endif // CTP_H
