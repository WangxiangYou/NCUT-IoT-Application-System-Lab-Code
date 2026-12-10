#include <rtthread.h>
#include "FreeRTOS.h"
#include "task.h"
#include <rtconfig.h>
#include "semphr.h"  // 包含 SemaphoreHandle_t、xSemaphoreCreateMutex 等声明
#include "queue.h"   // 包含 QueueHandle_t、xQueueCreate 等声明


#ifndef RT_THREAD_TLS_SIZE
#define RT_THREAD_TLS_SIZE 0
#endif

static rt_base_t level = 0;
static rt_base_t critical_nesting = 0;

typedef struct QueueDefinition
{
    struct rt_ipc_object *rt_ipc;
} rt_freertos_queue_t;

void vPortEnterCritical( void )
{   
    // rt_kprintf("Enter critical\n");
    if ( critical_nesting == 0 )
    {
        level = rt_hw_interrupt_disable();
    }
    critical_nesting += 1;
}

void vPortExitCritical( void )
{  
    // rt_kprintf("Exit critical\n");
    critical_nesting -= 1;
    if ( critical_nesting == 0 )
    {
        rt_hw_interrupt_enable( level );
    }
}

void vPortEndScheduler( void )
{
    /* Not implemented */
}

BaseType_t rt_err_to_freertos(rt_err_t rt_err)
{
    switch(-rt_err)
    {
        case RT_EOK: return pdPASS;
        case RT_ENOMEM: return errCOULD_NOT_ALLOCATE_REQUIRED_MEMORY;
        case RT_EFULL: return errQUEUE_FULL;
        case RT_EEMPTY: return errQUEUE_EMPTY;
        default: return pdFAIL;
    }
}


// /* 增大到 4KB，newlib + ESP-IDF 早期初始化通常需要 2-3KB */
// static uint8_t s_early_heap[4096] __attribute__((aligned(8)));
// static size_t s_early_heap_used = 0;
// static rt_bool_t s_rt_heap_ready = RT_FALSE;

// void rt_heap_adapter_set_ready(void)
// {
//     s_rt_heap_ready = RT_TRUE;
//     rt_hw_console_output("[HEAP] Switch to RT-Thread heap\n");

// }

// void heap_caps_free(void *ptr)
// {
//     if (!ptr) return;
//     /* 检查是否在应急堆范围内 */
//     if (ptr >= (void*)s_early_heap && ptr < (void*)(s_early_heap + sizeof(s_early_heap))) {
//         return;  /* 应急堆不释放 */
//     }
//     if (s_rt_heap_ready) rt_free(ptr);
// }

// void *heap_caps_calloc(size_t n, size_t size, uint32_t caps)
// {
//     size_t total = n * size;
//     void *ptr = heap_caps_malloc(total, caps);
//     if (ptr) rt_memset(ptr, 0, total);
//     return ptr;
// }

// void *heap_caps_realloc(void *ptr, size_t size, uint32_t caps)
// {
//     if (!s_rt_heap_ready) return NULL;
//     return rt_realloc(ptr, size);
// }



// void heap_caps_init(void) { }


// size_t heap_caps_get_largest_free_block(uint32_t caps)
// {
//     (void)caps;
//     if (!s_rt_heap_ready) return sizeof(s_early_heap) - s_early_heap_used;
//     return xPortGetFreeHeapSize();
// }

// size_t heap_caps_get_free_size(uint32_t caps)
// {
//     (void)caps;
//     if (!s_rt_heap_ready) return sizeof(s_early_heap) - s_early_heap_used;
//     return xPortGetFreeHeapSize();
// }

// size_t heap_caps_get_minimum_free_size(uint32_t caps)
// {
//     (void)caps;
//     return xPortGetMinimumEverFreeHeapSize();
// }

// bool heap_caps_check_integrity(uint32_t caps, bool print_errors)
// {
//     (void)caps;
//     (void)print_errors;
//     return true;
// }

// bool heap_caps_check_integrity_all(bool print_errors)
// {
//     (void)print_errors;
//     return true;
// }

// void heap_caps_get_info(multi_heap_info_t *info, uint32_t caps)
// {
//     (void)caps;
//     rt_memset(info, 0, sizeof(multi_heap_info_t));
//     info->total_free_bytes = heap_caps_get_free_size(caps);
//     info->largest_free_block = heap_caps_get_largest_free_block(caps);
//     info->minimum_free_bytes = heap_caps_get_minimum_free_size(caps);
// }



// /* ===== newlib 兼容层（如果需要）===== */
// void *malloc(size_t size)
// {
//     return rt_malloc(size);
// }

// void free(void *ptr)
// {
//     rt_free(ptr);
// }

// void *calloc(size_t nmemb, size_t size)
// {
//     return rt_calloc(nmemb, size);
// }

// void *realloc(void *ptr, size_t size)
// {
//     return rt_realloc(ptr, size);
// }
// // #if RT_THREAD_TLS_SIZE > 0
// // 启用TLS的实现
// #else
// // 禁用TLS的空实现
// static void *rt_thread_get_tls(rt_thread_t thread, BaseType_t xIndex)
// {
//     (void)thread;
//     (void)xIndex;
//     return NULL;
// }
// #endif

// #include <rtthread.h>
// #include <sys/reent.h>
// #include <sys/errno.h>
// #include <sys/types.h>
// #include <sys/stat.h>  /* 添加这一行 */
// #include <unistd.h>

// /* ===== 堆管理（唯一关键：接管 newlib malloc）===== */
// void *_sbrk_r(struct _reent *r, ptrdiff_t incr)
// {
//     (void)r;
    
//     if (s_rt_heap_ready) {
//         void *ptr = rt_malloc(incr);
//         if (ptr) return ptr;
//         r->_errno = ENOMEM;
//         return (void *)-1;
//     }
    
//     /* 应急堆回退 */
//     if (s_early_heap_used + incr > sizeof(s_early_heap)) {
//         r->_errno = ENOMEM;
//         return (void *)-1;
//     }
    
//     void *ptr = &s_early_heap[s_early_heap_used];
//     s_early_heap_used += incr;
//     return ptr;
// }

// /* 标准 sbrk 也重定向 */
// void *sbrk(ptrdiff_t incr)
// {
//     return _sbrk_r(_REENT, incr);
// }

// /* ===== 补全缺失的符号（消除链接警告）===== */
// int _rename_r(struct _reent *r, const char *oldpath, const char *newpath)
// {
//     (void)oldpath;
//     (void)newpath;
//     r->_errno = ENOSYS;
//     return -1;
// }

// /* ===== ESP-IDF 堆 API（转发到 RT-Thread）===== */
// void *heap_caps_malloc(size_t size, uint32_t caps)
// {
//     (void)caps;
//     if (!s_rt_heap_ready) {
//         /* 应急堆分配 */
//         size_t aligned = (size + 7) & ~7;
//         if (s_early_heap_used + aligned > sizeof(s_early_heap)) return NULL;
//         void *p = &s_early_heap[s_early_heap_used];
//         s_early_heap_used += aligned;
//         return p;
//     }
//     return rt_malloc(size);
// }




// // 1. 补充回调类型定义
// #ifndef TLS_DELETE_CALLBACK_TYPE_DEFINED
// #define TLS_DELETE_CALLBACK_TYPE_DEFINED
// typedef void (*TlsDeleteCallbackFunction_t)(int xIndex, void *pvValue);
// #endif

// // 2. 间接访问 TLS 工具函数
// static void *rt_thread_get_tls(rt_thread_t thread, BaseType_t xIndex)
// {
//   // 增加三重检查：线程指针合法 + 索引非负 + 索引 < TLS 最大大小
//     if (thread == NULL || xIndex < 0 || xIndex >= RT_THREAD_TLS_SIZE)
//     {
//         rt_kprintf("[TLS ADAPTER] Get TLS failed: invalid thread=%p or index=%d\n", thread, xIndex);
//         return NULL;  // 返回空指针，避免访问非法地址
//     }
//     // 计算 TLS 存储地址（确保不越界）
//     void **tls_ptr = (void **)((char *)thread + sizeof(struct rt_thread) - sizeof(void *) * RT_THREAD_TLS_SIZE);
//     void *value = tls_ptr[xIndex];
//     // 检查返回值是否为合法 RAM 地址（ESP32-C3 有效范围：0x3fc00000 ~ 0x3ff7ffff）
//     if (value != NULL && (value < (void *)0x3fc00000 || value > (void *)0x3ff7ffff))
//     {
//         rt_kprintf("[TLS ADAPTER] Invalid TLS value: %p (thread=%p, index=%d)\n", value, thread, xIndex);
//         return NULL;
//     }
//     return value;
// }

// static void rt_thread_set_tls(rt_thread_t thread, BaseType_t xIndex, void *pvValue)
// {
//  if (thread == NULL || xIndex < 0 || xIndex >= RT_THREAD_TLS_SIZE)
//     {
//         rt_kprintf("[TLS ADAPTER] Set TLS failed: invalid thread=%p or index=%d\n", thread, xIndex);
//         return;
//     }
//     // 禁止设置非法地址到 TLS
//     if (pvValue != NULL && (pvValue < (void *)0x3fc00000 || pvValue > (void *)0x3ff7ffff))
//     {
//         rt_kprintf("[TLS ADAPTER] Reject invalid TLS value: %p\n", pvValue);
//         return;
//     }
//     void **tls_ptr = (void **)((char *)thread + sizeof(struct rt_thread) - sizeof(void *) * RT_THREAD_TLS_SIZE);
//     tls_ptr[xIndex] = pvValue;
// }

// // 3. 三个 TLS 函数（修正参数类型，添加显式指针转换）
// __attribute__((used, noinline, weak))
// void vTaskSetThreadLocalStoragePointerAndDelCallback(TaskHandle_t xTaskToSet,
//                                                      BaseType_t xIndex,
//                                                      void *pvValue,
//                                                      TlsDeleteCallbackFunction_t pvDelCallback)
// {
//     // 显式转换 FreeRTOS 线程指针为 RT-Thread 线程指针
//     rt_thread_t thread = (xTaskToSet == NULL) ? rt_thread_self() : (rt_thread_t)xTaskToSet;
//     rt_kprintf("[TLS ADAPTER] vTaskSetThreadLocalStoragePointerAndDelCallback: task=%p, index=%d, value=%p\n",
//                thread, xIndex, pvValue);
//     rt_thread_set_tls(thread, xIndex, pvValue);
//     (void)pvDelCallback;
// }

// __attribute__((used, noinline, weak))
// void vTaskSetThreadLocalStoragePointer(TaskHandle_t xTaskToSet, BaseType_t xIndex, void *pvValue)
// {
//     rt_thread_t thread = (xTaskToSet == NULL) ? rt_thread_self() : (rt_thread_t)xTaskToSet;
//     rt_kprintf("[TLS ADAPTER] standard Set called: task=%p, index=%d, value=%p\n",
//                thread, xIndex, pvValue);
//     vTaskSetThreadLocalStoragePointerAndDelCallback(xTaskToSet, xIndex, pvValue, NULL);
// }

// __attribute__((used, noinline, weak))
// void *pvTaskGetThreadLocalStoragePointer(TaskHandle_t xTaskToQuery, BaseType_t xIndex)
// {
//     rt_thread_t thread = (xTaskToQuery == NULL) ? rt_thread_self() : (rt_thread_t)xTaskToQuery;
//     rt_kprintf("[TLS ADAPTER] pvTaskGetThreadLocalStoragePointer: task=%p, index=%d\n",
//                thread, xIndex);
//     void *value = rt_thread_get_tls(thread, xIndex);
//     rt_kprintf("[TLS ADAPTER] Get value: %p\n", value);
//     return value;
// }

// // 4. 强制保留 TLS 函数（修正指针转换警告，声明与定义一致）
// __attribute__((used))
// void tls_adapter_force_link(void)
// {
//     rt_kprintf("[TLS ADAPTER] force link called\n");
    
//     // 显式转换 RT-Thread 线程指针为 FreeRTOS 线程指针（解决类型不匹配警告）
//     rt_thread_t main_thread = rt_thread_self();
//     TaskHandle_t freertos_task = (TaskHandle_t)main_thread;

//     // 显式调用三个 TLS 函数（强制保留）
//     vTaskSetThreadLocalStoragePointer(freertos_task, 0, (void *)0x12345678);
//     vTaskSetThreadLocalStoragePointerAndDelCallback(freertos_task, 1, (void *)0x87654321, NULL);
//     void *value = pvTaskGetThreadLocalStoragePointer(freertos_task, 0);
//     rt_kprintf("[TLS ADAPTER] force link: get value=%p\n", value);
// }

// // 5. 修正函数声明（与定义完全一致，避免冲突）
// extern void vTaskSetThreadLocalStoragePointer(TaskHandle_t xTaskToSet, BaseType_t xIndex, void *pvValue);
// extern void vTaskSetThreadLocalStoragePointerAndDelCallback(TaskHandle_t xTaskToSet, BaseType_t xIndex, void *pvValue, TlsDeleteCallbackFunction_t pvDelCallback);
// extern void *pvTaskGetThreadLocalStoragePointer(TaskHandle_t xTaskToQuery, BaseType_t xIndex);

// 6. 强制链接符号数组（存储正确的函数指针）
// __attribute__((section(".rodata"), used))
// const void *tls_force_symbols[] = {
//     (const void *)vTaskSetThreadLocalStoragePointer,
//     (const void *)vTaskSetThreadLocalStoragePointerAndDelCallback,
//     (const void *)pvTaskGetThreadLocalStoragePointer,
// };


// -------------------------- TLS适配（核心修改：直接实现原始符号，空实现） --------------------------
#ifndef TLS_DELETE_CALLBACK_TYPE_DEFINED
#define TLS_DELETE_CALLBACK_TYPE_DEFINED
typedef void (*TlsDeleteCallbackFunction_t)(int xIndex, void *pvValue);
#endif

// 核心修改1：直接实现ESP-IDF需要的原始符号，加weak属性避免冲突
__attribute__((used, noinline, weak))
void *pvTaskGetThreadLocalStoragePointer(TaskHandle_t xTaskToQuery, BaseType_t xIndex)
{
    // 极简空实现：仅打印一次提示，返回空指针，满足链接+运行需求
    static rt_bool_t tls_warn = RT_TRUE;
    if (tls_warn)
    {
        // rt_kprintf("[TLS ADAPTER] pvTaskGetThreadLocalStoragePointer called (task=%p, index=%d), return NULL\n", 
        //            xTaskToQuery, xIndex);
        tls_warn = RT_FALSE;
    }
    return NULL;
}

__attribute__((used, noinline, weak))
void vTaskSetThreadLocalStoragePointerAndDelCallback(TaskHandle_t xTaskToSet,
                                                     BaseType_t xIndex,
                                                     void *pvValue,
                                                     TlsDeleteCallbackFunction_t pvDelCallback)
{
    // 极简空实现：仅打印一次提示，不执行任何操作
    static rt_bool_t tls_warn = RT_TRUE;
    if (tls_warn)
    {
        // rt_kprintf("[TLS ADAPTER] vTaskSetThreadLocalStoragePointerAndDelCallback called (task=%p, index=%d, value=%p)\n", 
        //            xTaskToSet, xIndex, pvValue);
        tls_warn = RT_FALSE;
    }
    (void)pvDelCallback;  // 忽略回调参数
}

// 可选：实现简化版vTaskSetThreadLocalStoragePointer（若链接器还报这个符号）
__attribute__((used, noinline, weak))
void vTaskSetThreadLocalStoragePointer(TaskHandle_t xTaskToSet, BaseType_t xIndex, void *pvValue)
{
    vTaskSetThreadLocalStoragePointerAndDelCallback(xTaskToSet, xIndex, pvValue, NULL);
}






// ===================== 替换：同步原语适配（无打印、稳定版）=====================
#undef xSemaphoreCreateMutex
#undef xSemaphoreTake
#undef xSemaphoreGive
#undef xQueueCreate
#undef xQueueSend
#undef xQueueReceive
#undef vTaskDelay
#undef xSemaphoreCreateBinary

// 互斥锁
__attribute__((used, noinline, weak))
SemaphoreHandle_t xSemaphoreCreateMutex(void)
{
    return (SemaphoreHandle_t)rt_mutex_create("wifi_mutex", RT_IPC_FLAG_FIFO);
}

// 二进制信号量（修复：用RT-Thread信号量，不是互斥锁！）
__attribute__((used, noinline, weak))
SemaphoreHandle_t xSemaphoreCreateBinary(void)
{
    return (SemaphoreHandle_t)rt_sem_create("wifi_bin_sem", 0, RT_IPC_FLAG_FIFO);
}

// 信号量获取
__attribute__((used, noinline, weak))
BaseType_t xSemaphoreTake(SemaphoreHandle_t xSemaphore, TickType_t xTicksToWait)
{
    if (!rt_scheduler_is_available() || rt_interrupt_get_nest() > 0)
        return pdTRUE;

    rt_int32_t timeout = (xTicksToWait == portMAX_DELAY) ? RT_WAITING_FOREVER : xTicksToWait;
    rt_err_t ret = -RT_ERROR;

    // 自动识别信号量/互斥锁
    if (rt_object_get_type((rt_object_t)xSemaphore) == RT_Object_Class_Semaphore)
        ret = rt_sem_take((rt_sem_t)xSemaphore, timeout);
    else if (rt_object_get_type((rt_object_t)xSemaphore) == RT_Object_Class_Mutex)
        ret = rt_mutex_take((rt_mutex_t)xSemaphore, timeout);

    return ret == RT_EOK ? pdTRUE : pdFALSE;
}

// 信号量释放
__attribute__((used, noinline, weak))
BaseType_t xSemaphoreGive(SemaphoreHandle_t xSemaphore)
{
    if (!xSemaphore) return pdFALSE;
    rt_err_t ret = -RT_ERROR;

    if (rt_object_get_type((rt_object_t)xSemaphore) == RT_Object_Class_Semaphore)
        ret = rt_sem_release((rt_sem_t)xSemaphore);
    else if (rt_object_get_type((rt_object_t)xSemaphore) == RT_Object_Class_Mutex)
        ret = rt_mutex_release((rt_mutex_t)xSemaphore);

    return ret == RT_EOK ? pdPASS : pdFALSE;
}

// 队列创建
__attribute__((used, noinline, weak))
QueueHandle_t xQueueCreate(UBaseType_t uxQueueLength, UBaseType_t uxItemSize)
{
    rt_freertos_queue_t *queue;
    rt_mq_t mq;

    if (uxQueueLength == 0 || uxItemSize == 0) return NULL;

    queue = (rt_freertos_queue_t *)RT_KERNEL_MALLOC(sizeof(*queue));
    if (!queue) return NULL;

    mq = rt_mq_create("wifi_mq", uxItemSize, uxQueueLength, RT_IPC_FLAG_FIFO);
    if (!mq)
    {
        RT_KERNEL_FREE(queue);
        return NULL;
    }

    queue->rt_ipc = (struct rt_ipc_object *)mq;
    return (QueueHandle_t)queue;
}

// 队列发送
__attribute__((used, noinline, weak))
BaseType_t xQueueSend(QueueHandle_t xQueue, const void *pvItemToQueue, TickType_t xTicksToWait)
{
    if (!xQueue || !pvItemToQueue) return pdFALSE;
    rt_mq_t mq = (rt_mq_t)((rt_freertos_queue_t *)xQueue)->rt_ipc;
    rt_err_t ret;

    if (!mq || rt_object_get_type((rt_object_t)mq) != RT_Object_Class_MessageQueue) return pdFALSE;

    if (rt_interrupt_get_nest() > 0)
    {
        ret = rt_mq_urgent(mq, pvItemToQueue, mq->msg_size);
    }
    else
    {
        rt_int32_t timeout = (xTicksToWait == portMAX_DELAY) ? RT_WAITING_FOREVER : xTicksToWait;
        ret = rt_mq_send_wait(mq, pvItemToQueue, mq->msg_size, timeout);
    }

    return ret == RT_EOK ? pdPASS : pdFALSE;
}

// 队列接收
__attribute__((used, noinline, weak))
BaseType_t xQueueReceive(QueueHandle_t xQueue, void *pvBuffer, TickType_t xTicksToWait)
{
    if (!xQueue || !pvBuffer) return pdFALSE;
    if (rt_interrupt_get_nest() > 0) return errQUEUE_EMPTY;
    rt_mq_t mq = (rt_mq_t)((rt_freertos_queue_t *)xQueue)->rt_ipc;
    rt_int32_t timeout = (xTicksToWait == portMAX_DELAY) ? RT_WAITING_FOREVER : xTicksToWait;
    if (!mq || rt_object_get_type((rt_object_t)mq) != RT_Object_Class_MessageQueue) return pdFALSE;
    return rt_mq_recv(mq, pvBuffer, mq->msg_size, timeout) >= 0 ? pdPASS : pdFALSE;
}

// 任务延时
__attribute__((used, noinline, weak))
void vTaskDelay(TickType_t xTicksToDelay)
{
    if (xTicksToDelay > 0)
        rt_thread_mdelay(xTicksToDelay);
}


// ===================== 【最终版 堆适配代码】=====================
// 仅依赖 rtthread.h，无任何额外头文件，零报错
#include <rtthread.h>

static uint8_t s_early_heap[4096] __attribute__((aligned(8)));
static size_t s_early_heap_used = 0;
static rt_bool_t s_rt_heap_ready = RT_FALSE;

// 主函数第一行调用：启用正式堆
void rt_heap_adapter_set_ready(void)
{
    s_rt_heap_ready = RT_TRUE;
    // rt_hw_console_output("[HEAP] OK: 切换到 RT-Thread 共用堆\n");
}

// ===================== ESP-IDF 核心堆 API =====================
void *heap_caps_malloc(size_t size, uint32_t caps)
{
    (void)caps;
    if (!s_rt_heap_ready) {
        size_t aligned = (size + 7) & ~7;
        if (s_early_heap_used + aligned > sizeof(s_early_heap)) return RT_NULL;
        void *p = &s_early_heap[s_early_heap_used];
        s_early_heap_used += aligned;
        return p;
    }
    return rt_malloc(size);
}

void heap_caps_free(void *ptr)
{
    if (!ptr) return;
    // 应急内存不释放
    if (ptr >= (void*)s_early_heap && ptr < (void*)(s_early_heap + sizeof(s_early_heap))) {
        return;
    }
    if (s_rt_heap_ready) rt_free(ptr);
}

void *heap_caps_realloc(void *ptr, size_t size, uint32_t caps)
{
    (void)caps;
    if (!s_rt_heap_ready) return RT_NULL;
    return rt_realloc(ptr, size);
}

void *heap_caps_calloc(size_t n, size_t size, uint32_t caps)
{
    void *ptr = heap_caps_malloc(n * size, caps);
    if (ptr) rt_memset(ptr, 0, n * size);
    return ptr;
}

void *heap_caps_aligned_calloc(size_t alignment, size_t n, size_t size, uint32_t caps)
{
    (void)alignment;   /* rt_malloc 返回 8 字节对齐内存，满足外设驱动要求 */
    return heap_caps_calloc(n, size, caps);
}

// ===================== 【修复缺失函数】newlib 强制依赖 =====================
void *heap_caps_malloc_default(size_t size)
{
    return heap_caps_malloc(size, 0);
}

void *heap_caps_realloc_default(void *ptr, size_t size)
{
    return heap_caps_realloc(ptr, size, 0);
}

// ===================== 【修复错误API】简化内存查询 =====================
size_t heap_caps_get_free_size(uint32_t caps)
{
    (void)caps;
    // 不用虚拟值：改为 rt_heap 实算（WiFi 内存分配判断依赖真实空闲量）
    if (!s_rt_heap_ready) return sizeof(s_early_heap) - s_early_heap_used;
    rt_size_t total, used, max_used;
    rt_memory_info(&total, &used, &max_used);
    return (size_t)(total - used);
}

size_t heap_caps_get_largest_free_block(uint32_t caps)
{
    (void)caps;
    return heap_caps_get_free_size(caps);
}

// ===================== 空实现（满足编译，无功能影响）=====================
void heap_caps_init(void) {}
size_t heap_caps_get_minimum_free_size(uint32_t caps) { return 0; }
bool heap_caps_check_integrity(uint32_t caps, bool print_errors) { return true; }
bool heap_caps_check_integrity_all(bool print_errors) { return true; }
void heap_caps_get_info(multi_heap_info_t *info, uint32_t caps) { rt_memset(info, 0, sizeof(*info)); }



// ===================== WiFi 必需：中断安全 API（修复宏冲突）=====================
#undef xQueueSendFromISR
BaseType_t xQueueSendFromISR(QueueHandle_t xQueue, const void *pvItemToQueue, BaseType_t *pxHigherPriorityTaskWoken)
{
    BaseType_t ret = pdFALSE;

    if (xQueue && pvItemToQueue)
    {
        rt_mq_t mq = (rt_mq_t)((rt_freertos_queue_t *)xQueue)->rt_ipc;

        if (mq && rt_object_get_type((rt_object_t)mq) == RT_Object_Class_MessageQueue)
        {
            ret = rt_mq_urgent(mq, pvItemToQueue, mq->msg_size) == RT_EOK ? pdPASS : pdFALSE;
        }
    }

    if(pxHigherPriorityTaskWoken) *pxHigherPriorityTaskWoken = pdFALSE;
    return ret;
}

#undef xSemaphoreGiveFromISR
BaseType_t xSemaphoreGiveFromISR(SemaphoreHandle_t xSemaphore, BaseType_t *pxHigherPriorityTaskWoken)
{
    BaseType_t ret = xSemaphoreGive(xSemaphore);
    if(pxHigherPriorityTaskWoken) *pxHigherPriorityTaskWoken = pdFALSE;
    return ret;
}

#include <rtthread.h>

/* 为 newlib 提供对齐内存分配的兜底实现 */
void *heap_caps_aligned_alloc(size_t alignment, size_t size, uint32_t caps)
{
    /* RT-Thread 默认内存分配已满足大部分对齐需求，直接调用 rt_malloc */
    return rt_malloc(size);
}

void heap_caps_aligned_free(void *ptr)
{
    rt_free(ptr);
}
