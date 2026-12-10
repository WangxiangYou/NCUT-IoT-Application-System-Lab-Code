#ifndef CTP_ROUTE_INFO_H
#define CTP_ROUTE_INFO_H

#include <stdint.h>
#include <stdbool.h>
#include <rtthread.h>
#include "ctp-common.h"

#define TOS_BCAST_ADDR 0xFFFF

enum {
    AM_TREE_ROUTING_CONTROL = 0xCE, // 控制消息的地址，用于树形路由协议的消息标识
    BEACON_INTERVAL = 8000, // 信标间隔（时间单位为 tick，8192 是一个示例值）
    INVALID_ADDR  = TOS_BCAST_ADDR,// 无效地址，使用广播地址表示无效节点地址
    ETX_THRESHOLD = 50,     // 临时降低阈值，便于测试 // 预计传输次数（ETX）阈值：链路质量小于 20% 时，ETX 为 5，度量值为 50
    PARENT_SWITCH_THRESHOLD = 15, // 父节点切换阈值，当链路的 ETX 大于该值时，会考虑切换父节点
    MAX_METRIC = 0xFFFF, // 最大度量值，通常用于表示最差的路径质量
}; 


typedef struct {
    am_addr_t parent;
    uint16_t etx;
    bool haveHeard;
    bool congested;
} route_info_t;

// Routing table entry
typedef struct {
  am_addr_t neighbor;
  route_info_t info;
} routing_table_entry_t;


#endif //_TREE_ROUTING_H
