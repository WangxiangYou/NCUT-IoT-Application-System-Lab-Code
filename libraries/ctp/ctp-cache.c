#include "ctp-cache.h"
#include <string.h>
#include "rtthread.h"

#define SIZE CACHE_SIZE  // 设置缓存的大小

   ctp_packet_sig_t cache[SIZE];
   static uint8_t first;
   static uint8_t count;


// 初始化 LRU 缓存
int init_cache() {
  first = 0;
   count = 0;
   rt_kprintf("CTP LRU Cache initialized with SIZE %d\n", SIZE);
    return 0;
}

// 查找缓存中的包，如果找到则返回其索引，否则返回缓存大小
static uint8_t cache_lookup(message_t* msg) {
    if (!msg) return count;
    uint8_t i;
    uint8_t idx;
     ctp_data_header_t *header = (ctp_data_header_t *)msg->data;
    for (i = 0; i < count; i++) {
        idx = (i + first) % SIZE;
        if (header->origin == cache[idx].origin && 
            header->originSeqNo == cache[idx].seqno
            ) {
           break;
        }
    }
    return i;
}

// 移除指定索引位置的缓存项
static void cache_remove(int i) {
   uint8_t j;
        if (i >= count) 
            return;
        if (i == 0) {
            //shift all by moving first
            first = (first + 1) % SIZE;
        } else {
            //shift everyone down
            for (j = i; j < count-1; j++) {
	      cache[(first + j) % SIZE] = cache[(first + j + 1) % SIZE];
	    }
        }
        count--;
}

// 插入包到缓存中
void cache_insert(message_t *msg) {
    if (!msg) return;
    uint8_t i;
    ctp_data_header_t *header = (ctp_data_header_t *)msg->data;
    // rt_kprintf("cache_insert: origin=%u, seqno=%u\n", header->origin, header->originSeqNo);
        if (count == SIZE ) {
	  i = cache_lookup(msg);
	  cache_remove(i);
        }
        //now count < SIZE
    cache[(first + count) % SIZE].origin = header->origin;
	cache[(first + count) % SIZE].seqno  = header->originSeqNo;
	// cache[(first + count) % SIZE].thl    = header->thl;
        count++;
}

// 检查包是否在缓存中
bool lur_cache_lookup(message_t* msg) {
    return cache_lookup(msg) < count;
}

// 清空缓存
void cache_flush() {
    init_cache();
}


