#include <string.h>
#include "drv_802154.h"
#include "esp_ieee802154.h"
#include "drivers/ieee802154.h"
#include "esp_mac.h"
#include <esp_log.h>

#define ESP32C6_CONF_CHANNEL 25
#define ESP32C6_CONF_PANID 0x4242
#define CHECKSUM_LEN 2
// #define MAX_RETRANSMISSIONS 4 // 最大重传次数

#define TAG "ieee802154"
/*---------------------------------------------------------------------------*/
void ieee802154_Init(rt_bool_t flag)
{
    ESP_ERROR_CHECK(esp_ieee802154_enable());
    // ESP_ERROR_CHECK(esp_ieee802154_set_coordinator(false));
    ESP_ERROR_CHECK(esp_ieee802154_set_promiscuous(false));
    ESP_ERROR_CHECK(esp_ieee802154_set_rx_when_idle(true));

    ESP_ERROR_CHECK(esp_ieee802154_set_panid(ESP32C6_CONF_PANID));
    ESP_ERROR_CHECK(esp_ieee802154_set_channel(ESP32C6_CONF_CHANNEL));

    uint8_t eui64[8] = {0};
    esp_read_mac(eui64, ESP_MAC_IEEE802154);

    if (flag) // receive时需要翻转
    {
        uint8_t eui64_rev[8] = {0};
        // 由于 IEEE 802.15.4 协议栈需要地址的逆序字节顺序，所以代码中将 eui64 数组的字节顺序反转后赋值给 eui64_rev。
        for (int i = 0; i < 8; i++)
        {
            eui64_rev[7 - i] = eui64[i];
        }
        esp_ieee802154_set_extended_address(eui64_rev);
    }
    esp_ieee802154_set_extended_address(eui64);
    if (flag)
    {
        esp_ieee802154_set_short_address(SHORT_TEST_RECEIVER);
    }
    else
    {
        esp_ieee802154_set_short_address(SHORT_TEST_SENDER);
    }

    ESP_ERROR_CHECK(esp_ieee802154_receive());

    // 获取了设备的扩展地址和短地址，并打印了设备的网络配置信息，包括PAN ID、频道、扩展地址和短地址。
    //  uint8_t extended_address[8];
    //  esp_ieee802154_get_extended_address(extended_address);
    //  ESP_LOGI(TAG, "Ready, panId=0x%04x, channel=%d, long=%02x:%02x:%02x:%02x:%02x:%02x:%02x:%02x, short=%04x",
    //           esp_ieee802154_get_panid(), esp_ieee802154_get_channel(),
    //           extended_address[0], extended_address[1], extended_address[2], extended_address[3],
    //           extended_address[4], extended_address[5], extended_address[6], extended_address[7],
    //           esp_ieee802154_get_short_address());
}
/*---------------------------------------------------------------------------*/
void send_broadcast(const void *payload, unsigned short payload_len)
{
    uint8_t buffer[256];
    memset(buffer, 0, sizeof(buffer));
    // esp_ieee802154_set_panid(ESP32C6_CONF_PANID);

    uint8_t eui64[8];
    esp_ieee802154_get_extended_address(eui64);

    ieee802154_address_t src = {
        .mode = ADDR_MODE_LONG,
        .long_address = {eui64[0], eui64[1], eui64[2], eui64[3], eui64[4], eui64[5], eui64[6], eui64[7]}};

    ieee802154_address_t dst = {
        .mode = ADDR_MODE_SHORT,
        .short_address = SHORT_BROADCAST};

    uint16_t dst_pan = PAN_BROADCAST;
    uint16_t pan_id = ESP32C6_CONF_PANID;
    //源和目的PAN ID不同，发送时依据目的PAN ID来确定帧的发送
    uint8_t hdr_len = ieee802154_header(&pan_id, &src, &dst_pan, &dst, false, &buffer[1], sizeof(buffer) - 1);

    // 将有效载荷数据添加到帧中，发送出去。
    memcpy(&buffer[1 + hdr_len], payload, payload_len);

    // CHECKSUM_LEN是校验码长度
    buffer[0] = hdr_len + payload_len + CHECKSUM_LEN;

    // for (int i = 1; i < buffer[0]; i += 8)
    // {
    //     ESP_EARLY_LOGI(TAG,"%02x %02x %02x %02x %02x %02x %02x %02x",
    //                    buffer[i], buffer[i + 1], buffer[i + 2], buffer[i + 3],
    //                    buffer[i + 4], buffer[i + 5], buffer[i + 6], buffer[i + 7]);
    // }
    esp_ieee802154_transmit(buffer, true);
}
/*********************************
函数名：send_direct_long
函数功能：发送帧到指定的长地址
**********************************/
void send_direct_long(const void *payload, unsigned short payload_len, uint8_t dst_long[8], rt_bool_t ack)
{
    // ESP_LOGI( TAG,"Send direct message to %02x:%02x:%02x:%02x:%02x:%02x:%02x:%02x on pan %04x%s",
    //          dst_long[0], dst_long[1], dst_long[2], dst_long[3], dst_long[4], dst_long[5], dst_long[6], dst_long[7],
    //          pan_id, ack ? " with ack" : "");
    uint8_t buffer[256];

    uint16_t pan_id = ESP32C6_CONF_PANID;
    esp_ieee802154_set_panid(pan_id);

    uint8_t eui64[8];
    esp_ieee802154_get_extended_address(eui64);

    ieee802154_address_t src = {
        .mode = ADDR_MODE_LONG,
        .long_address = {eui64[0], eui64[1], eui64[2], eui64[3], eui64[4], eui64[5], eui64[6], eui64[7]}};

    ieee802154_address_t dst = {
        .mode = ADDR_MODE_LONG,
        .long_address = {dst_long[0], dst_long[1], dst_long[2], dst_long[3], dst_long[4], dst_long[5], dst_long[6], dst_long[7]}};

    uint16_t dst_pan = pan_id;

    uint8_t hdr_len = ieee802154_header(&pan_id, &src, &dst_pan, &dst, ack, &buffer[1], sizeof(buffer) - 1);

    // 将有效载荷数据添加到帧中，发送出去。
    memcpy(&buffer[1 + hdr_len], payload, payload_len);

    buffer[0] = hdr_len + payload_len + CHECKSUM_LEN;

    esp_ieee802154_transmit(buffer, true);
}
/*********************************
函数名：send_direct_short
函数功能：发送帧到指定的短地址
**********************************/
void send_direct_short(const void *payload, unsigned short payload_len, uint16_t dst_short, rt_bool_t ack)
{
    // ESP_LOGI(TAG, "Send direct message to %04x on pan %04x%s", dst_short, pan_id, ack ? " with ack" : "");
    uint8_t buffer[256];
    memset(buffer, 0, sizeof(buffer));

    uint16_t pan_id = ESP32C6_CONF_PANID;
    esp_ieee802154_set_panid(pan_id);

    uint8_t eui64[8];
    esp_ieee802154_get_extended_address(eui64);

    ieee802154_address_t src = {
        .mode = ADDR_MODE_LONG,
        .long_address = {eui64[0], eui64[1], eui64[2], eui64[3], eui64[4], eui64[5], eui64[6], eui64[7]}};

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
/*---------------------------------------------------------------------------*/
/*********************************
函数名：debug_print_packet
函数功能： 函数解析并打印接收到的数据包的各个字段，
包括帧类型、安全启用、帧等待、确认请求、PAN ID 压缩、
保留字段、序列号抑制、信息元素存在、目标和源地址模式、帧版本等。
**********************************/
// void debug_print_packet(uint8_t *packet, uint8_t packet_length)
// {
//     if (packet_length < sizeof(mac_fcs_t))
//         return; // Can't be a packet if it's shorter than the frame control field

//     uint8_t position = 0;

//     mac_fcs_t *fcs = (mac_fcs_t *)&packet[position];
//     position += sizeof(uint16_t);

//     ESP_LOGI(TAG, "-----------------------");
//     ESP_LOGI(TAG, "Frame type:                   %x", fcs->frameType);
//     ESP_LOGI(TAG, "Security Enabled:             %s", fcs->secure ? "True" : "False");
//     ESP_LOGI(TAG, "Frame pending:                %s", fcs->framePending ? "True" : "False");
//     ESP_LOGI(TAG, "Acknowledge request:          %s", fcs->ackReqd ? "True" : "False");
//     ESP_LOGI(TAG, "PAN ID Compression:           %s", fcs->panIdCompressed ? "True" : "False");
//     ESP_LOGI(TAG, "Reserved:                     %s", fcs->rfu1 ? "True" : "False");
//     ESP_LOGI(TAG, "Sequence Number Suppression:  %s", fcs->sequenceNumberSuppression ? "True" : "False");
//     ESP_LOGI(TAG, "Information Elements Present: %s", fcs->informationElementsPresent ? "True" : "False");
//     ESP_LOGI(TAG, "Destination addressing mode:  %x", fcs->destAddrType);
//     ESP_LOGI(TAG, "Frame version:                %x", fcs->frameVer);
//     ESP_LOGI(TAG, "Source addressing mode:       %x", fcs->srcAddrType);

//     if (fcs->rfu1)
//     {
//         ESP_LOGE(TAG, "Reserved field 1 is set, ignoring packet");
//         return;
//     }

//     switch (fcs->frameType)
//     {
//     case FRAME_TYPE_BEACON:
//     {
//         ESP_LOGI(TAG, "Beacon");
//         break;
//     }
//     case FRAME_TYPE_DATA:
//     {
//         uint8_t sequence_number = packet[position];
//         position += sizeof(uint8_t);
//         ESP_LOGI(TAG, "Data (%u)", sequence_number);

//         uint16_t pan_id = 0;
//         uint8_t dst_addr[8] = {0};
//         uint8_t src_addr[8] = {0};
//         uint16_t short_dst_addr = 0;
//         uint16_t short_src_addr = 0;
//         bool broadcast = false;

//         switch (fcs->destAddrType)
//         {
//         case ADDR_MODE_NONE:
//         {
//             ESP_LOGI(TAG, "Without PAN ID or address field");
//             break;
//         }
//         case ADDR_MODE_SHORT:
//         {
//             pan_id = *((uint16_t *)&packet[position]);
//             position += sizeof(uint16_t);
//             short_dst_addr = *((uint16_t *)&packet[position]);
//             position += sizeof(uint16_t);
//             if (pan_id == 0xFFFF && short_dst_addr == 0xFFFF)
//             {
//                 broadcast = true;
//                 pan_id = *((uint16_t *)&packet[position]); // srcPan
//                 position += sizeof(uint16_t);
//                 ESP_LOGI(TAG, "Broadcast on PAN %04x", pan_id);
//             }
//             else
//             {
//                 ESP_LOGI(TAG, "On PAN %04x to short address %04x", pan_id, short_dst_addr);
//             }
//             break;
//         }
//         case ADDR_MODE_LONG:
//         {
//             pan_id = *((uint16_t *)&packet[position]);
//             position += sizeof(uint16_t);
//             for (uint8_t idx = 0; idx < sizeof(dst_addr); idx++)
//             {
//                 dst_addr[idx] = packet[position + sizeof(dst_addr) - 1 - idx];
//             }
//             position += sizeof(dst_addr);
//             ESP_LOGI(TAG, "On PAN %04x to long address %02x:%02x:%02x:%02x:%02x:%02x:%02x:%02x", pan_id, dst_addr[0],
//                      dst_addr[1], dst_addr[2], dst_addr[3], dst_addr[4], dst_addr[5], dst_addr[6], dst_addr[7]);
//             break;
//         }
//         default:
//         {
//             ESP_LOGE(TAG, "With reserved destination address type, ignoring packet");
//             return;
//         }
//         }

//         switch (fcs->srcAddrType)
//         {
//         case ADDR_MODE_NONE:
//         {
//             ESP_LOGI(TAG, "Originating from the PAN coordinator");
//             break;
//         }
//         case ADDR_MODE_SHORT:
//         {
//             short_src_addr = *((uint16_t *)&packet[position]);
//             position += sizeof(uint16_t);
//             ESP_LOGI(TAG, "Originating from short address %04x", short_src_addr);
//             break;
//         }
//         case ADDR_MODE_LONG:
//         {
//             for (uint8_t idx = 0; idx < sizeof(src_addr); idx++)
//             {
//                 src_addr[idx] = packet[position + sizeof(src_addr) - 1 - idx];
//             }
//             position += sizeof(src_addr);
//             ESP_LOGI(TAG, "Originating from long address %02x:%02x:%02x:%02x:%02x:%02x:%02x:%02x", src_addr[0], src_addr[1],
//                      src_addr[2], src_addr[3], src_addr[4], src_addr[5], src_addr[6], src_addr[7]);
//             break;
//         }
//         default:
//         {
//             ESP_LOGE(TAG, "With reserved source address type, ignoring packet");
//             return;
//         }
//         }

//         uint8_t *header = &packet[0];
//         uint8_t header_length = position;
//         uint8_t *data = &packet[position];
//         uint8_t data_length = packet_length - position - sizeof(uint16_t);

//         // 如果有效载荷内容是字符串，可以用以下方法打印有效载荷的内容
//         ESP_LOGI(TAG, "Payload data: %.*s", data_length, data);

//         ESP_LOGI(TAG, "Data length: %u", data_length);

//         position += data_length;
//         uint16_t checksum = *((uint16_t *)&packet[position]);

//         ESP_LOGI(TAG, "Checksum: %04x", checksum);

//         ESP_LOGI(TAG, "PAN %04x S %04x %02X:%02X:%02X:%02X:%02X:%02X:%02X:%02X to %04x %02X:%02X:%02X:%02X:%02X:%02X:%02X:%02X %s", pan_id,
//                  short_src_addr, src_addr[0], src_addr[1], src_addr[2], src_addr[3], src_addr[4], src_addr[5], src_addr[6], src_addr[7],
//                  short_dst_addr, dst_addr[0], dst_addr[1], dst_addr[2], dst_addr[3], dst_addr[4], dst_addr[5], dst_addr[6], dst_addr[7],
//                  broadcast ? "BROADCAST" : "");

//         if (broadcast)
//             for (uint8_t idx = 0; idx < 8; idx++)
//                 dst_addr[idx] = 0xFF;

//         break;
//     }
//     case FRAME_TYPE_ACK:
//     {
//         uint8_t sequence_number = packet[position++];
//         ESP_LOGI(TAG, "Ack (%u)", sequence_number);
//         break;
//     }
//     default:
//     {
//         ESP_LOGE(TAG, "Packet ignored because of frame type (%u)", fcs->frameType);
//         break;
//     }
//     }
//     ESP_LOGI(TAG, "-----------------------");
// }
void debug_print_packet(uint8_t *packet, uint8_t packet_length)
{
    if (packet_length < sizeof(mac_fcs_t))
        return; // Can't be a packet if it's shorter than the frame control field

    ESP_LOGI(TAG, "rx OK, received %d bytes", packet_length);
    for (uint8_t idx = 1; idx < packet_length; idx += 8)
    {
        ESP_LOGI(TAG, "%02x %02x %02x %02x %02x %02x %02x %02x",
                       packet[idx], packet[idx + 1], packet[idx + 2], packet[idx + 3],
                       packet[idx + 4], packet[idx + 5], packet[idx + 6], packet[idx + 7]);
    }

}
