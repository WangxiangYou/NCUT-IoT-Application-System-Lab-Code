#ifndef CTP_LINK_ESTIMATE_H_
#define CTP_LINK_ESTIMATE_H_

#include "rtthread.h"
#include "ctp-common.h"

// Number of entries in the neighbor table
#define NEIGHBOR_TABLE_SIZE 10

enum {
  AM_BROADCAST_ADDR = 0xffff,
};
// Masks for the flag field in the link estimation header
enum {
  // use last four bits to keep track of
  // how many footer entries there are
  NUM_ENTRIES_FLAG = 15,
};//这是一个掩码值，表示在链路估算协议中，控制字节的低 4 位用于表示链路质量条目的数量。

// link estimator header added to
// every message passing through the link estimator
//这是每个数据包头部的一部分，附加到通过链路估算器传输的每个数据包中。
typedef struct {
  uint8_t flags;// 标志位
  uint8_t seq;// 序列号
} linkest_header_t;

// for outgoing link estimator message
// so that we can compute bi-directional quality
typedef struct {
  am_addr_t ll_addr;
  uint8_t inquality;// 入向链路质量（1~255之间，1为最差，255为最好）
} neighbor_stat_entry_t;//表示单个邻居节点的链路质量信息。

// we put the above neighbor entry in the footer
typedef struct {
  neighbor_stat_entry_t neighborList[0];// 存储邻居节点的链路质量信息
} linkest_footer_t;//是数据包的尾部部分，包含一个或多个邻居的链路质量信息

// Flags for the neighbor table entry
enum {
  VALID_ENTRY = 0x1, // 有效的链路条目
  // A link becomes mature after BLQ_PKT_WINDOW
  // packets are received and an estimate is computed
  MATURE_ENTRY = 0x2,// 成熟的链路，表示已经收集到足够的数据进行链路质量估算
  // Flag to indicate that this link has received the
  // first sequence number
  INIT_ENTRY = 0x4,// 初始化链路，表示链路还未完成初步质量评估
  // The upper layer has requested that this link be pinned
  // Useful if we don't want to lose the root from the table
  PINNED_ENTRY = 0x8 // 固定条目，防止该链路从表中删除
};

// neighbor table entry
typedef struct {
  // 邻居节点的链路层地址
  am_addr_t ll_addr; 
  // 上次接收到的信标序列号
  uint8_t lastseq; 
  // 自上次估算更新以来接收到的信标包数
  uint8_t rcvcnt;
  // 自上次估算更新以来丢失的信标包数
  uint8_t failcnt;
  // 状态标志，表示链路的不同状态
  uint8_t flags;
  // 入向链路年龄（老化计数器）
  uint8_t inage;
  // 出向链路年龄
  uint8_t outage; 
  // inbound and outbound link qualities in the range [1..255]
  // 1 bad, 255 good
  uint8_t inquality; // 入向链路质量 
  uint8_t outquality;// 出向链路质量
  // 双向ETX
  uint16_t eetx;
 // 成功传输的包数（从上次数据估算更新以来）
  uint8_t data_success;
  // 总传输尝试次数（从上次数据估算更新以来）
  uint8_t data_total;
} neighbor_table_entry_t; 

void ctp_link_estimate_init(am_addr_t node_addr);
void NeighborTable_init(void);//C初始化邻居表
static void initNeighborIdx(uint8_t i, am_addr_t ll_addr);//初始化指定索引的邻居
static uint8_t findIdx(am_addr_t ll_addr);
static uint8_t findEmptyNeighborIdx(void);
static uint8_t findWorstNeighborIdx(uint8_t thresholdEETX);//查找最差邻居
static void updateReverseQuality(am_addr_t neighbor, uint8_t outquality);//更新反向链路质量
static void updateEETX(neighbor_table_entry_t *ne, uint16_t newEst);//更新ETX
static void updateDEETX(neighbor_table_entry_t *ne);//根据数据包接收率更新etx
static uint8_t computeBidirEETX(uint8_t q1, uint8_t q2);//双向ETX计算
error_t pin_neighbor(am_addr_t neighbor);
error_t unpin_neighbor(am_addr_t neighbor);
error_t clear_dlq(am_addr_t neighbor);
uint16_t get_link_quality(am_addr_t neighbor);
error_t insertNeighbor(am_addr_t neighbor);
error_t LinkEstimator_txAck(am_addr_t neighbor);
error_t LinkEstimator_txNoAck(am_addr_t neighbor);
void updateNeighborTableEst(am_addr_t n);//根据信标统计更新链路质量
void updateNeighborEntryIdx(uint8_t idx, uint8_t seq);
void processReceivedMessage(uint16_t from,uint8_t *msg,void* payload, uint8_t len,uint8_t beacon_len);
uint8_t addLinkEstHeaderAndFooter(ctp_routing_header_t*msg, uint8_t len);


#endif //CTP_LINK_ESTIMATE_H_