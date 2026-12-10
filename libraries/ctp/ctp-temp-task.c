#include "ctp.h"
#include "ctp-temp-task.h"
#include "rtthread.h"
#include <string.h>

// 全局变量
static ctp_routing_header_t brodcastMsg = {0}; // 初始化为0
static ctp_data_header_t dataMsg ={0};
static bool state_is_temp_root = FALSE;

task_cache_t cached_tasks[MAX_CACHED_TASKS]; 
temp_task_info_t current_task = {0};

void temp_task_init(void)
{
    memset(cached_tasks, 0, sizeof(cached_tasks));
    memset(&current_task, 0, sizeof(temp_task_info_t));
    current_task.active = false;
    current_task.temp_parent = 0xFFFF;
    current_task.task_timer = RT_NULL;
    current_task.send_timer = RT_NULL;
}

void send_broadcast_task(uint8_t task_id, uint8_t hopcount, uint16_t tasktime, uint16_t frequency)
{
  // Initialize beacon message
  brodcastMsg.options |= CTP_OPT_UAV_MODE; // 启用临时收集
  brodcastMsg.options |= ((task_id & 0x03) << 3);
  brodcastMsg.hopcount=hopcount;   //3跳内
  brodcastMsg.tasktime=tasktime;  //5分钟
  brodcastMsg.frequency=frequency; //10秒
rt_kprintf("Sending broadcast: tasktime=%d, frequency=%d\n", tasktime, frequency);
// rt_kprintf("Sending broadcast: tasktime=%d, frequency=%d\n",brodcastMsg.tasktime, brodcastMsg.frequency);
  message_t msg;
  memcpy(msg.data, &brodcastMsg, sizeof(brodcastMsg));
  ctp_beacon_send(&msg, sizeof(brodcastMsg));
}
void send_temp_data(uint8_t *payload, uint8_t payload_len)
{
  uint8_t ctp_header_len = sizeof(ctp_data_header_t);
  uint8_t total_len = ctp_header_len + payload_len;

  // 使用静态变量跟踪序列号
    static uint8_t seqno = 0;

  // 初始化协议头（全部字段显式赋值）
    ctp_data_header_t dataMsg = {
        .options = CTP_OPT_UAV_MODE | CTP_OPT_UAV_CMD,
        .originSeqNo =seqno++, // 序列号递增
        .etx = 0
    };
     // 3. 构造完整消息前检查缓冲区大小
    if(total_len > DATA_LENGTH) {
        rt_kprintf("Error: message too large\n");
        return;
    }
   // 构造完整消息（使用动态分配或静态大缓冲区）
    uint8_t buffer[DATA_LENGTH];
    memcpy(buffer, &dataMsg, ctp_header_len);
    memcpy(buffer + ctp_header_len, payload, payload_len);

  message_t msg;
  memcpy(msg.data, buffer, total_len);
  ctp_data_send(&msg, total_len, current_task.temp_parent, 1);
}
void handle_temp_data_forward(message_t *payload, uint8_t payloadlen)
{
    if (current_task.temp_parent == 0xFFFF) {
        rt_kprintf("No temp parent set, dropping frame\n");
        return;
    }

   ctp_data_send(payload, payloadlen, current_task.temp_parent, 1);
}
//关于重复广播帧的处理
// 清理过期缓存
static void cleanup_task_cache(void)
{
    uint32_t now = rt_tick_get();
    for(int i = 0; i < MAX_CACHED_TASKS; i++) {
        if(cached_tasks[i].valid && 
           (now - cached_tasks[i].timestamp) > TASK_CACHE_TIMEOUT) {
            cached_tasks[i].valid = false;
        }
    }
}

bool is_duplicate_task(uint8_t task_id)
{
    uint32_t now = rt_tick_get();
    bool found_empty = false;
    int empty_slot = 0;

    // 先清理过期缓存
    cleanup_task_cache();

    // 检查是否重复
    for(int i = 0; i < MAX_CACHED_TASKS; i++) {
        if(cached_tasks[i].valid) {
            if(cached_tasks[i].task_id == task_id) {
                // 更新时间戳
                cached_tasks[i].timestamp = now;
                return true;
            }
        } else if(!found_empty) {
            found_empty = true;
            empty_slot = i;
        }
    }

    // 记录新任务
    if(found_empty) {
        cached_tasks[empty_slot].task_id = task_id;
        cached_tasks[empty_slot].timestamp = now;
        cached_tasks[empty_slot].valid = true;
    } else {
        // 如果没有空位,覆盖最旧的记录
        uint32_t oldest = now;
        int oldest_idx = 0;
        for(int i = 0; i < MAX_CACHED_TASKS; i++) {
            if(cached_tasks[i].timestamp < oldest) {
                oldest = cached_tasks[i].timestamp;
                oldest_idx = i;
            }
        }
        cached_tasks[oldest_idx].task_id = task_id;
        cached_tasks[oldest_idx].timestamp = now;
        cached_tasks[oldest_idx].valid = true;
    }

    return false;
}

// 检查是否有临时任务激活
bool is_temp_task_active(void) {
    return current_task.active;
}
// 任务超时回调函数
void temp_task_timeout_callback(void *parameter) {
    rt_kprintf("Temp task timeout, stopping collection\n");
    stop_temp_task();
}
// 数据发送定时器回调函数
void temp_data_send_callback(void *parameter) {
    if (current_task.active && current_task.temp_parent != 0xFFFF) {
        // 获取传感器数据（这里用模拟数据）
        static uint32_t data_counter = 0;
        char temp_data[32];
        snprintf(temp_data, sizeof(temp_data), "sensor_%lu", data_counter++);
        
        rt_kprintf("Sending temp data: %s\n", temp_data);
        send_temp_data((uint8_t*)temp_data, strlen(temp_data));
    }
}
// 启动临时任务
void start_temp_task(uint8_t task_id, am_addr_t parent, uint16_t tasktime, uint16_t frequency)
{
    rt_kprintf("Starting temp task: ID=%d, parent=0x%04x, time=%d s, freq=%d s\n", 
               task_id, parent, tasktime, frequency);
    
    // 如果已有任务在运行，先停止
    if (current_task.active) {
        stop_temp_task();
    }
    
    // 设置任务参数
    current_task.active = true;
    current_task.task_id = task_id;
    current_task.temp_parent = parent;
    current_task.tasktime = tasktime;
    current_task.frequency = frequency;
    current_task.start_time = rt_tick_get();
    
    // 创建任务超时定时器
    rt_tick_t timeout_ticks = tasktime * RT_TICK_PER_SECOND;
    if (current_task.task_timer != RT_NULL) {
        rt_timer_delete(current_task.task_timer);
    }
    current_task.task_timer = rt_timer_create(
        "temp_task_timer",
        temp_task_timeout_callback,
        RT_NULL,
        timeout_ticks,
        RT_TIMER_FLAG_ONE_SHOT | RT_TIMER_FLAG_SOFT_TIMER
    );
    
    // 创建数据发送定时器（转换秒到tick）
    rt_tick_t send_ticks = frequency * RT_TICK_PER_SECOND;
    if (current_task.send_timer != RT_NULL) {
        rt_timer_delete(current_task.send_timer);
    }
    current_task.send_timer = rt_timer_create(
        "temp_send_timer",
        temp_data_send_callback,
        RT_NULL,
        send_ticks,
        RT_TIMER_FLAG_PERIODIC | RT_TIMER_FLAG_SOFT_TIMER
    );
    
    // 启动定时器
    if (current_task.task_timer != RT_NULL) {
        rt_timer_start(current_task.task_timer);
    }
    if (current_task.send_timer != RT_NULL) {
        rt_timer_start(current_task.send_timer);
    }
    // 立即发送第一次数据
    temp_data_send_callback(RT_NULL);
}
// 停止临时任务
void stop_temp_task(void) {
    rt_kprintf("Stopping temp task, returning to normal CTP mode\n");
    
    // 停止并删除定时器
    if (current_task.task_timer != RT_NULL) {
        rt_timer_stop(current_task.task_timer);
        rt_timer_delete(current_task.task_timer);
        current_task.task_timer = RT_NULL;
    }
    
    if (current_task.send_timer != RT_NULL) {
        rt_timer_stop(current_task.send_timer);
        rt_timer_delete(current_task.send_timer);
        current_task.send_timer = RT_NULL;
    }
    
    // 清理任务状态
    memset(&current_task, 0, sizeof(temp_task_info_t));
    current_task.active = false;
    current_task.temp_parent = 0xFFFF;
  
}
error_t ctp_set_temp_root(void)
{
    state_is_temp_root = TRUE;
    return SUCCESS;
}
bool ctp_is_temp_root(void)
{
    return state_is_temp_root;
}
// CTP功能控制函数
bool is_normal_ctp_active(void) {
    // 临时任务期间不发送正常数据
    return !current_task.active;
}

