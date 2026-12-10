#ifndef CTP_CACHE_H
#define CTP_CACHE_H

#include <stdint.h>
// #include <rtthread.h>
#include <stdbool.h>
#include "ctp-common.h"

// CTP 包的签名结构体
typedef struct {
    uint16_t origin;
    uint8_t seqno;
    uint8_t thl;
    uint8_t type;
} ctp_packet_sig_t;



// 函数声明
int init_cache();   
static uint8_t cache_lookup(message_t* msg);
static void cache_remove(int i);                      
void cache_insert(message_t *msg);              // 插入包到缓存中
bool lur_cache_lookup(message_t* msg);              // 检查包是否在缓存中
void cache_flush();                           // 清空缓存

#endif // CTP_CACHE_H
