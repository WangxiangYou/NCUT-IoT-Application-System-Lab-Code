/* 为 libstdc++ 和 libgcc 提供最小 pthread 桩函数 */
/* 注意：pthread 类型已在 sys/_pthreadtypes.h 中定义，不要重复 typedef */
#include <pthread.h>  /* 包含标准 pthread 头文件获取类型定义 */
#include "esp_err.h"

/* ESP-IDF startup.c:318 需要的函数 */
esp_err_t esp_pthread_init(void) { return ESP_OK; }

/* pthread_once - 简单实现，只执行一次 */
int pthread_once(pthread_once_t *once_control, void (*init_routine)(void)) {
    if (!once_control || !init_routine) return -1;
    static volatile int called = 0;
    if (!called) {
        called = 1;
        init_routine();
    }
    return 0;
}

/* pthread_mutex - 空实现桩函数 */
int pthread_mutex_init(pthread_mutex_t *mutex, const pthread_mutexattr_t *attr) { return 0; }
int pthread_mutex_lock(pthread_mutex_t *mutex) { return 0; }
int pthread_mutex_unlock(pthread_mutex_t *mutex) { return 0; }
int pthread_mutex_destroy(pthread_mutex_t *mutex) { return 0; }
int pthread_mutexattr_init(pthread_mutexattr_t *attr) { return 0; }
int pthread_mutexattr_settype(pthread_mutexattr_t *attr, int type) { return 0; }
int pthread_mutexattr_destroy(pthread_mutexattr_t *attr) { return 0; }

/* pthread_cond - 条件变量桩函数 */
int pthread_cond_init(pthread_cond_t *cond, const pthread_condattr_t *attr) { return 0; }
int pthread_cond_wait(pthread_cond_t *cond, pthread_mutex_t *mutex) { return 0; }
int pthread_cond_broadcast(pthread_cond_t *cond) { return 0; }

/* pthread_key - TLS 键桩函数 */
int pthread_key_create(pthread_key_t *key, void (*destructor)(void*)) { return 0; }
int pthread_setspecific(pthread_key_t key, const void *value) { return 0; }
void *pthread_getspecific(pthread_key_t key) { return NULL; }

/* 其他可能需要的桩函数 */
int pthread_setcancelstate(int state, int *oldstate) { return 0; }
