/**
 * \file
 *         esp32c6 radio driver header file
 *         
 */

#ifndef DRV_802154_H_
#define DRV_802154_H_

#include "rtthread.h"

#define PAN_BROADCAST 0xFFFF            //广播发送时的panID
#define SHORT_BROADCAST 0xFFFF         //广播发送时的短地址
#define SHORT_TEST_SENDER 0x1111       //发送设备短地址
#define SHORT_TEST_RECEIVER 0x2222    //接收设备短地址

void ieee802154_Init(rt_bool_t flag);
void send_broadcast(const void *payload, unsigned short payload_len);
void send_direct_long(const void *payload, unsigned short payload_len, uint8_t dst_long[8], rt_bool_t ack);
void send_direct_short(const void *payload, unsigned short payload_len,uint16_t dst_short, rt_bool_t ack);
void debug_print_packet(uint8_t *packet, uint8_t packet_length);



#endif /* DRV_802154_H_ */
