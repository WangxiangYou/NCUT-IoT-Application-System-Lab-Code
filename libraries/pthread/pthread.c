/*
 * SPDX-FileCopyrightText: 2018-2023 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */

// #include <time.h>
#include <errno.h>
// #include <pthread.h>
#include <string.h>
#include "esp_err.h"
#include "esp_attr.h"
#include "esp_cpu.h"
// #include "sys/queue.h"
// #include "freertos/FreeRTOS.h"
// #include "freertos/task.h"
// #include "freertos/semphr.h"
// #include "soc/soc_memory_layout.h"

// #include "pthread_internal.h"
// #include "esp_pthread.h"

#include "esp_log.h"
#include "port.h"

const static char *TAG = "pthread";

#define  MUTEXATTR_SHARED_MASK 0x0010
#define  MUTEXATTR_TYPE_MASK   0x000f

// const pthread_mutexattr_t pthread_default_mutexattr = PTHREAD_PROCESS_PRIVATE;

/***************** ONCE ******************/
int pthread_once(pthread_once_t *once_control, void (*init_routine)(void))
{
    if (once_control == NULL || init_routine == NULL || !once_control->is_initialized) {
        ESP_LOGE(TAG, "%s: Invalid args!", __FUNCTION__);
        return EINVAL;
    }

    // Check if compare and set was successful
    if (esp_cpu_compare_and_set((volatile uint32_t *)&once_control->init_executed, 0, 1)) {
        ESP_LOGV(TAG, "%s: call init_routine %p", __FUNCTION__, once_control);
        init_routine();
    }

    return 0;
}

/***************** MUTEX ******************/
static int mutexattr_check(const pthread_mutexattr_t *attr)
{
    if (attr->type != PTHREAD_MUTEX_NORMAL &&
        attr->type != PTHREAD_MUTEX_RECURSIVE &&
        attr->type != PTHREAD_MUTEX_ERRORCHECK) {
        return EINVAL;
    }
    return 0;
}

int pthread_mutex_init(pthread_mutex_t *mutex, const pthread_mutexattr_t *attr)
{
    // rt_err_t result;
    // char name[RT_NAME_MAX];
    // static rt_uint16_t pthread_mutex_number = 0;

    // if (!mutex)
    //     return EINVAL;

    // /* build mutex name */
    // rt_snprintf(name, sizeof(name), "pmtx%02d", pthread_mutex_number ++);
    // if (attr == RT_NULL)
    //     mutex->attr = pthread_default_mutexattr;
    // else
    //     mutex->attr = *attr;

    // /* init mutex lock */
    // result = rt_mutex_init(&(mutex->lock), name, RT_IPC_FLAG_PRIO);
    // if (result != RT_EOK)
    //     return EINVAL;

    // /* detach the object from system object container */
    // rt_object_detach(&(mutex->lock.parent.parent));
    // mutex->lock.parent.parent.type = RT_Object_Class_Mutex;

    return 0;
}

int pthread_mutex_destroy(pthread_mutex_t *mutex)
{
    // if (!mutex || mutex->attr == -1)
    //     return EINVAL;

    // /* it's busy */
    // if (mutex->lock.owner != RT_NULL)
    //     return EBUSY;

    // rt_memset(mutex, 0, sizeof(pthread_mutex_t));
    // mutex->attr = -1;

    return 0;
}

int pthread_mutex_lock(pthread_mutex_t *mutex)
{
    // int mtype;
    // rt_err_t result;

    // if (!mutex)
    //     return EINVAL;

    // if (mutex->attr == -1)
    // {
    //     /* init mutex */
    //     pthread_mutex_init(mutex, RT_NULL);
    // }

    // mtype = mutex->attr & MUTEXATTR_TYPE_MASK;
    // rt_enter_critical();
    // if (mutex->lock.owner == rt_thread_self() &&
    //     mtype != PTHREAD_MUTEX_RECURSIVE)
    // {
    //     rt_exit_critical();

    //     return EDEADLK;
    // }
    // rt_exit_critical();

    // result = rt_mutex_take(&(mutex->lock), RT_WAITING_FOREVER);
    // if (result == RT_EOK)
    //     return 0;

    return EINVAL;
}

int pthread_mutex_unlock(pthread_mutex_t *mutex)
{
    // rt_err_t result;

    // if (!mutex)
    //     return EINVAL;
    // if (mutex->attr == -1)
    // {
    //     /* init mutex */
    //     pthread_mutex_init(mutex, RT_NULL);
    // }

    // if (mutex->lock.owner != rt_thread_self())
    // {
    //     int mtype;
    //     mtype = mutex->attr & MUTEXATTR_TYPE_MASK;

    //     /* error check, return EPERM */
    //     if (mtype == PTHREAD_MUTEX_ERRORCHECK)
    //         return EPERM;

    //     /* no thread waiting on this mutex */
    //     if (mutex->lock.owner == RT_NULL)
    //         return 0;
    // }

    // result = rt_mutex_release(&(mutex->lock));
    // if (result == RT_EOK)
    //     return 0;

    return EINVAL;
}

int pthread_mutexattr_init(pthread_mutexattr_t *attr)
{
   if (!attr) {
        return EINVAL;
    }
    memset(attr, 0, sizeof(*attr));
    attr->type = PTHREAD_MUTEX_NORMAL;
    attr->is_initialized = 1;
    return 0;
}

int pthread_mutexattr_destroy(pthread_mutexattr_t *attr)
{
   if (!attr) {
        return EINVAL;
    }
    attr->is_initialized = 0;
    return 0;
}

int pthread_mutexattr_gettype(const pthread_mutexattr_t *attr, int *type)
{
    if (!attr) {
        return EINVAL;
    }
    *type = attr->type;
    return 0;
}

int pthread_mutexattr_settype(pthread_mutexattr_t *attr, int type)
{
     if (!attr) {
        return EINVAL;
    }
    pthread_mutexattr_t tmp_attr = {.type = type};
    int res = mutexattr_check(&tmp_attr);
    if (!res) {
        attr->type = type;
    }
    return res;
}

