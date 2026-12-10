#include <rtthread.h>
#include <FreeRTOS.h>
#include <task.h>

// 禁用调试输出
#undef TLS_DEBUG

// 存储 TLS 数据的结构
typedef struct {
    void *pointers[configNUM_THREAD_LOCAL_STORAGE_POINTERS];
    TaskHookFunction_t delete_callbacks[configNUM_THREAD_LOCAL_STORAGE_POINTERS];
} rt_thread_tls_t;

// 获取线程的 TLS 结构
static rt_thread_tls_t *get_thread_tls(TaskHandle_t xTask)
{
    rt_thread_t thread;
    
    if (xTask == NULL) {
        thread = rt_thread_self();
    } else {
        // 在 RT-Thread 中，TaskHandle_t 实际上就是 rt_thread_t
        thread = (rt_thread_t)xTask;
    }
    
    if (thread == NULL) {
        return NULL;
    }
    
    // 使用线程的用户数据字段存储 TLS 结构
    if (thread->user_data == NULL) {
        thread->user_data = rt_calloc(1, sizeof(rt_thread_tls_t));
        if (thread->user_data == NULL) {
            return NULL;
        }
    }
    
    return (rt_thread_tls_t *)thread->user_data;
}

// 修正的 TLS 函数实现
void *pvTaskGetThreadLocalStoragePointer(TaskHandle_t xTask, BaseType_t xIndex)
{
    if (xIndex < 0 || xIndex >= configNUM_THREAD_LOCAL_STORAGE_POINTERS) {
        return NULL;
    }
    
    rt_thread_tls_t *tls = get_thread_tls(xTask);
    if (tls == NULL) {
        return NULL;
    }
    
    return tls->pointers[xIndex];
}

void vTaskSetThreadLocalStoragePointer(TaskHandle_t xTask, BaseType_t xIndex, void *pvValue)
{
    if (xIndex < 0 || xIndex >= configNUM_THREAD_LOCAL_STORAGE_POINTERS) {
        return;
    }
    
    rt_thread_tls_t *tls = get_thread_tls(xTask);
    if (tls == NULL) {
        return;
    }
    
    tls->pointers[xIndex] = pvValue;
}

void vTaskSetThreadLocalStoragePointerAndDelCallback(
    TaskHandle_t xTask, 
    BaseType_t xIndex, 
    void *pvValue,
    TlsDeleteCallbackFunction_t pvDelCallback)
{
    if (xIndex < 0 || xIndex >= configNUM_THREAD_LOCAL_STORAGE_POINTERS) {
        return;
    }
    
    rt_thread_tls_t *tls = get_thread_tls(xTask);
    if (tls == NULL) {
        return;
    }
    
    // 调用旧值的删除回调（如果有）
    if (tls->pointers[xIndex] != NULL && tls->delete_callbacks[xIndex] != NULL) {
        tls->delete_callbacks[xIndex](xIndex, tls->pointers[xIndex]);
    }
    
    // 设置新值和新回调
    tls->pointers[xIndex] = pvValue;
    tls->delete_callbacks[xIndex] = pvDelCallback;
}