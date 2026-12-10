#ifndef CTP_TEMP_TASK_H
#define CTP_TEMP_TASK_H

// #include "rtthread.h"
#include "ctp-common.h"
#include <stdint.h>

// 广播任务参数
#define CTP_COLLECTION_TASKID    1          // 任务id 0-3
#define CTP_BROADCAST_MAX_HOPS   3          // 广播允许的最大跳数
#define CTP_COLLECTION_DURATION  (5 * 60)   // 收集时长 (秒)，这里是 5 分钟，300秒
#define CTP_COLLECTION_INTERVAL  10         // 收集频率 (秒)，比如每 10 秒一次


//处理重复任务缓存
#define TASK_CACHE_TIMEOUT  (RT_TICK_PER_SECOND * 30)  // 30秒超时
#define MAX_CACHED_TASKS 16  // 增大缓存容量

typedef struct {
    uint8_t task_id;    
    uint32_t timestamp;
    bool valid;         // 有效标志位
} task_cache_t;


// 新增：临时任务状态管理结构
typedef struct {
    bool active;                    // 任务是否激活
    uint8_t task_id;               // 任务ID
    am_addr_t temp_parent;         // 临时父节点
    uint16_t tasktime;              // 任务时长（分钟）
    uint16_t frequency;             // 发送频率（秒）
    uint32_t start_time;           // 任务开始时间
    rt_timer_t task_timer;         // 任务超时定时器
    rt_timer_t send_timer;         // 数据发送定时器
} temp_task_info_t;


void send_broadcast_task(uint8_t task_id, uint8_t hopcount, uint16_t tasktime, uint16_t frequency);
void send_temp_data(uint8_t *payload, uint8_t payload_len);
void handle_temp_data_forward(message_t *payload, uint8_t payloadlen);
bool is_duplicate_task(uint8_t task_id);
static void cleanup_task_cache(void);

void temp_task_init(void);
bool is_temp_task_active(void);
void start_temp_task(uint8_t task_id, am_addr_t parent, uint16_t tasktime, uint16_t frequency);
void stop_temp_task(void);

error_t ctp_set_temp_root(void);
bool ctp_is_temp_root(void);

// CTP功能控制函数
bool is_normal_ctp_active(void);          // 是在正常ctp模式下


#endif // CTP_TEMP_TASK_H
