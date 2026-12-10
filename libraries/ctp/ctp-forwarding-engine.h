#ifndef CTP_FORWARDING_ENGINE_H_
#define CTP_FORWARDING_ENGINE_H_

#include "ctp-common.h"
#include "ctp-cache.h"
#include "ctp-pool.h"
#include "ctp-queue.h"
#include "esp_ieee802154_types.h"
#include "rtthread.h"

  // CTP state variables.
  enum {
    QUEUE_CONGESTED  = 0x1, // Need to set C bit?
    ROUTING_ON       = 0x2, // Forwarding running?
    RADIO_ON         = 0x4, // Radio is on?
    ACK_PENDING      = 0x8, // Have an ACK pending?
    SENDING          = 0x10 // Am sending a packet?
  };

// Forwarding engine constants
enum {
    FORWARD_PACKET_TIME = 500, 
    SENDDONE_OK_OFFSET        = FORWARD_PACKET_TIME,
    SENDDONE_OK_WINDOW        = FORWARD_PACKET_TIME,
    SENDDONE_NOACK_OFFSET     = FORWARD_PACKET_TIME,
    SENDDONE_NOACK_WINDOW     = FORWARD_PACKET_TIME,
    SENDDONE_FAIL_OFFSET      = FORWARD_PACKET_TIME  << 2, 
    SENDDONE_FAIL_WINDOW      = SENDDONE_FAIL_OFFSET,       
    LOOPY_OFFSET              = FORWARD_PACKET_TIME  << 1,
    LOOPY_WINDOW              = LOOPY_OFFSET,
    CONGESTED_WAIT_OFFSET     = FORWARD_PACKET_TIME  << 2,
    CONGESTED_WAIT_WINDOW     = CONGESTED_WAIT_OFFSET,
    NO_ROUTE_RETRY            = 10000,
    MAX_RETRIES = 10
};



int ctp_forwarding_engine_init(am_addr_t node_addr);
void start_radio_done_forward(void);
int ctp_forwarding_engine_start(void);
static void clear_state(uint8_t state);
static bool has_state(uint8_t state);
static void set_state(uint8_t state);
error_t ctp_send_data(uint8_t*payload,uint8_t payload_len);
void sendTask(void);
message_t* forward(message_t* msg, uint8_t payloadlen);
static void startRetxmitTimer(uint16_t window, uint16_t offset);
static void retxmittimer_start(rt_tick_t delay);
void handle_data_frame(uint8_t *frame, uint8_t *payload, uint8_t payloadlen);
void CtpPacket_setEtx(message_t* msg,uint16_t e);
uint16_t CtpPacket_getEtx(message_t* msg);
void CtpPacket_setOption(message_t* msg, ctp_options_t opt);
void CtpPacket_clearOption(message_t* msg, ctp_options_t opt);
// uint8_t CtpPacket_getType(void* msg);
uint8_t CtpPacket_getThl(message_t* msg);
void CtpPacket_setThl(message_t* msg, uint8_t thl);
uint8_t  CtpPacket_getSequenceNumber(message_t* msg);
 am_addr_t CtpPacket_getOrigin(message_t* msg);
bool CtpPacket_matchInstance(message_t* m1, message_t* m2);
void sendDone_success(uint8_t* msg);
void sendDone_failed(uint8_t* msg);
#endif //CTP_FORWARDING_ENGINE_H_