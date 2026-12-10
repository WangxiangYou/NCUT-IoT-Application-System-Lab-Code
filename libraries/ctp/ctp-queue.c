#include "ctp-queue.h"
#include <string.h>
#include "rtthread.h"
#include "port.h"

static inline void q_enter(void) { rtt_enter_critical(); }
static inline void q_exit(void) { rtt_exit_critical(); }

static queue_t message_queue[QUEUE_SIZE];
static int head = 0;
static int tail = 0;
static int size = 0;

// 初始化队列
void Queue_init(void)
{
    head = 0;
    tail = 0;
    size = 0;
    memset(message_queue, 0, sizeof(message_queue));
    rt_kprintf("QueueC: Message queue cleared\n");
}

// 检查队列是否为空
bool Queue_empty(void)
{
    return (size == 0);
}

// 检查队列是否已满
bool Queue_full(void)
{
    return (size >= QUEUE_SIZE);
}

// 获取队列当前大小
uint8_t Queue_size(void)
{
    return size;
}

// 获取队列容量
uint8_t Queue_maxSize(void)
{
    return QUEUE_SIZE;
}

// 查看队首元素
queue_t Queue_head(void)
{
    if (Queue_empty())
        return NULL;
    return message_queue[head];
}

// 出队操作
queue_t Queue_dequeue()
{
    q_enter();
    if (Queue_empty())
    {
        q_exit();
        return NULL;
    }
    queue_t t = message_queue[head];
    // rt_kprintf("Queued: size is %d\n",size);
    message_queue[head] = NULL; // 防止重复释放
    head = (head + 1) % QUEUE_SIZE;
    size--;
    q_exit();
    return t;
}

// 入队操作
error_t Queue_enqueue(queue_t newVal)
{
    if (!newVal) return FAIL;
    q_enter();
    if (size >= QUEUE_SIZE) { q_exit(); return FAIL; }
    
        message_queue[tail] = newVal;
       tail = (tail + 1) % QUEUE_SIZE;
        size++;
    q_exit();
        return SUCCESS;
    
}

// 获取指定索引元素（相对队头）
queue_t Queue_element(uint8_t idx)
{
    if (idx >= size) return NULL;
    int pos = head + idx;
    if (pos >= QUEUE_SIZE) pos -= QUEUE_SIZE;
    return message_queue[pos];
}

// 调试打印队列内容
void Queue_print(void)
{
    rt_kprintf("QueueC: Message Queue Status:\n");
    rt_kprintf("  Size: %d/%d\n", size, QUEUE_SIZE);
    rt_kprintf("  Head: %d, Tail: %d\n", head, tail);
    rt_kprintf("  Empty: %s, Full: %s\n",
               Queue_empty() ? "Yes" : "No",
               Queue_full() ? "Yes" : "No");
}
