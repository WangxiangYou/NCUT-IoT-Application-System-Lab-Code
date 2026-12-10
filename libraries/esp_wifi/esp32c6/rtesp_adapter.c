/*
 * SPDX-FileCopyrightText: 2015-2022 Espressif Systems (Shanghai) CO LTD
 * SPDX-License-Identifier: Apache-2.0
 */

#include <rtthread.h>
#include <rthw.h>
#include <stddef.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
#include "riscv/interrupt.h"
// #include "riscv/riscv_interrupts.h"
#include "esp_types.h"
#include "esp_random.h"
#include "esp_mac.h"
#include "esp_intr_alloc.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_private/wifi_os_adapter.h"
#include "esp_private/wifi.h"
#include "esp_phy_init.h"

/* 第102轮修复（栈溢出根因）：固件请求的 task 栈按 FreeRTOS 习惯偏小（wifi=3584B），
   而 RT-Thread 移植下 OSI wrapper 大量 rt_kprintf + ROM newlib printf 调用链更深。
   第104轮修正：wifi 栈 8192B 足够（ppTask 事件分发深度有限；崩溃1 实为 sys_evt 栈问题），
   避免挤压堆（堆 90KB 时固件 buffers + 大栈会 NO_MEM）。 */
#ifndef WIFI_TASK_STACK_SIZE
#define WIFI_TASK_STACK_SIZE  8192
#endif
/* sys_evt（esp_event loop）等其余 task 栈同样偏小，统一保底 8192（见下方钩子） */
#ifndef ESP_OSI_TASK_STACK_MIN
#define ESP_OSI_TASK_STACK_MIN  8192
#endif
// #include "soc/rtc_cntl_reg.h"
#include "soc/rtc.h"
#include "soc/plic_reg.h"
#include "soc/system_reg.h"
#include "phy_init_data.h"
#include "esp_private/periph_ctrl.h"
#include "esp_private/esp_modem_clock.h"
#include "esp_private/esp_clk.h"
#include "nvs.h"
#include "os.h"
#include "esp_smartconfig.h"
// #include "esp_coexist_internal.h"
// #include "esp_coexist_adapter.h"
#include "esp32c6/rom/ets_sys.h"

/* ====== 适配 C6: 补齐缺失的系统级函数 ====== */
/* 1. 随机数函数 */
uint32_t esp_random(void)
{
    return (uint32_t)rand();
}

void esp_fill_random(void *buf, size_t len)
{
    uint8_t *p = (uint8_t *)buf;
    for (size_t i = 0; i < len; i++) {
        p[i] = (uint8_t)(rand() & 0xFF);
    }
}

/* 2. mbedTLS 内存清零
void mbedtls_platform_zeroize(void *buf, size_t len)
{
    volatile unsigned char *p = (volatile unsigned char *)buf;
    while (len--) {
        *p++ = 0;
    }
}
*/
/* 3. 补齐被废弃的 Coex (共存) 存根函数，骗过链接器 */
int esp_coex_common_env_is_chip_wrapper(void)
{
    return 1;
}

void *esp_coex_common_semphr_create_wrapper(uint32_t max, uint32_t init)
{
    return rt_sem_create("coex", init, RT_IPC_FLAG_FIFO);
}

void esp_coex_common_semphr_delete_wrapper(void *semphr)
{
    rt_sem_delete((rt_sem_t)semphr);
}

int esp_coex_common_semphr_take_wrapper(void *semphr, uint32_t block_time_tick)
{
    return rt_sem_take((rt_sem_t)semphr, block_time_tick);
}

int esp_coex_common_semphr_give_wrapper(void *semphr)
{
    return rt_sem_release((rt_sem_t)semphr);
}

void esp_coex_common_int_disable_wrapper(void *wifi_int_mux)
{
    rt_hw_interrupt_disable();
}

void esp_coex_common_int_restore_wrapper(void *wifi_int_mux, uint32_t tmp)
{
    rt_hw_interrupt_enable((rt_base_t)tmp);
}

int esp_coex_common_task_yield_from_isr_wrapper(void)
{
    rt_thread_yield();
    return 0;
}

void esp_coex_common_timer_disarm_wrapper(void *timer) {}
void esp_coex_common_timer_done_wrapper(void *timer) {}
void esp_coex_common_timer_setfn_wrapper(void *ptimer, void *pfunction, void *parg) {}
void esp_coex_common_timer_arm_us_wrapper(void *ptimer, uint32_t us, bool repeat) {}
uint32_t esp_coex_common_clk_slowclk_cal_get_wrapper(void) { return 0; }
void *esp_coex_common_malloc_internal_wrapper(size_t size) { return rt_malloc(size); }
/* ========================================== */


extern void esp_wifi_rtthread_rx_cb(void *buffer, uint16_t len, void *eb);

#define TAG "esp_adapter_rtthread"
#define MHZ (1000000)

#ifdef WIFI_OSI_DEBUG
#undef WIFI_OSI_DEBUG
#endif
#define WIFI_OSI_LOG(...) do { } while (0)

static volatile rt_uint32_t wifi_osi_trace_enabled;
static volatile rt_uint32_t wifi_osi_trace_count;
static volatile int32_t wifi_osi_last_event_post_id = -1;
static volatile int32_t wifi_osi_last_event_post_ret;
static volatile uint32_t wifi_osi_event_post_count;
static volatile uint32_t wifi_osi_queue_send_count;
static volatile uint32_t wifi_osi_queue_recv_count;
static volatile uint32_t wifi_osi_queue_send_fail_count;
static volatile uint32_t wifi_osi_queue_recv_fail_count;
static volatile uint32_t wifi_osi_last_queue_waiting;
static volatile uint32_t wifi_osi_task_delay_count;
static volatile uint32_t wifi_osi_last_task_delay_tick;
static volatile uint32_t wifi_osi_timer_arm_count;
static volatile uint32_t wifi_osi_timer_arm_us_count;
static volatile uint32_t wifi_osi_last_timer_ms;
static volatile uint32_t wifi_osi_last_timer_us;
static volatile uint32_t wifi_osi_last_timer_repeat;

void wifi_osi_trace_begin(void)
{
    wifi_osi_trace_count = 0;
    wifi_osi_trace_enabled = 0;
}

void wifi_osi_trace_end(void)
{
    wifi_osi_trace_enabled = 0;
}

static void wifi_osi_trace(const char *tag, void *obj, int a, int b)
{
    (void)tag;
    (void)obj;
    (void)a;
    (void)b;
}

void wifi_osi_event_post_snapshot(int32_t *event_id, uint32_t *count, int32_t *ret)
{
    if (event_id) {
        *event_id = wifi_osi_last_event_post_id;
    }
    if (count) {
        *count = wifi_osi_event_post_count;
    }
    if (ret) {
        *ret = wifi_osi_last_event_post_ret;
    }
}

void wifi_osi_runtime_snapshot(uint32_t *q_send, uint32_t *q_recv,
                               uint32_t *q_send_fail, uint32_t *q_recv_fail,
                               uint32_t *q_waiting,
                               uint32_t *task_delay, uint32_t *last_delay,
                               uint32_t *timer_ms, uint32_t *timer_us,
                               uint32_t *last_timer_ms, uint32_t *last_timer_us,
                               uint32_t *last_timer_repeat)
{
    if (q_send) *q_send = wifi_osi_queue_send_count;
    if (q_recv) *q_recv = wifi_osi_queue_recv_count;
    if (q_send_fail) *q_send_fail = wifi_osi_queue_send_fail_count;
    if (q_recv_fail) *q_recv_fail = wifi_osi_queue_recv_fail_count;
    if (q_waiting) *q_waiting = wifi_osi_last_queue_waiting;
    if (task_delay) *task_delay = wifi_osi_task_delay_count;
    if (last_delay) *last_delay = wifi_osi_last_task_delay_tick;
    if (timer_ms) *timer_ms = wifi_osi_timer_arm_count;
    if (timer_us) *timer_us = wifi_osi_timer_arm_us_count;
    if (last_timer_ms) *last_timer_ms = wifi_osi_last_timer_ms;
    if (last_timer_us) *last_timer_us = wifi_osi_last_timer_us;
    if (last_timer_repeat) *last_timer_repeat = wifi_osi_last_timer_repeat;
}

static bool env_is_chip_wrapper(void)
{
    return true;
}


IRAM_ATTR void *wifi_malloc(size_t size)
{
    return rt_malloc(size);
}

IRAM_ATTR void *wifi_realloc(void *ptr, size_t size)
{
    return rt_realloc(ptr, size);
}

IRAM_ATTR void *wifi_calloc(size_t n, size_t size)
{
    return rt_calloc(n, size);
}

static void IRAM_ATTR wifi_free(void *ptr)
{
    rt_free(ptr);
}

static void *IRAM_ATTR wifi_zalloc_wrapper(size_t size)
{
    return wifi_calloc(1, size);
}

static void *IRAM_ATTR malloc_internal_wrapper(size_t size)
{
    /* 第133轮修复（0 AP 终极根因）：固件 malloc 系列统一走 rt_malloc。
       heap_caps 注册区（0x4083d610-0x4087c610，soc_memory_regions）与 RT-Thread
       .heap 段（0x4083d610-0x4086b610）完全重叠——两套堆用同一块 DRAM，
       固件 RX 缓冲/描述符（heap_caps_malloc）被 RT-Thread 分配（rt_malloc）覆盖
       → 帧数据损坏（fbuf 随机/DEADBEEF）→ 解析失败 → 0 AP。
       统一到 rt_malloc：固件所有分配与驱动/OS 同堆，无重叠。 */
    return rt_malloc(size);
}

static void *IRAM_ATTR realloc_internal_wrapper(void *ptr, size_t size)
{
    return rt_realloc(ptr, size);
}

static void *IRAM_ATTR calloc_internal_wrapper(size_t n, size_t size)
{
    return rt_calloc(n, size);
}

static void *IRAM_ATTR zalloc_internal_wrapper(size_t size)
{
    return rt_calloc(1, size);
}

typedef struct {
    struct rt_mutex mutex;
} rtthread_mutex_t;

static void *mutex_create_wrapper(void)
{
    rtthread_mutex_t *mux = rt_malloc(sizeof(rtthread_mutex_t));
    if (!mux) return NULL;
    rt_mutex_init(&mux->mutex, "wifi_mtx", RT_IPC_FLAG_PRIO);
    return mux;
}

static void *recursive_mutex_create_wrapper(void)
{
    return mutex_create_wrapper();
}

static void mutex_delete_wrapper(void *mutex)
{
    if (!mutex) return;
    rtthread_mutex_t *mux = (rtthread_mutex_t *)mutex;
    rt_mutex_detach(&mux->mutex);
    rt_free(mutex);
}

static int32_t IRAM_ATTR mutex_lock_wrapper(void *mutex)
{
    if (!mutex) return -1;
    rtthread_mutex_t *mux = (rtthread_mutex_t *)mutex;
    if (rt_interrupt_get_nest() > 0) return -1;
    return rt_mutex_take(&mux->mutex, RT_WAITING_FOREVER) == RT_EOK ? 0 : -1;
}

static int32_t IRAM_ATTR mutex_unlock_wrapper(void *mutex)
{
    if (!mutex) return -1;
    rtthread_mutex_t *mux = (rtthread_mutex_t *)mutex;
    if (rt_interrupt_get_nest() > 0) return -1;
    return rt_mutex_release(&mux->mutex) == RT_EOK ? 0 : -1;
}

typedef struct {
    struct rt_semaphore sem;
} rtthread_sem_t;

static void *semphr_create_wrapper(uint32_t max, uint32_t init)
{
    rtthread_sem_t *sem = rt_malloc(sizeof(rtthread_sem_t));
    if (!sem) return NULL;
    rt_sem_init(&sem->sem, "wifi_sem", init, RT_IPC_FLAG_PRIO);
    WIFI_OSI_LOG("[WIFI_OSI] sem_create max=%u init=%u sem=%p\n", max, init, sem);
    return sem;
}

static void semphr_delete_wrapper(void *semphr)
{
    if (!semphr) return;
    rtthread_sem_t *sem = (rtthread_sem_t *)semphr;
    rt_sem_detach(&sem->sem);
    rt_free(sem);
}

static int32_t semphr_take_wrapper(void *semphr, uint32_t block_time_tick)
{
    if (!semphr) return -1;
    rtthread_sem_t *sem = (rtthread_sem_t *)semphr;
    rt_tick_t tick = (block_time_tick == OSI_FUNCS_TIME_BLOCKING) ?
                     RT_WAITING_FOREVER : block_time_tick;
    wifi_osi_trace("sem_take>", semphr, (int)block_time_tick, sem->sem.value);
    if (tick == RT_WAITING_FOREVER) {
        WIFI_OSI_LOG("[WIFI_OSI] sem_take wait sem=%p thread=%s\n",
                   semphr, rt_thread_self() ? rt_thread_self()->parent.name : "(null)");
    }
    rt_err_t ret = rt_sem_take(&sem->sem, tick);
    wifi_osi_trace("sem_take<", semphr, (int)ret, sem->sem.value);
    if (block_time_tick == OSI_FUNCS_TIME_BLOCKING) {
        WIFI_OSI_LOG("[OSI] sem_take_block sem=%p ret=%d value=%u thr=%s\r\n",
                   semphr, ret, sem->sem.value,
                   rt_thread_self() ? rt_thread_self()->parent.name : "(null)");
    }
    return (ret == RT_EOK) ? 1 : 0;
}

static int32_t semphr_give_wrapper(void *semphr)
{
    if (!semphr) return -1;
    rtthread_sem_t *sem = (rtthread_sem_t *)semphr;
    wifi_osi_trace("sem_give>", semphr, 0, sem->sem.value);
    rt_err_t ret = rt_sem_release(&sem->sem);
    wifi_osi_trace("sem_give<", semphr, (int)ret, sem->sem.value);
    if (rt_interrupt_get_nest() == 0) {
        WIFI_OSI_LOG("[OSI] sem_give sem=%p value=%u thr=%s\r\n",
                   semphr, sem->sem.value,
                   rt_thread_self() ? rt_thread_self()->parent.name : "(null)");
    }
    return (ret == RT_EOK) ? 1 : 0;
}

static int32_t IRAM_ATTR semphr_take_from_isr_wrapper(void *semphr, void *hptw)
{
    wifi_osi_trace("sem_take_isr", semphr, 0, rt_interrupt_get_nest());
    return semphr_take_wrapper(semphr, 0);
}

static int32_t IRAM_ATTR semphr_give_from_isr_wrapper(void *semphr, void *hptw)
{
    wifi_osi_trace("sem_give_isr", semphr, 0, rt_interrupt_get_nest());
    return semphr_give_wrapper(semphr);
}

typedef struct wifi_thread_sem_node {
    struct rt_thread *thread;
    rtthread_sem_t sem;
    struct wifi_thread_sem_node *next;
} wifi_thread_sem_node_t;

static wifi_thread_sem_node_t *wifi_thread_sem_list;

static void *wifi_thread_semphr_get_wrapper(void)
{
    struct rt_thread *thread = rt_thread_self();
    wifi_thread_sem_node_t *node;
    wifi_thread_sem_node_t *new_node;
    rt_base_t level;

    if (!thread) {
        return RT_NULL;
    }

    level = rt_hw_interrupt_disable();
    for (node = wifi_thread_sem_list; node; node = node->next) {
        if (node->thread == thread) {
            rt_hw_interrupt_enable(level);
            WIFI_OSI_LOG("[WIFI_OSI] thread_sem_get thread=%p name=%s sem=%p\n",
                         thread, thread->parent.name, &node->sem);
            wifi_osi_trace("thread_sem", &node->sem, 0, 0);
            return &node->sem;
        }
    }
    rt_hw_interrupt_enable(level);

    new_node = rt_malloc(sizeof(*new_node));
    if (!new_node) {
        return RT_NULL;
    }

    new_node->thread = thread;
    rt_sem_init(&new_node->sem.sem, "wifisem", 0, RT_IPC_FLAG_PRIO);

    level = rt_hw_interrupt_disable();
    for (node = wifi_thread_sem_list; node; node = node->next) {
        if (node->thread == thread) {
            rt_hw_interrupt_enable(level);
            rt_sem_detach(&new_node->sem.sem);
            rt_free(new_node);
            return &node->sem;
        }
    }

    new_node->next = wifi_thread_sem_list;
    wifi_thread_sem_list = new_node;
    rt_hw_interrupt_enable(level);

    WIFI_OSI_LOG("[WIFI_OSI] thread_sem_create thread=%p name=%s sem=%p\n",
                 thread, thread->parent.name, &new_node->sem);
    wifi_osi_trace("thread_sem_new", &new_node->sem, 0, 0);
    return &new_node->sem;
}
typedef struct {
    void *self;
    uint32_t magic;
    uint32_t item_size;
    uint32_t queue_len;
    uint32_t head;
    uint32_t tail;
    uint32_t count;
    struct rt_semaphore items;
    struct rt_semaphore spaces;
    uint8_t *buffer;
} rtthread_queue_t;

#define RTTHREAD_WIFI_QUEUE_MAGIC 0x51574946U

static bool queue_is_valid(void *queue)
{
    rtthread_queue_t *q = (rtthread_queue_t *)queue;

    if (q == RT_NULL) {
        return false;
    }

    /* ESP32-C6 SRAM 数据区为 0x40800000--0x4087FFFF，本 BSP 的 rt_heap 位于该区间
       （rt_malloc 句柄实测 0x4083xxxx）。
       原检查 [0x3fc00000,0x40000000) 是 ESP32-C3 移植遗留，C6 下会拒绝所有堆句柄，
       导致 ppTask 主循环 xQueueReceive(xphyQueue) 立即失败并高优先级空转饿死系统。 */
    if ((rt_ubase_t)q < 0x40800000 || (rt_ubase_t)q >= 0x40880000) {
        return false;
    }

    return q->self == q && q->magic == RTTHREAD_WIFI_QUEUE_MAGIC;
}

static void *queue_create_wrapper(uint32_t queue_len, uint32_t item_size)
{
    rtthread_queue_t *q = rt_malloc(sizeof(rtthread_queue_t));
    if (!q) return NULL;
    
    q->self = q;
    q->magic = RTTHREAD_WIFI_QUEUE_MAGIC;
    q->item_size = item_size;
    q->queue_len = queue_len;
    q->head = 0;
    q->tail = 0;
    q->count = 0;
    q->buffer = rt_malloc(queue_len * item_size);
    if (!q->buffer) {
        rt_free(q);
        return NULL;
    }

    rt_sem_init(&q->items, "wq_item", 0, RT_IPC_FLAG_FIFO);
    rt_sem_init(&q->spaces, "wq_spc", queue_len, RT_IPC_FLAG_FIFO);
    WIFI_OSI_LOG("[WIFI_OSI] queue_create len=%u item=%u q=%p pool=%p\n",
               queue_len, item_size, q, q->buffer);
    return q;
}


static void queue_delete_wrapper(void *queue)
{
    if (!queue) return;
    if (!queue_is_valid(queue)) {
        WIFI_OSI_LOG("[WIFI_OSI] queue_delete invalid q=%p\n", queue);
        return;
    }
    rtthread_queue_t *q = (rtthread_queue_t *)queue;
    q->self = RT_NULL;
    q->magic = 0;
    rt_sem_detach(&q->items);
    rt_sem_detach(&q->spaces);
    rt_free(q->buffer);
    rt_free(q);
}

static int32_t queue_send_common(void *queue, void *item, uint32_t block_time_tick, rt_bool_t to_front)
{
    if (!queue_is_valid(queue)) {
        WIFI_OSI_LOG("[WIFI_OSI] queue_send invalid q=%p item=%p tick=%u\n",
                   queue, item, block_time_tick);
        return 0;
    }
    rtthread_queue_t *q = (rtthread_queue_t *)queue;
    rt_tick_t tick = (block_time_tick == OSI_FUNCS_TIME_BLOCKING) ?
                     RT_WAITING_FOREVER : block_time_tick;
    rt_base_t level;

    wifi_osi_trace(to_front ? "q_front>" : "q_send>", queue, (int)block_time_tick, q->count);
    if (rt_interrupt_get_nest() > 0) {
        level = rt_hw_interrupt_disable();
        if (q->count >= q->queue_len) {
            rt_hw_interrupt_enable(level);
            wifi_osi_trace("q_isr_full", queue, 0, q->count);
            wifi_osi_queue_send_fail_count++;
            return 0;
        }

        if (to_front) {
            q->head = (q->head + q->queue_len - 1) % q->queue_len;
            rt_memcpy(q->buffer + q->head * q->item_size, item, q->item_size);
        } else {
            rt_memcpy(q->buffer + q->tail * q->item_size, item, q->item_size);
            q->tail = (q->tail + 1) % q->queue_len;
        }
        q->count++;
        rt_hw_interrupt_enable(level);
        rt_sem_release(&q->items);
        wifi_osi_trace(to_front ? "q_front<" : "q_send<", queue, 1, q->count);
        wifi_osi_queue_send_count++;
        wifi_osi_last_queue_waiting = q->count;
        return 1;
    }

    if (rt_sem_take(&q->spaces, tick) != RT_EOK) {
        wifi_osi_trace("q_space_timeout", queue, 0, q->count);
        wifi_osi_queue_send_fail_count++;
        return 0;
    }

    level = rt_hw_interrupt_disable();
    if (to_front) {
        q->head = (q->head + q->queue_len - 1) % q->queue_len;
        rt_memcpy(q->buffer + q->head * q->item_size, item, q->item_size);
    } else {
        rt_memcpy(q->buffer + q->tail * q->item_size, item, q->item_size);
        q->tail = (q->tail + 1) % q->queue_len;
    }
    q->count++;
    rt_hw_interrupt_enable(level);
    rt_sem_release(&q->items);
    wifi_osi_trace(to_front ? "q_front<" : "q_send<", queue, 1, q->count);
    wifi_osi_queue_send_count++;
    wifi_osi_last_queue_waiting = q->count;

    WIFI_OSI_LOG("[WIFI_OSI] queue_send q=%p item=%p tick=%u ret=%d entry=%u thread=%s\n",
               queue, item, block_time_tick, RT_EOK, q->count,
               rt_thread_self() ? rt_thread_self()->parent.name : "(null)");
    return 1;
}

static int32_t queue_send_wrapper(void *queue, void *item, uint32_t block_time_tick)
{
    return queue_send_common(queue, item, block_time_tick, RT_FALSE);
}

static int32_t IRAM_ATTR queue_send_from_isr_wrapper(void *queue, void *item, void *hptw)
{
    if (hptw) {
        *(int *)hptw = 0;
    }

    wifi_osi_trace("q_send_isr", queue, 0, rt_interrupt_get_nest());
    return queue_send_common(queue, item, 0, RT_FALSE);
}

static int32_t queue_send_to_back_wrapper(void *queue, void *item, uint32_t block_time_tick)
{
    return queue_send_common(queue, item, block_time_tick, RT_FALSE);
}

static int32_t queue_send_to_front_wrapper(void *queue, void *item, uint32_t block_time_tick)
{
    return queue_send_common(queue, item, block_time_tick, RT_TRUE);
}

static int32_t queue_recv_wrapper(void *queue, void *item, uint32_t block_time_tick)
{
    if (!queue_is_valid(queue)) {
        WIFI_OSI_LOG("[WIFI_OSI] queue_recv invalid q=%p item=%p tick=%u\n",
                   queue, item, block_time_tick);
        return 0;
    }

    if (rt_interrupt_get_nest() > 0) {
        wifi_osi_queue_recv_fail_count++;
        return 0;
    }

    rtthread_queue_t *q = (rtthread_queue_t *)queue;
    rt_tick_t tick = (block_time_tick == OSI_FUNCS_TIME_BLOCKING) ? 
                     RT_WAITING_FOREVER : block_time_tick;
    wifi_osi_trace("q_recv>", queue, (int)block_time_tick, q->count);
    if (tick == RT_WAITING_FOREVER) {
        WIFI_OSI_LOG("[OSI] queue_recv_block q=%p entry=%u thr=%s\r\n",
                   queue, q->count,
                   rt_thread_self() ? rt_thread_self()->parent.name : "(null)");
    }
    rt_err_t ret = rt_sem_take(&q->items, tick);
    if (ret == RT_EOK) {
        rt_base_t level = rt_hw_interrupt_disable();
        rt_memcpy(item, q->buffer + q->head * q->item_size, q->item_size);
        q->head = (q->head + 1) % q->queue_len;
        q->count--;
        rt_hw_interrupt_enable(level);
        rt_sem_release(&q->spaces);
        wifi_osi_queue_recv_count++;
        wifi_osi_last_queue_waiting = q->count;
    } else {
        wifi_osi_queue_recv_fail_count++;
    }
    wifi_osi_trace("q_recv<", queue, (int)ret, q->count);

    if (tick == RT_WAITING_FOREVER || ret != RT_EOK) {
        WIFI_OSI_LOG("[WIFI_OSI] queue_recv done q=%p ret=%d entry=%u\n",
                   queue, ret, q->count);
    }
    return (ret == RT_EOK) ? 1 : 0;
}

static uint32_t queue_msg_waiting_wrapper(void *queue)
{
    if (!queue_is_valid(queue)) {
        WIFI_OSI_LOG("[WIFI_OSI] queue_waiting invalid q=%p\n", queue);
        return 0;
    }
    rtthread_queue_t *q = (rtthread_queue_t *)queue;
    wifi_osi_last_queue_waiting = q->count;
    return q->count;
}

static void *wifi_create_queue_wrapper(int queue_len, int item_size)
{
    wifi_static_queue_t *queue;

    if (queue_len <= 0 || item_size <= 0) {
        return RT_NULL;
    }

    queue = wifi_calloc(1, sizeof(*queue));
    if (!queue) {
        return RT_NULL;
    }

    queue->handle = queue_create_wrapper((uint32_t)queue_len, (uint32_t)item_size);
    if (!queue->handle) {
        wifi_free(queue);
        return RT_NULL;
    }

    return queue;
}

static void wifi_delete_queue_wrapper(void *queue)
{
    wifi_static_queue_t *wifi_queue = (wifi_static_queue_t *)queue;

    if (!wifi_queue) {
        return;
    }

    queue_delete_wrapper(wifi_queue->handle);
    wifi_free(wifi_queue);
}

typedef struct {
    struct rt_event event;
} rtthread_event_group_t;

static void *event_group_create_wrapper(void)
{
    rtthread_event_group_t *ev = rt_malloc(sizeof(rtthread_event_group_t));
    if (!ev) return NULL;
    rt_event_init(&ev->event, "wifi_ev", RT_IPC_FLAG_PRIO);
    WIFI_OSI_LOG("[WIFI_OSI] event_create ev=%p\n", ev);
    return ev;
}

static void event_group_delete_wrapper(void *event)
{
    if (!event) return;
    rtthread_event_group_t *ev = (rtthread_event_group_t *)event;
    rt_event_detach(&ev->event);
    rt_free(ev);
}

static uint32_t event_group_set_bits_wrapper(void *event, uint32_t bits)
{
    if (!event) return 0;
    rtthread_event_group_t *ev = (rtthread_event_group_t *)event;
    wifi_osi_trace("evt_set>", event, (int)bits, (int)ev->event.set);
    rt_event_send(&ev->event, bits);
    wifi_osi_trace("evt_set<", event, (int)bits, (int)ev->event.set);
    WIFI_OSI_LOG("[WIFI_OSI] event_set ev=%p bits=0x%x set=0x%x thread=%s\n",
               event, bits, ev->event.set,
               rt_thread_self() ? rt_thread_self()->parent.name : "(null)");
    return ev->event.set;
}

static uint32_t event_group_clear_bits_wrapper(void *event, uint32_t bits)
{
    if (!event) return 0;
    rtthread_event_group_t *ev = (rtthread_event_group_t *)event;
    rt_uint32_t recved;
    rt_event_recv(&ev->event, bits, RT_EVENT_FLAG_CLEAR | RT_EVENT_FLAG_OR, 0, &recved);
    return ev->event.set;
}

static uint32_t event_group_wait_bits_wrapper(void *event, uint32_t bits_to_wait_for, 
                                              int clear_on_exit, int wait_for_all_bits, 
                                              uint32_t block_time_tick)
{
    if (!event) return 0;
    rtthread_event_group_t *ev = (rtthread_event_group_t *)event;
    rt_tick_t tick = (block_time_tick == OSI_FUNCS_TIME_BLOCKING) ?
                     RT_WAITING_FOREVER : block_time_tick;
    rt_uint8_t option = wait_for_all_bits ? RT_EVENT_FLAG_AND : RT_EVENT_FLAG_OR;
    if (clear_on_exit) option |= RT_EVENT_FLAG_CLEAR;
    
    rt_uint32_t recved;
    wifi_osi_trace("evt_wait>", event, (int)bits_to_wait_for, (int)ev->event.set);
    if (tick == RT_WAITING_FOREVER) {
        WIFI_OSI_LOG("[OSI] event_wait_block ev=%p bits=0x%x set=0x%x thr=%s\r\n",
                   event, bits_to_wait_for, ev->event.set,
                   rt_thread_self() ? rt_thread_self()->parent.name : "(null)");
    }
    rt_err_t ret = rt_event_recv(&ev->event, bits_to_wait_for, option, tick, &recved);
    wifi_osi_trace("evt_wait<", event, (int)ret, (int)recved);
    if (tick == RT_WAITING_FOREVER || ret != RT_EOK) {
        WIFI_OSI_LOG("[WIFI_OSI] event_wait done ev=%p ret=%d recved=0x%x set=0x%x\n",
                   event, ret, recved, ev->event.set);
    }
    return (ret == RT_EOK) ? recved : 0;
}

typedef struct {
    void (*task_func)(void *);
    void *param;
} wifi_task_ctx_t;

static void wifi_thread_entry(void *parameter)
{
    wifi_task_ctx_t *ctx = (wifi_task_ctx_t *)parameter;
    void (*func)(void *) = ctx->task_func;
    void *param = ctx->param;
    WIFI_OSI_LOG("[WIFI_OSI] thread_entry ctx=%p func=%p param=%p\n", ctx, func, param);
    WIFI_OSI_LOG("[OSI] thread_entry func=%p\r\n", func);
    rt_free(ctx);
    func(param);
    WIFI_OSI_LOG("[OSI] thread_entry RETURNED func=%p\r\n", func);
}

static int32_t task_create_pinned_to_core_wrapper(void *task_func, const char *name, 
                                                   uint32_t stack_depth, void *param, 
                                                   uint32_t prio, void *task_handle, 
                                                   uint32_t core_id)
{
    WIFI_OSI_LOG("[WIFI_OSI] task_create func=%p name=%s stack=%u param=%p prio=%u handle=%p core=%u\n",
               task_func, name ? name : "(null)", stack_depth, param, prio, task_handle, core_id);
    WIFI_OSI_LOG("[OSI] task_create func=%p name='%s' stack=%u\r\n", task_func, name ? name : "(null)", stack_depth);

    wifi_task_ctx_t *ctx = rt_malloc(sizeof(wifi_task_ctx_t));
    if (!ctx) return -1;
    ctx->task_func = task_func;
    ctx->param = param;

#ifdef WIFI_TASK_STACK_SIZE
    if (name && rt_strncmp(name, "wifi", 4) == 0 && stack_depth < WIFI_TASK_STACK_SIZE) {
        stack_depth = WIFI_TASK_STACK_SIZE;
    }
#endif
    /* 第102轮修复：所有 task 栈保底 8192B（sys_evt 2304B/wifi 3584B 均不足，
       SCAN_DONE→scan_stop 深度调用链+打印溢出 → MEPC=0x80）。 */
    if (stack_depth < ESP_OSI_TASK_STACK_MIN) {
        stack_depth = ESP_OSI_TASK_STACK_MIN;
    }
    
    /* 第118轮修复（0 AP 候选根因——任务优先级颠倒）：
       旧映射把 FreeRTOS prio≥20 的任务全压到 RT prio 4（wifi 29/esp_timer 25 同档），
       且 esp_timer 线程硬编码 RT prio 25（esp_timer.c）→ wifi(4) 远高于 esp_timer(25)。
       官方 FreeRTOS 是 esp_timer(25) > wifi(23)——esp_timer 回调（固件扫描 dwell 定时器）
       优先执行。我们完全颠倒 → esp_timer 回调被 wifi task 抢占/饿死 → 扫描 dwell 计时失效
       → 快速跳过信道 → 0 AP。
       新映射：线性保持 FreeRTOS 相对顺序（rt_prio = 30 - min(prio,30)），
       且封顶到 6——确保任何固件任务优先级不高于 esp_timer 线程（RT prio 5，见 esp_timer.c）。 */
    rt_uint8_t rt_prio = 30 - ((prio < 30) ? prio : 30);
    if (rt_prio < 6) rt_prio = 6;   /* 低于 esp_timer(5)：esp_timer 回调必须优先于所有固件任务 */
    
    struct rt_thread *thread = rt_malloc(sizeof(struct rt_thread));
    void *stack = rt_malloc(stack_depth);
    if (!thread || !stack) {
        rt_free(ctx);
        rt_free(thread);
        rt_free(stack);
        return -1;
    }
    
    rt_err_t ret = rt_thread_init(thread, (char *)name, wifi_thread_entry, ctx, 
                                   stack, stack_depth, rt_prio, 10);
    if (ret != RT_EOK) {
        rt_free(stack);
        rt_free(thread);
        rt_free(ctx);
        return -1;
    }
    
    rt_thread_startup(thread);
    if (task_handle) *(void **)task_handle = thread;
    return 1;
}

static int32_t task_create_wrapper(void *task_func, const char *name, 
                                   uint32_t stack_depth, void *param, 
                                   uint32_t prio, void *task_handle)
{
    return task_create_pinned_to_core_wrapper(task_func, name, stack_depth, 
                                              param, prio, task_handle, 0);
}

static void task_delete_wrapper(void *task_handle)
{
    (void)task_handle;
}

static void task_delay_wrapper(uint32_t tick)
{
    wifi_osi_task_delay_count++;
    wifi_osi_last_task_delay_tick = tick;
    rt_thread_delay(tick);
}

static int32_t task_ms_to_tick_wrapper(uint32_t ms)
{
    return rt_tick_from_millisecond(ms);
}

static int32_t task_get_max_priority_wrapper(void)
{
    return RT_THREAD_PRIORITY_MAX - 1;
}

static void *task_get_current_task_wrapper(void)
{
    return (void *)rt_thread_self();
}

typedef struct {
    rt_base_t reserved;
} rtthread_spinlock_t;

static void *spin_lock_create_wrapper(void)
{
    rtthread_spinlock_t *lock = rt_malloc(sizeof(rtthread_spinlock_t));
    if (!lock) return NULL;
    lock->reserved = 0;
    return lock;
}

static uint32_t IRAM_ATTR wifi_int_disable_wrapper(void *wifi_int_mux)
{
    rt_base_t level = rt_hw_interrupt_disable();
    rtthread_spinlock_t *lock = (rtthread_spinlock_t *)wifi_int_mux;

    if (lock) {
        lock->reserved = level;
    }

    return (uint32_t)level;
}

static void IRAM_ATTR wifi_int_restore_wrapper(void *wifi_int_mux, uint32_t tmp)
{
    (void)wifi_int_mux;
    rt_hw_interrupt_enable((rt_base_t)tmp);
}

static void set_intr_wrapper(int32_t cpu_no, uint32_t intr_source, 
                             uint32_t intr_num, int32_t intr_prio)
{
    /* 第47轮：去掉 s_once，打印固件每次中断注册，确认固件注册了多少条中断线 */
    WIFI_OSI_LOG("[WIFI_IRQ] set_intr src=%u line=%u prio=%d\r\n",
               (unsigned)intr_source, (unsigned)intr_num, (int)intr_prio);
    intr_matrix_route(intr_source, intr_num);
    /* 第47轮：esprv_intc_int_set_priority/set_type 解析到 ROM(0x40000718/0x40000728)。
       不依赖 ROM 函数，直接写 PLIC 寄存器（PLIC_MXINT_PRI_REG=0x20001010+4n, TYPE=0x20001004）。 */
    REG_WRITE(PLIC_MXINT_PRI_REG(intr_num), (uint32_t)intr_prio & 0xF);
    REG_WRITE(PLIC_MXINT_TYPE_REG, REG_READ(PLIC_MXINT_TYPE_REG) & ~(1u << intr_num)); /* level */
}

static void clear_intr_wrapper(uint32_t intr_source, uint32_t intr_num)
{
}

static void set_isr_wrapper(int32_t n, void *f, void *arg)
{
    WIFI_OSI_LOG("[WIFI_IRQ] set_isr line=%d func=%p arg=%p\r\n", (int)n, f, arg);
    intr_handler_set(n, (intr_handler_t)f, arg);
}

static void enable_intr_wrapper(uint32_t intr_mask)
{
    /* 第82轮修复（根因）：官方 esprv_intc_int_enable(ROM 0x40000720) 同时做两件事——
       1) 写 PLIC_MXINT_ENABLE（PLIC 侧每线使能）；2) csrrs mie(0x304) 置 CPU 侧每线使能位。
       此前这里只写 PLIC 使能位，CPU 侧 mie bitN=0 → PLIC 已提交（eip=1）但 CPU 从不 trap
       （日志证据：mie=0x02000e04 无 bit1，而 line9/11 正常工作的 mie 位均为 1）。
       第82轮二分已证实 claim=0（PLIC 不提交）、eip 恒 1 无法自清、mie 缺 bit1。 */
    /* 第84轮：使能前清残留 MAC INT_ST(0x600a4c48)——扫描期间曾出现 0x4020(bit5/bit14)
       不在固件处理位集合内，若残留则 level 中断使能后立即风暴（实测 175 万次/轮）。 */
    uint32_t mac_st = REG_READ(0x600a4c48);
    if (mac_st) {
        REG_WRITE(0x600a4c4c, 0xffffffff);
        WIFI_OSI_LOG("[WIFI_IRQ] pre-clr MAC INT_ST=0x%08x before enable\r\n", (unsigned)mac_st);
    }
    uint32_t before = REG_READ(PLIC_MXINT_ENABLE_REG);
    REG_WRITE(PLIC_MXINT_ENABLE_REG, before | intr_mask);
    uint32_t mie_before = 0;
    __asm__ volatile("csrr %0, 0x304" : "=r"(mie_before));
    __asm__ volatile("csrrs zero, 0x304, %0" :: "r"(intr_mask));   /* 置 CPU mie 对应位 */
    uint32_t mie_after = 0;
    __asm__ volatile("csrr %0, 0x304" : "=r"(mie_after));
    uint32_t after = REG_READ(PLIC_MXINT_ENABLE_REG);
    WIFI_OSI_LOG("[WIFI_IRQ] ints_on mask=0x%08x plic_en 0x%08x->0x%08x mie 0x%08x->0x%08x\r\n",
               (unsigned)intr_mask, (unsigned)before, (unsigned)after,
               (unsigned)mie_before, (unsigned)mie_after);
}

static void disable_intr_wrapper(uint32_t intr_mask)
{
    /* 第82轮修复：与 enable 对称——同时清 PLIC 使能位 + CPU mie 对应位（csrrc）。 */
    uint32_t before = REG_READ(PLIC_MXINT_ENABLE_REG);
    REG_WRITE(PLIC_MXINT_ENABLE_REG, before & ~intr_mask);
    __asm__ volatile("csrrc zero, 0x304, %0" :: "r"(intr_mask));
    uint32_t after = REG_READ(PLIC_MXINT_ENABLE_REG);
    uint32_t mie_after = 0;
    __asm__ volatile("csrr %0, 0x304" : "=r"(mie_after));
    WIFI_OSI_LOG("[WIFI_IRQ] ints_off mask=0x%08x plic_en 0x%08x->0x%08x mie=0x%08x\r\n",
               (unsigned)intr_mask, (unsigned)before, (unsigned)after, (unsigned)mie_after);
}

static bool IRAM_ATTR is_from_isr_wrapper(void)
{
    return rt_interrupt_get_nest() > 0;
}

static void IRAM_ATTR task_yield_from_isr_wrapper(void)
{
    wifi_osi_trace("yield_isr", RT_NULL, 0, rt_interrupt_get_nest());
}

static int32_t esp_event_post_wrapper(const char* event_base, int32_t event_id, 
                                      void* event_data, size_t event_data_size, 
                                      uint32_t ticks_to_wait)
{
    rt_tick_t tick = (ticks_to_wait == OSI_FUNCS_TIME_BLOCKING) ?
                     RT_WAITING_FOREVER : ticks_to_wait;
    int32_t ret = (int32_t)esp_event_post(event_base, event_id, event_data, event_data_size, tick);

    (void)event_base;
    wifi_osi_last_event_post_id = event_id;
    wifi_osi_last_event_post_ret = ret;
    wifi_osi_event_post_count++;
    return ret;
}

static void timer_setfn_wrapper(void *ptimer, void *pfunction, void *parg)
{
    ets_timer_setfn(ptimer, pfunction, parg);
}

static void IRAM_ATTR timer_arm_wrapper(void *timer, uint32_t tmout, bool repeat)
{
    wifi_osi_timer_arm_count++;
    wifi_osi_last_timer_ms = tmout;
    wifi_osi_last_timer_repeat = repeat ? 1 : 0;
    ets_timer_arm(timer, tmout, repeat);
}

static void IRAM_ATTR timer_disarm_wrapper(void *timer)
{
    ets_timer_disarm(timer);
}

static void timer_done_wrapper(void *ptimer)
{
    ets_timer_done(ptimer);
}

static void IRAM_ATTR timer_arm_us_wrapper(void *ptimer, uint32_t us, bool repeat)
{
    wifi_osi_timer_arm_us_count++;
    wifi_osi_last_timer_us = us;
    wifi_osi_last_timer_repeat = repeat ? 1 : 0;
    ets_timer_arm_us(ptimer, us, repeat);
}

static void IRAM_ATTR wifi_apb80m_request_wrapper(void)
{
#ifdef CONFIG_PM_ENABLE
    extern void wifi_apb80m_request(void);
    wifi_apb80m_request();
#endif
}

static void IRAM_ATTR wifi_apb80m_release_wrapper(void)
{
#ifdef CONFIG_PM_ENABLE
    extern void wifi_apb80m_release(void);
    wifi_apb80m_release();
#endif
}

static void wifi_reset_mac_wrapper(void)
{
    /* 第81轮修复：原实现为空（历史编译错误被注释）。官方 v5.1.1 调用
       modem_clock_module_mac_reset(PERIPH_WIFI_MODULE)，即 MODEM_RST_CONF(0x600A9810)
       bit10 RST_WIFIMAC 拉高再拉低做 MAC 复位脉冲。固件在信道切换/扫描流程依赖
       此复位，空实现会导致 MAC 状态机卡在旧状态。 */
    extern void modem_clock_module_mac_reset(periph_module_t module);
    uint32_t rst_before = REG_READ(0x600A9810);
    modem_clock_module_mac_reset(PERIPH_WIFI_MODULE);
    uint32_t rst_after = REG_READ(0x600A9810);
    WIFI_OSI_LOG("[WIFI_RESET_MAC] rst_conf 0x%08x -> 0x%08x (bit10=RST_WIFIMAC)\r\n",
               (unsigned)rst_before, (unsigned)rst_after);
}

static void IRAM_ATTR wifi_rtc_enable_iso_wrapper(void)
{
#if CONFIG_MAC_BB_PD
    extern void esp_mac_bb_power_down(void);
    esp_mac_bb_power_down();
    // SET_PERI_REG_MASK(SYSCON_WIFI_RST_EN_REG, SYSTEM_WIFIMAC_RST);
#endif
}

static void IRAM_ATTR wifi_rtc_disable_iso_wrapper(void)
{
#if CONFIG_MAC_BB_PD
    extern void esp_mac_bb_power_up(void);
    esp_mac_bb_power_up();
    // SET_PERI_REG_MASK(SYSCON_WIFI_RST_EN_REG, SYSTEM_WIFIMAC_RST);
    // CLEAR_PERI_REG_MASK(SYSCON_WIFI_RST_EN_REG, SYSTEM_WIFIMAC_RST);
#endif
}

static void wifi_clock_enable_wrapper(void)
{
    extern void wifi_module_enable(void);
    /* 第141轮修复（0 AP 终极根因）：补全 CLK_CONF1 所有 WiFi/FE/BB 时钟位。
       第140轮反汇编 modem_syscon_struct.h clk_conf1 完整位域（决定性）：
         bit0-8  = wifibb_22m/40m/44m/80m/40x/80x/40x1/80x1/160x1（BB 基带时钟）
         bit9    = wifimac_en、bit10 = wifi_apb_en
         bit11/12= fe_20m/40m（第122轮已补）
         bit13   = fe_80m_en       ← 缺失
         bit14   = fe_160m_en      ← 缺失（PHY 校准/RF 数据路径核心！）
         bit15   = fe_cal_160m_en  ← 缺失
         bit16   = fe_apb_en       ← 缺失
         bit19   = wifibb_480m_en  ← 缺失
         bit20   = fe_480m_en      ← 缺失
         bit21-23= fe_anamode_40m/80m/160m_en ← 缺失
       实测 CLK_CONF1=0x1fff（仅 bit0-12）——FE 80M/160M/480M + BB 480M 全没开！
       FE(前端)时钟缺失 → PHY 模拟前端/RF 数据路径不工作 → PHY 解调不出数据 →
       MAC 只有能量检测事件（lmac14 递增）无帧数据 → DMA 无事可搬（DEADBEEF）→ 0 AP。
       官方环境这些位由 esp_perip_clk_init/modem_clock 完整初始化开启，本移植缺失。
       修复：wifi_module_enable 后补全 bit0-23（保留 bit24-31）。 */
    wifi_module_enable();
    extern void modem_clock_select_lp_clock_source(periph_module_t module, int src, uint32_t divider);
    modem_clock_select_lp_clock_source(PERIPH_WIFI_MODULE, MODEM_CLOCK_LPCLK_SRC_MAIN_XTAL, 0);
    uint32_t clk_conf1 = REG_READ(0x600A9814);
    const uint32_t WIFI_ALL_CLK = 0x00FFFFFFu;   /* bit0-23：全部 WiFi/BB/FE 时钟 */
    if ((clk_conf1 & WIFI_ALL_CLK) != WIFI_ALL_CLK) {
        REG_WRITE(0x600A9814, clk_conf1 | WIFI_ALL_CLK);
        /* 第164轮：删除 [WCLK] 打印（诊断完成，保留补全写入） */
    }
}

static void wifi_clock_disable_wrapper(void)
{
    extern void wifi_module_disable(void);
    wifi_module_disable();
}

static int get_time_wrapper(void *t)
{
    return os_get_time(t);
}

static uint32_t esp_clk_slowclk_cal_get_wrapper(void)
{
    return esp_clk_slowclk_cal_get();
}

static esp_err_t nvs_open_wrapper(const char* name, unsigned int open_mode, nvs_handle_t *out_handle)
{
    WIFI_OSI_LOG("[OSI] nvs_open name='%s' mode=%u thr=%s nest=%d\r\n",
               name ? name : "(null)", open_mode,
               rt_thread_self() ? rt_thread_self()->parent.name : "?",
               rt_interrupt_get_nest());
    return nvs_open(name, (nvs_open_mode_t)open_mode, out_handle);
}

static void esp_log_writev_wrapper(unsigned int level, const char *tag, 
                                   const char *format, va_list args)
{
    /* 第126轮修复（启动崩溃循环根因）：console 输出并发崩溃——
       原实现 static char log_buf[256] 重入不安全 + rt_kprintf 无互斥。
       固件/NVS 日志经此 wrapper → rt_kprintf → libc printf(ROM _vfprintf_r) →
       _write_r_console。main 线程 NVS 初始化日志与 esp_timer 线程（prio 5）
       日志并发走 ROM printf → ROM printf 内部状态被破坏 → 返回地址坏 → 跳 0x80
       （MEPC=0x80，RA=_write_r_console，栈里 ROM printf 内部+格式串指针+0x23 填充）。
       修复：① log_buf 改局部（重入安全）；② console 输出用 rt_enter_critical 串行化
       （禁中断+调度，保证 ROM printf 不并发）；③ ISR 上下文不打印（避免嵌套临界区）。 */
    char log_buf[512];

    /* 第164轮修正（刷屏/崩溃/连接失败根治）：第158轮过滤条件写反——
       `level < ESP_LOG_WARN` 只滤掉 ERROR 以下，INFO(3)/DEBUG(4)/VERBOSE(5)
       全部放行 → 固件 [D] wifi 每行日志经 rt_enter_critical 关中断约 10ms
       串行输出（115200 波特）→ ①与固件 ROM printf 直出（nvs_page/phy_init/
       ampdu 等）在任务切换时挂起重入 → ROM printf 状态破坏 → 跳 0x80
       （MEPC=0x80，第126轮定案机制，第164轮日志复现）；②握手期间 wifi 任务
       （prio 29）被关中断饿死数百 ms → EAPOL 4-way 握手超时 → run→init(f00)
       断连重试 5 次全失败。
       修复：只放行 ERROR/WARN（`level > ESP_LOG_WARN` 即 INFO/DEBUG/VERBOSE
       过滤），与第154轮"仅放行 ERROR"同向但保留 WARN（WDT/断连等关键告警）。
       第170轮（AP 握手诊断，临时）放宽 `> ESP_LOG_INFO` 已收回（第180轮）——
       诊断完成，且 INFO 级固件日志（phy 校准等）输出窗口会放大中断/输出
       干扰面（与 180 轮中断恢复根治同向）。 */
    if (level > ESP_LOG_WARN) {
        return;
    }
    if (rt_interrupt_get_nest() > 0) {
        return;   /* ISR 内不打印：避免 ROM printf 重入 + 嵌套临界区 */
    }

    int len = rt_vsnprintf(log_buf, sizeof(log_buf), format, args);
    if (len > 0) {
        log_buf[sizeof(log_buf) - 1] = '\0';
        rt_enter_critical();   /* 串行化 console 输出，防并发走 ROM printf */
        /* 第180轮：修正前缀映射——原 "EWID"[level & 3] 在 ESP-IDF level
           数值（1=ERROR,2=WARN,3=INFO,4=DEBUG）下全部错位（1→W,2→I,
           3→D,4→E）；改为 level-1 索引（1→E,2→W,3→I,4→D） */
        {
            const char *lv = (level >= 1 && level <= 4) ? "EWID" + (level - 1) : "E";
            rt_kprintf("[%c] %s: %s\n", *lv, tag, log_buf);
        }
        rt_exit_critical();
    }
}

static void esp_log_write_wrapper(unsigned int level, const char *tag, 
                                  const char *format, ...)
{
    va_list args;
    va_start(args, format);
    esp_log_writev_wrapper(level, tag, format, args);
    va_end(args);
}


static esp_err_t esp_read_mac_wrapper(uint8_t* mac, unsigned int type)
{
    return esp_read_mac(mac, (esp_mac_type_t)type);
}

static void IRAM_ATTR esp_empty_wrapper(void)
{
}

/* 适配 C6: esp_phy_enable/disable 需要参数 */
static void phy_disable_wrapper(void)
{
    /* 第123轮修正（恢复第81轮修复，v5.1 为主 + v5.4.1 官方源码背书）：
       官方 v5.4.1 esp_adapter.c 的 esp_phy_disable_wrapper 本身就调 phy_wifi_enable_set(0)：
         static void esp_phy_disable_wrapper(void) {
             phy_wifi_enable_set(0);          // ← esp_adapter.c:557
             esp_phy_disable(PHY_MODEM_WIFI);
         }
       第116轮误判"官方只调 esp_phy_disable"而删除——当时漏看 557 行。
       phy_wifi_enable_set 设置固件 PHY 的 wifi 模式标志（phy_param 内），缺失时
       校准/RX 状态机走错模式 → RCalCount 恶化(0x1f→0x1ce) → RF 不工作。恢复。 */
    phy_wifi_enable_set(0);
    esp_phy_disable(PHY_MODEM_WIFI);
}

static void phy_enable_wrapper(void)
{
    /* 第123轮修正（恢复第81轮修复）：官方 v5.4.1 esp_adapter.c esp_phy_enable_wrapper
       本身就调 phy_wifi_enable_set(1)（esp_adapter.c:552）。第116轮误删。
       RCalCount 对照：有 phy_wifi_enable_set 时 0x1f（校准好），删后 0x1ce（差）→ 恢复。 */
    esp_phy_enable(PHY_MODEM_WIFI);
    phy_wifi_enable_set(1);
}

#if CONFIG_ESP_WIFI_SW_COEXIST_ENABLE || CONFIG_ESP_WIFI_BT_COEXIST_ENABLE
extern int coex_init(void);
extern void coex_deinit(void);
extern int coex_enable(void);
extern void coex_disable(void);
extern uint32_t coex_status_get(void);
extern void coex_condition_set(uint32_t type, bool dissatisfy);
extern int coex_wifi_request(uint32_t event, uint32_t duration, uint32_t delay);
extern void coex_wifi_release(uint32_t event);
extern int coex_wifi_channel_set(uint8_t primary, uint8_t secondary, uint8_t third);
extern int coex_event_duration_get(uint32_t event, uint32_t *duration);
extern int coex_pti_get(uint32_t event, uint8_t *pti);
extern void coex_schm_status_bit_clear(uint32_t type, uint32_t status);
extern void coex_schm_status_bit_set(uint32_t type, uint32_t status);
extern void coex_schm_interval_set(uint32_t interval);
extern uint32_t coex_schm_interval_get(void);
extern uint8_t coex_schm_curr_period_get(void);
extern void *coex_schm_curr_phase_get(void);
extern int coex_schm_curr_phase_idx_set(int idx);
extern int coex_schm_curr_phase_idx_get(void);
extern int coex_register_start_cb(int (*cb)(void));

static int coex_init_wrapper(void) { return 0; }
static void coex_deinit_wrapper(void) {}
static int coex_enable_wrapper(void) { return 0; }
static void coex_disable_wrapper(void) {}
static uint32_t coex_status_get_wrapper(void) { return 0; }
static void coex_condition_set_wrapper(uint32_t type, bool dissatisfy) {}
static int coex_wifi_request_wrapper(uint32_t event, uint32_t duration, uint32_t delay) { return 0; }
static int coex_wifi_release_wrapper(uint32_t event) { return 0; }
static int coex_wifi_channel_set_wrapper(uint8_t primary, uint8_t secondary) { return 0; }
static int coex_event_duration_get_wrapper(uint32_t event, uint32_t *duration) { return 0; }
static int coex_pti_get_wrapper(uint32_t event, uint8_t *pti) { return 0; }
static void coex_schm_status_bit_clear_wrapper(uint32_t type, uint32_t status) {}
static void coex_schm_status_bit_set_wrapper(uint32_t type, uint32_t status) {}
static int coex_schm_interval_set_wrapper(uint32_t interval) { return 0; }
static uint32_t coex_schm_interval_get_wrapper(void) { return 0; }
static uint8_t coex_schm_curr_period_get_wrapper(void) { return 0; }
static void *coex_schm_curr_phase_get_wrapper(void) { return NULL; }
static int coex_schm_process_restart_wrapper(void) { return 0; }
static int coex_schm_register_cb_wrapper(int arg, int (*cb)(int)) { return 0; }
static int coex_register_start_cb_wrapper(int (*cb)(void)) { (void)cb; return 0; }
static void regdma_link_set_write_wait_content_wrapper(void *addr, uint32_t value, uint32_t mask) { (void)addr; (void)value; (void)mask; }
static void *sleep_retention_find_link_by_id_wrapper(int id) { (void)id; return NULL; }
/* 第147轮：v5.2.1 wifi_osi_funcs_t 尾部含 _sleep_retention_entries_create/destroy
   （v5.4.1 删除）。本移植无 sleep retention 组件（PM 关闭时固件不调用），空 stub。 */
static int sleep_retention_entries_create_wrapper(const void *desc, int num, int prio, int type)
{
    (void)desc; (void)num; (void)prio; (void)type;
    return 0;
}
static void sleep_retention_entries_destroy_wrapper(int type) { (void)type; }
static int coex_schm_flexible_period_set_wrapper(uint8_t period) { (void)period; return 0; }
static uint8_t coex_schm_flexible_period_get_wrapper(void) { return 0; }

#else

static int coex_init_wrapper(void) { return 0; }
static void coex_deinit_wrapper(void) {}
static int coex_enable_wrapper(void) { return 0; }
static void coex_disable_wrapper(void) {}
static uint32_t coex_status_get_wrapper(void) { return 0; }
static void coex_condition_set_wrapper(uint32_t type, bool dissatisfy) {}
static int coex_wifi_request_wrapper(uint32_t event, uint32_t duration, uint32_t delay) { return 0; }
static int coex_wifi_release_wrapper(uint32_t event) { return 0; }
static int coex_wifi_channel_set_wrapper(uint8_t primary, uint8_t secondary) { return 0; }
static int coex_event_duration_get_wrapper(uint32_t event, uint32_t *duration) { return 0; }
static int coex_pti_get_wrapper(uint32_t event, uint8_t *pti) { return 0; }
static void coex_schm_status_bit_clear_wrapper(uint32_t type, uint32_t status) {}
static void coex_schm_status_bit_set_wrapper(uint32_t type, uint32_t status) {}
static int coex_schm_interval_set_wrapper(uint32_t interval) { return 0; }
static uint32_t coex_schm_interval_get_wrapper(void) { return 0; }
static uint8_t coex_schm_curr_period_get_wrapper(void) { return 0; }
static void *coex_schm_curr_phase_get_wrapper(void) { return NULL; }
static int coex_schm_process_restart_wrapper(void) { return 0; }
static int coex_schm_register_cb_wrapper(int arg, int (*cb)(int)) { return 0; }
static int coex_register_start_cb_wrapper(int (*cb)(void)) { (void)cb; return 0; }
static void regdma_link_set_write_wait_content_wrapper(void *addr, uint32_t value, uint32_t mask) { (void)addr; (void)value; (void)mask; }
static void *sleep_retention_find_link_by_id_wrapper(int id) { (void)id; return NULL; }
static int sleep_retention_entries_create_wrapper(const void *desc, int num, int prio, int type)
{
    (void)desc; (void)num; (void)prio; (void)type;
    return 0;
}
static void sleep_retention_entries_destroy_wrapper(int type) { (void)type; }
static int coex_schm_flexible_period_set_wrapper(uint8_t period) { (void)period; return 0; }
static uint8_t coex_schm_flexible_period_get_wrapper(void) { return 0; }
#endif

static int is_in_isr_wrapper(void)
{
    return rt_interrupt_get_nest() > 0 ? 1 : 0;
}

wifi_osi_funcs_t g_wifi_osi_funcs = {
    ._version = ESP_WIFI_OS_ADAPTER_VERSION,
    ._env_is_chip = (bool (*)(void))env_is_chip_wrapper,
    ._set_intr = set_intr_wrapper,
    ._clear_intr = clear_intr_wrapper,
    ._set_isr = set_isr_wrapper,
    ._ints_on = enable_intr_wrapper,
    ._ints_off = disable_intr_wrapper,
    ._is_from_isr = is_from_isr_wrapper,
    ._spin_lock_create = spin_lock_create_wrapper,
    ._spin_lock_delete = wifi_free,
    ._wifi_int_disable = wifi_int_disable_wrapper,
    ._wifi_int_restore = wifi_int_restore_wrapper,
    ._task_yield_from_isr = task_yield_from_isr_wrapper,
    ._semphr_create = semphr_create_wrapper,
    ._semphr_delete = semphr_delete_wrapper,
    ._semphr_take = semphr_take_wrapper,
    ._semphr_give = semphr_give_wrapper,
    ._wifi_thread_semphr_get = wifi_thread_semphr_get_wrapper,
    ._mutex_create = mutex_create_wrapper,
    ._recursive_mutex_create = recursive_mutex_create_wrapper,
    ._mutex_delete = mutex_delete_wrapper,
    ._mutex_lock = mutex_lock_wrapper,
    ._mutex_unlock = mutex_unlock_wrapper,
    ._queue_create = queue_create_wrapper,
    ._queue_delete = queue_delete_wrapper,
    ._queue_send = queue_send_wrapper,
    ._queue_send_from_isr = queue_send_from_isr_wrapper,
    ._queue_send_to_back = queue_send_to_back_wrapper,
    ._queue_send_to_front = queue_send_to_front_wrapper,
    ._queue_recv = queue_recv_wrapper,
    ._queue_msg_waiting = queue_msg_waiting_wrapper,
    ._event_group_create = event_group_create_wrapper,
    ._event_group_delete = event_group_delete_wrapper,
    ._event_group_set_bits = event_group_set_bits_wrapper,
    ._event_group_clear_bits = event_group_clear_bits_wrapper,
    ._event_group_wait_bits = event_group_wait_bits_wrapper,
    ._task_create_pinned_to_core = task_create_pinned_to_core_wrapper,
    ._task_create = task_create_wrapper,
    ._task_delete = task_delete_wrapper,
    ._task_delay = task_delay_wrapper,
    ._task_ms_to_tick = task_ms_to_tick_wrapper,
    ._task_get_current_task = task_get_current_task_wrapper,
    ._task_get_max_priority = task_get_max_priority_wrapper,
    ._malloc = wifi_malloc,
    ._free = wifi_free,
    ._event_post = esp_event_post_wrapper,
    ._get_free_heap_size = esp_get_free_internal_heap_size,
    ._rand = esp_random,
    ._dport_access_stall_other_cpu_start_wrap = esp_empty_wrapper,
    ._dport_access_stall_other_cpu_end_wrap = esp_empty_wrapper,
    ._wifi_apb80m_request = wifi_apb80m_request_wrapper,
    ._wifi_apb80m_release = wifi_apb80m_release_wrapper,
    ._phy_disable = phy_disable_wrapper,
    ._phy_enable = phy_enable_wrapper,
    ._phy_update_country_info = esp_phy_update_country_info,
    ._read_mac = esp_read_mac_wrapper,
    ._timer_arm = timer_arm_wrapper,
    ._timer_disarm = timer_disarm_wrapper,
    ._timer_done = timer_done_wrapper,
    ._timer_setfn = timer_setfn_wrapper,
    ._timer_arm_us = timer_arm_us_wrapper,
    ._wifi_reset_mac = wifi_reset_mac_wrapper,
    ._wifi_clock_enable = wifi_clock_enable_wrapper,
    ._wifi_clock_disable = wifi_clock_disable_wrapper,
    ._wifi_rtc_enable_iso = wifi_rtc_enable_iso_wrapper,
    ._wifi_rtc_disable_iso = wifi_rtc_disable_iso_wrapper,
    ._esp_timer_get_time = esp_timer_get_time,
    ._nvs_set_i8 = nvs_set_i8,
    ._nvs_get_i8 = nvs_get_i8,
    ._nvs_set_u8 = nvs_set_u8,
    ._nvs_get_u8 = nvs_get_u8,
    ._nvs_set_u16 = nvs_set_u16,
    ._nvs_get_u16 = nvs_get_u16,
    ._nvs_open = nvs_open_wrapper,
    ._nvs_close = nvs_close,
    ._nvs_commit = nvs_commit,
    ._nvs_set_blob = nvs_set_blob,
    ._nvs_get_blob = nvs_get_blob,
    ._nvs_erase_key = nvs_erase_key,
    ._get_random = os_get_random,
    ._get_time = get_time_wrapper,
    ._random = os_random,
    ._slowclk_cal_get = esp_clk_slowclk_cal_get_wrapper,
    ._log_write = esp_log_write_wrapper,
    ._log_writev = esp_log_writev_wrapper,
    ._log_timestamp = esp_log_timestamp,
    ._malloc_internal = malloc_internal_wrapper,
    ._realloc_internal = realloc_internal_wrapper,
    ._calloc_internal = calloc_internal_wrapper,
    ._zalloc_internal = zalloc_internal_wrapper,
    ._wifi_malloc = wifi_malloc,
    ._wifi_realloc = wifi_realloc,
    ._wifi_calloc = wifi_calloc,
    ._wifi_zalloc = wifi_zalloc_wrapper,
    ._wifi_create_queue = wifi_create_queue_wrapper,
    ._wifi_delete_queue = wifi_delete_queue_wrapper,
    ._coex_init = coex_init_wrapper,
    ._coex_deinit = coex_deinit_wrapper,
    ._coex_enable = coex_enable_wrapper,
    ._coex_disable = coex_disable_wrapper,
    ._coex_status_get = coex_status_get_wrapper,
    ._coex_condition_set = coex_condition_set_wrapper,
    ._coex_wifi_request = coex_wifi_request_wrapper,
    ._coex_wifi_release = coex_wifi_release_wrapper,
    ._coex_wifi_channel_set = coex_wifi_channel_set_wrapper,
    ._coex_event_duration_get = coex_event_duration_get_wrapper,
    ._coex_pti_get = coex_pti_get_wrapper,
    ._coex_schm_status_bit_clear = coex_schm_status_bit_clear_wrapper,
    ._coex_schm_status_bit_set = coex_schm_status_bit_set_wrapper,
    ._coex_schm_interval_set = coex_schm_interval_set_wrapper,
    ._coex_schm_interval_get = coex_schm_interval_get_wrapper,
    ._coex_schm_curr_period_get = coex_schm_curr_period_get_wrapper,
    ._coex_schm_curr_phase_get = coex_schm_curr_phase_get_wrapper,
    ._coex_schm_process_restart = coex_schm_process_restart_wrapper,
    ._coex_schm_register_cb = coex_schm_register_cb_wrapper,
    ._coex_register_start_cb = coex_register_start_cb_wrapper,
#if CONFIG_IDF_TARGET_ESP32C6
    ._regdma_link_set_write_wait_content = regdma_link_set_write_wait_content_wrapper,
    ._sleep_retention_find_link_by_id = sleep_retention_find_link_by_id_wrapper,
    /* 第194轮（v5.4.1 换库实验关闭，全套回退 v5.2.1）：OSI 表尾部恢复
       v5.2.1 结构 _sleep_retention_entries_create/destroy（v5.4.1 是
       _coex_schm_flexible_period_set/get）——与库版本配套，
       否则 _magic 偏移错位 → OSI magic 校验失败。 */
    ._sleep_retention_entries_create = sleep_retention_entries_create_wrapper,
    ._sleep_retention_entries_destroy = sleep_retention_entries_destroy_wrapper,
#endif
    ._magic = ESP_WIFI_OS_ADAPTER_MAGIC,
};

/* 第115轮：预编译库从 v5.1.1 升级到 v5.4.1 后，libnet80211.a 删除了以下 3 个
   wpa_supplicant internal API（v5.4.1 的 wpa_supplicant 源码不再引用它们）。
   本移植的 wpa_supplicant 仍为 v5.1.1 源码（esp_hostap.c/rsn_supp/wpa.c 引用），
   提供最小 stub 保持链接：
   - esp_wifi_ap_set_group_mgmt_cipher_internal：仅 AP 模式 WPA3 组播密码配置（扫描不触发）
   - esp_wifi_sta_get/set_reset_nvs_pmk_internal：PMK 存 NVS 标志（STA 扫描不触发）
   待 wpa_supplicant 同步 v5.4.1 后可删除。 */
void esp_wifi_ap_set_group_mgmt_cipher_internal(wifi_cipher_type_t cipher)
{
    (void)cipher;
}

uint8_t esp_wifi_sta_get_reset_nvs_pmk_internal(void)
{
    return 0;
}

uint8_t esp_wifi_sta_set_reset_nvs_pmk_internal(uint8_t reset_flag)
{
    return reset_flag;
}

/* 第194轮（v5.4.1 换库实验关闭，全套回退 v5.2.1）：恢复 147 轮为 v5.2.1
   补的 4 个 internal API stub（192 轮换 v5.4.1 库时删除——v5.4.1 库自带
   这些符号；v5.2.1 库需要 host 提供）：
   - esp_wifi_ap_get_transition_disable_internal：AP 侧 transition disable 标志（扫描不触发）
   - esp_wifi_sta_connect_internal：STA 连接（本移植连接走 drv_wifi.c esp_wifi_connect）
   - esp_wifi_enable_sae_pk_only_mode_internal / esp_wifi_sta_disable_owe_trans_internal：
     WPA3 SAE-PK / OWE transition disable（连接阶段才触发） */
uint8_t esp_wifi_ap_get_transition_disable_internal(void)
{
    return 0;
}

int esp_wifi_sta_connect_internal(const uint8_t *bssid)
{
    (void)bssid;
    return 0;
}

void esp_wifi_enable_sae_pk_only_mode_internal(void)
{
}

void esp_wifi_sta_disable_owe_trans_internal(void)
{
}

/*
coex_adapter_funcs_t g_coex_adapter_funcs = {
    ._version = COEX_ADAPTER_VERSION,
    ._task_yield_from_isr = task_yield_from_isr_wrapper,
    ._semphr_create = semphr_create_wrapper,
    ._semphr_delete = semphr_delete_wrapper,
    ._semphr_take_from_isr = semphr_take_from_isr_wrapper,
    ._semphr_give_from_isr = semphr_give_from_isr_wrapper,
    ._semphr_take = semphr_take_wrapper,
    ._semphr_give = semphr_give_wrapper,
    ._is_in_isr = is_in_isr_wrapper,
    ._malloc_internal = malloc_internal_wrapper,
    ._free = wifi_free,
    ._esp_timer_get_time = esp_timer_get_time,
    ._magic = COEX_ADAPTER_MAGIC,
};
*/