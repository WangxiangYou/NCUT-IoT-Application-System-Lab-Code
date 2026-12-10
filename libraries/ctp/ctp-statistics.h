#ifndef CTP_STATISTICS_H
#define CTP_STATISTICS_H

#include "rtthread.h"
#include "ctp-common.h"
#include <stdint.h>


#define MAX_NODES 20
// 定义一个全局表来存储源节点的最后序列号
typedef struct {
    am_addr_t src_addr;  // 源节点地址
    uint8_t last_seq_no;  // 最后接收到的序列号
} seq_tracker_t;
// 全局统计管理

// 全局统计管理 - 外部声明
extern seq_tracker_t seq_table[MAX_NODES];  // 用于存储所有源节点的序列号跟踪
extern int total_sent_packets;      // 各节点发送的包总数（理论值）
extern int total_received_packets;  // 接收到的包总数
extern int total_lost_packets;  // 丢失的包总数

void init_seq_table(void);

#endif // CTP_STATISTICS_H
