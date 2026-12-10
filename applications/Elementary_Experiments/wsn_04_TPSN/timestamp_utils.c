#include "timestamp_utils.h"
#include <esp_log.h>
#include <driver/gptimer.h>
#include <string.h>

static const char *TAG = "timestamp_utils";

static rt_mutex_t clock_mutex = RT_NULL;

// ====================  (基于ESP32 GPTimer 1μs精度) ====================
static volatile int64_t hardware_timestamp_us = 0;  // 1μs计数
static gptimer_handle_t hw_timer = NULL;             // GPTimer硬件句柄
static const uint32_t GPTIMER_MAX_CNT = UINT32_MAX;  // GPTimer是32位向上计数，最大计数值
static const uint32_t TIMER_TICK_PER_US = 1;         // 1MHz = 1个tick = 1微秒 

/* ==================== 高精度定时器实现 (1μs精度) ==================== */

// 硬件定时器闹钟回调（原生1μs精度，处理溢出+64位时间戳累加）
static bool high_precision_timer_callback(gptimer_handle_t timer, const gptimer_alarm_event_data_t *edata, void *parameter)
{
    // 进入中断临界区
    rt_interrupt_enter();
    // 累加溢出的计数值，实现无上限的64位微秒时间戳
    hardware_timestamp_us += GPTIMER_MAX_CNT;
    rt_interrupt_leave();
    // 返回true：自动重载继续计数
    return true;
}

// 初始化高精度定时器
static void high_precision_timer_init(void) {
    // 配置GPTimer：1MHz分辨率=1μs、向上计数、默认时钟源
    gptimer_config_t timer_config = {
        .clk_src = GPTIMER_CLK_SRC_DEFAULT,
        .direction = GPTIMER_COUNT_UP,
        .resolution_hz = 1000000,  // 核心配置：1,000,000 Hz = 1微秒精度
    };

    // 创建硬件定时器实例
    esp_err_t ret = gptimer_new_timer(&timer_config, &hw_timer);
    if (ret != ESP_OK || hw_timer == NULL) {
        ESP_LOGE(TAG, "高精度定时器创建失败! ret=0x%x", ret);
        return;
    }

    // 注册定时器闹钟回调函数
    gptimer_event_callbacks_t cbs = {
        .on_alarm = high_precision_timer_callback,
    };
    ret = gptimer_register_event_callbacks(hw_timer, &cbs, NULL);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "定时器注册回调失败! ret=0x%x", ret);
        return;
    }

    // 配置闹钟：计数到最大值触发溢出回调，自动重载
    gptimer_alarm_config_t alarm_config = {
        .alarm_count = GPTIMER_MAX_CNT,
        .flags.auto_reload_on_alarm = 1,
        .reload_count = 0
    };
    ret = gptimer_set_alarm_action(hw_timer, &alarm_config);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "定时器配置闹钟失败! ret=0x%x", ret);
        return;
    }

    // 使能+启动定时器
    gptimer_enable(hw_timer);
    ret = gptimer_start(hw_timer);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "高精度定时器启动失败! ret=0x%x", ret);
        return;
    }

    ESP_LOGI(TAG, "高精度定时器初始化成功，分辨率: 1μs (原生硬件精度)");
}

// 实时获取GPTimer当前计数值(1μs精度)
static inline int64_t get_gptimer_current_us(void)
{
    int64_t current_cnt = 0;
    int64_t overflow_count = hardware_timestamp_us;
    gptimer_get_raw_count(hw_timer, &current_cnt);
    
    // 检查是否在获取计数值后发生了溢出
    if (hardware_timestamp_us != overflow_count) {
        // 如果发生了溢出，重新获取计数值
        gptimer_get_raw_count(hw_timer, &current_cnt);
        overflow_count = hardware_timestamp_us;
    }
    
    // 硬件计数值 + 溢出累加值 = 真实的微秒级时间戳
    return overflow_count + current_cnt;
}

/* ==================== 时间戳获取函数  ==================== */

// 获取高精度时间戳（微秒）
int64_t get_hardware_timestamp_us(void) {
    return get_gptimer_current_us();
}

// 获取系统时间戳（毫秒）
int64_t get_system_timestamp_ms(void) {
    return get_hardware_timestamp_us() / 1000;
}

// 获取RTOS tick时间戳 
int64_t get_rtos_timestamp_ticks(void) {
    return rt_tick_get();
}

// 获取系统运行时间（微秒）
int64_t get_system_uptime_us(void) {
    int64_t uptime_us = (rt_tick_get() * 1000) + (get_gptimer_current_us() % 1000);
    return uptime_us;
}

/* ==================== 时钟同步功能  ==================== */

// TPSN时间偏移计算（完整实现）
int64_t calculate_time_offset(int64_t t1, int64_t t2, int64_t t3, int64_t t4) {
    // 验证时间戳的合理性
    if (t1 == 0 || t2 == 0 || t3 == 0 || t4 == 0 ) {
        ESP_LOGE(TAG, "TPSN无效时间戳 T1=%lld T2=%lld T3=%lld T4=%lld",t1,t2,t3,t4);
        return 0;
    }
    
    int64_t forward_delay = t2 - t1;  // T2 - T1
    int64_t reverse_delay = t4 - t3;  // T4 - T3
    
    // 计算传播延迟
    int64_t propagation_delay = (forward_delay + reverse_delay) / 2;
    
    // TPSN公式: offset = [(T2 - T1) - (T4 - T3)] / 2
    int64_t offset = (forward_delay - reverse_delay) / 2;
    
    // 计算往返时间
    int64_t round_trip_time = forward_delay + reverse_delay;
    
    ESP_LOGI(TAG, "=== TPSN时间偏移计算 ===");
    ESP_LOGI(TAG, "T1(发送请求) = %lld us", t1);
    ESP_LOGI(TAG, "T2(接收请求) = %lld us", t2);
    ESP_LOGI(TAG, "T3(发送响应) = %lld us", t3);
    ESP_LOGI(TAG, "T4(接收响应) = %lld us", t4);
    ESP_LOGI(TAG, "前向延迟 = %lld us", forward_delay);
    ESP_LOGI(TAG, "反向延迟 = %lld us", reverse_delay);
    ESP_LOGI(TAG, "传播延迟 = %lld us", propagation_delay);
    ESP_LOGI(TAG, "往返时间 = %lld us", round_trip_time);
    ESP_LOGI(TAG, "计算偏移 = %lld us", offset);
    
    return offset;
}


/* ==================== 时间戳演示功能 ==================== */

// 时间戳演示初始化
void timestamp_demo_init(void) {
    // 创建时钟互斥锁
    clock_mutex = rt_mutex_create("clock_mutex", RT_IPC_FLAG_FIFO);
    if (clock_mutex == RT_NULL) {
        ESP_LOGE(TAG, "时钟互斥锁创建失败");
        return;
    }
    
    // 初始化高精度定时器
    high_precision_timer_init();
    
    ESP_LOGI(TAG, "高精度时间戳模块初始化完成");
}

