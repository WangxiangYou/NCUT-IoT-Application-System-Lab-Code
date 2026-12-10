#include "ctp-pool.h"
#include <stddef.h>
#include "port.h"
// Message pool
static message_t message_pool[FORWARD_COUNT];
static message_t*  message_queue[FORWARD_COUNT];
static uint8_t message_pool_free;
static uint8_t message_pool_head;
static uint8_t message_pool_tail;
// Queue entry pool
static fe_queue_entry_t qentry_pool[FORWARD_COUNT];
static fe_queue_entry_t*  qentry_queue[FORWARD_COUNT];
static uint8_t qentry_pool_free;
static uint8_t qentry_pool_head;
static uint8_t qentry_pool_tail;

static inline void pool_enter(void){ rtt_enter_critical(); }
static inline void pool_exit(void){ rtt_exit_critical(); }

// 初始化内存池
error_t message_pool_init() {
    pool_enter();
    for (int i = 0; i < FORWARD_COUNT; i++) {
        message_queue[i] = &message_pool[i];  // 将每个池元素的地址存入队列
    }
    message_pool_free = FORWARD_COUNT;
    message_pool_head = 0;
    message_pool_tail = 0;
     pool_exit();
    return SUCCESS;
}
error_t  qentry_pool_init() {
    pool_enter();
    for (int i = 0; i < FORWARD_COUNT; i++) {
        qentry_queue[i] = &qentry_pool[i];  // 将每个池元素的地址存入队列
    }
    qentry_pool_free = FORWARD_COUNT;
    qentry_pool_head = 0;
    qentry_pool_tail = 0;
    pool_exit();
    return SUCCESS;
}
// 检查内存池是否为空
bool message_pool_empty() {
    return message_pool_free == 0;
}
bool qentry_pool_empty() {
    return qentry_pool_free == 0;
}
// 获取当前空闲元素数量
uint8_t message_pool_size() {
    return message_pool_free;
}
uint8_t qentry_pool_size() {
    return qentry_pool_free;
}
//获取内存池最大容量
uint8_t pool_max_size() {
    return FORWARD_COUNT;
}
//从池中获取一个元素
message_t* message_Pool_get() {
    pool_enter();
    if (message_pool_free == 0) return NULL;
    message_t* rval = message_queue[message_pool_head];
    message_queue[message_pool_head] = NULL;
    message_pool_head = (message_pool_head + 1) % FORWARD_COUNT;
    message_pool_free--;
    pool_exit();
    // rt_kprintf("[POOL] get: free=%d, head=%d, tail=%d\n", message_pool_free, message_pool_head, message_pool_tail);
    return rval;
}
fe_queue_entry_t* qentry_Pool_get() {
    pool_enter();
    if (qentry_pool_free == 0) return NULL;
    fe_queue_entry_t* rval = qentry_queue[qentry_pool_head];
    qentry_queue[qentry_pool_head] = NULL;
    qentry_pool_head = (qentry_pool_head + 1) % FORWARD_COUNT;
    qentry_pool_free--;
    pool_exit();
    // rt_kprintf("[QPOOL] get: free=%d, head=%d, tail=%d\n", qentry_pool_free, qentry_pool_head, qentry_pool_tail);
    return rval;
}
//将一个新元素放回池中
error_t put_message_to_pool(message_t* newVal) {
    if (!newVal) return FAIL;
    pool_enter();
    if (message_pool_free >= FORWARD_COUNT) {
        // rt_kprintf("ERROR: message pool overflow! \n");
        return FAIL;
    }
    message_queue[message_pool_tail] = newVal;
    message_pool_tail = (message_pool_tail + 1) % FORWARD_COUNT;
    message_pool_free++;
     pool_exit();
    // rt_kprintf("[POOL] put: free=%d, head=%d, tail=%d\n", message_pool_free, message_pool_head, message_pool_tail);
    return SUCCESS;
}
error_t put_qentry_to_pool(fe_queue_entry_t * newVal) {
     if (!newVal) return FAIL;
    pool_enter();
    if (qentry_pool_free >= FORWARD_COUNT) {
        // rt_kprintf("ERROR: queue pool overflow!\n");
        return FAIL;
    }
    qentry_queue[qentry_pool_tail] = newVal;
    qentry_pool_tail = (qentry_pool_tail + 1) % FORWARD_COUNT;
    qentry_pool_free++;
    pool_exit();
    // rt_kprintf("[QPOOL] put: free=%d, head=%d, tail=%d\n", qentry_pool_free, qentry_pool_head, qentry_pool_tail);
    return SUCCESS;
}




