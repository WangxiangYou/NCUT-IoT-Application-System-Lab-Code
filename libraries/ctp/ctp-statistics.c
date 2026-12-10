#include "ctp-statistics.h"

seq_tracker_t seq_table[MAX_NODES];
int total_sent_packets = 0;
int total_received_packets = 0;
int total_lost_packets = 0;


// 用于初始化序列号跟踪表
void init_seq_table(void) {
    for (int i = 0; i < MAX_NODES; i++) {
        seq_table[i].src_addr = 0;  // 地址初始化为0，表示空槽
        seq_table[i].last_seq_no = 0;  // 序列号初始化为0
    }
}