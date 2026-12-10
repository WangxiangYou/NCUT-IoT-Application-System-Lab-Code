#ifndef CTP_QUEUE_H_
#define CTP_QUEUE_H_

#include <stdint.h>
#include <stdbool.h>
#include "ctp-common.h"

// 队列元素类型定义
typedef fe_queue_entry_t* queue_t;


/* 队列操作API */
void Queue_init(void);
bool Queue_empty(void);
bool Queue_full(void);
uint8_t Queue_size(void);
uint8_t Queue_maxSize(void);
queue_t Queue_head(void);
queue_t Queue_dequeue(void);
error_t Queue_enqueue(queue_t newVal);
queue_t Queue_element(uint8_t idx);
void Queue_print(void);

#endif /* __QUEUE_H__ */