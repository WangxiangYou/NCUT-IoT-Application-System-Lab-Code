#include <rtdevice.h>
#include <esp_ieee802154.h>
#include "drivers/ieee802154.h"
#include "ctp.h"
#include "ctp-temp-task.h"
#include <string.h>
#include "rtthread.h"
#include "ctp-statistics.h"

// 全局变量
static am_addr_t my_address = 0;
static bool ctp_initialized = false;

// 节点初始化
void node_init(am_addr_t node_addr)
{
  rt_kprintf("NODE: Initializing node 0x%04x...\n", node_addr);
  my_address = node_addr;
}

// 初始化CTP协议
void radio_init(void)
{
  ESP_ERROR_CHECK(esp_ieee802154_enable());
  ESP_ERROR_CHECK(esp_ieee802154_set_coordinator(false));
  ESP_ERROR_CHECK(esp_ieee802154_set_promiscuous(false));
  ESP_ERROR_CHECK(esp_ieee802154_set_rx_when_idle(true));
  ESP_ERROR_CHECK(esp_ieee802154_set_txpower(-15));

  ESP_ERROR_CHECK(esp_ieee802154_set_panid(IEEE802154_CONF_PANID));
  ESP_ERROR_CHECK(esp_ieee802154_set_channel(C6_RF_CONF_CHANNEL));

  esp_ieee802154_set_short_address(my_address);

  ESP_ERROR_CHECK(esp_ieee802154_receive());

  //   start_radio_done_routing();
  start_radio_done_forward();
}
void ctp_init(void)
{
  if (ctp_initialized)
  {
    return;
  }
  
  ctp_forwarding_engine_init(my_address);
  ctp_routing_engine_init(my_address);
  ctp_link_estimate_init(my_address);
  init_seq_table(); // 数据统计功能初始化
  temp_task_init();


  ctp_initialized = true;
}

// 启动CTP协议
error_t ctp_start(void)
{
  if (!ctp_initialized)
  {
    rt_kprintf("CTP: Error - CTP not initialized\n");
    return FAIL;
  }

  ctp_forwarding_engine_start();
  // 启动路由引擎
  routing_engine_start(); // 开启信标定时器和路由定时器

  return SUCCESS;
}
// 广播信标包
void ctp_beacon_send(message_t *payload, uint8_t payload_len)
{
  static uint8_t buffer[256];
  memset(buffer, 0, sizeof(buffer));

  ieee802154_address_t src = {
      .mode = ADDR_MODE_SHORT,
      .short_address = my_address};

  ieee802154_address_t dst = {
      .mode = ADDR_MODE_SHORT,
      .short_address = SHORT_BROADCAST};

  uint16_t dst_pan = PAN_BROADCAST;
  uint16_t pan_id = IEEE802154_CONF_PANID;
  // 源和目的PAN ID不同，发送时依据目的PAN ID来确定帧的发送
  uint8_t hdr_len = ieee802154_header(&pan_id, &src, &dst_pan, &dst, false, &buffer[1], sizeof(buffer) - 1);
  
  // 将有效载荷数据添加到帧中，发送出去。
  memcpy(&buffer[1 + hdr_len], payload, payload_len);

  // CHECKSUM_LEN是校验码长度
  buffer[0] = hdr_len + payload_len + CHECKSUM_LEN;

   esp_ieee802154_transmit(buffer, true);

}
void ctp_data_send(message_t *payload, uint8_t payload_len, uint16_t dst_short, rt_bool_t ack)
{
  static uint8_t buffer[256];
  memset(buffer, 0, sizeof(buffer));

  uint16_t pan_id = IEEE802154_CONF_PANID;
  esp_ieee802154_set_panid(pan_id);

  ieee802154_address_t src = {
      .mode = ADDR_MODE_SHORT,
      .short_address = my_address};

  ieee802154_address_t dst = {
      .mode = ADDR_MODE_SHORT,
      .short_address = dst_short};

  uint16_t dst_pan = pan_id;

  uint8_t hdr_len = ieee802154_header(&pan_id, &src, &dst_pan, &dst, ack, &buffer[1], sizeof(buffer) - 1);

  // 将有效载荷数据添加到帧中，发送出去。
  memcpy(&buffer[1 + hdr_len], payload, payload_len);

  buffer[0] = hdr_len + payload_len + CHECKSUM_LEN;

   esp_ieee802154_transmit(buffer, true);
}
