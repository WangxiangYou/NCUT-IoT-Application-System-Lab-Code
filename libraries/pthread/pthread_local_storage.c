/*
 * SPDX-FileCopyrightText: 2017-2022 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <errno.h>
// #include <pthread.h>
// #include <string.h>
#include "esp_err.h"
#include "esp_log.h"
// #include "freertos/FreeRTOS.h"
// #include "freertos/task.h"
// #include "sys/lock.h"
// #include "sys/queue.h"
#include "port.h"
// #include "pthread_internal.h"

// _pthread_key_data_t _thread_keys[PTHREAD_KEY_MAX];

int pthread_key_create(pthread_key_t *key, void (*destructor)(void*))
{
    // rt_uint32_t index;

    // rt_enter_critical();
    // for (index = 0; index < PTHREAD_KEY_MAX; index ++)
    // {
    //     if (_thread_keys[index].is_used == 0)
    //     {
    //         _thread_keys[index].is_used = 1;
    //         _thread_keys[index].destructor = destructor;

    //         *key = index;

    //         rt_exit_critical();

    //         return 0;
    //     }
    // }

    // rt_exit_critical();

    return EAGAIN;
}

int pthread_key_delete(pthread_key_t key)
{
    // if (key >= PTHREAD_KEY_MAX)
    //     return EINVAL;

    // rt_enter_critical();
    // _thread_keys[key].is_used = 0;
    // _thread_keys[key].destructor = 0;
    // rt_exit_critical();

    return 0;
}

void *pthread_getspecific(pthread_key_t key)
{
    // struct _pthread_data* ptd;

    // if (rt_thread_self() == NULL) return NULL;

    // /* get pthread data from user data of thread */
    // ptd = (_pthread_data_t *)rt_thread_self()->pthread_data;
    // RT_ASSERT(ptd != NULL);

    // if (ptd->tls == NULL)
    //     return NULL;

    // if ((key < PTHREAD_KEY_MAX) && (_thread_keys[key].is_used))
    //     return ptd->tls[key];

    return NULL;
}

int pthread_setspecific(pthread_key_t key, const void *value)
{
    // struct _pthread_data* ptd;

    // if (rt_thread_self() == NULL) return EINVAL;

    // /* get pthread data from user data of thread */
    // ptd = (_pthread_data_t *)rt_thread_self()->pthread_data;
    // RT_ASSERT(ptd != NULL);

    // /* check tls area */
    // if (ptd->tls == NULL)
    // {
    //     ptd->tls = (void**)rt_malloc(sizeof(void*) * PTHREAD_KEY_MAX);
    // }

    // if ((key < PTHREAD_KEY_MAX) && _thread_keys[key].is_used)
    // {
    //     ptd->tls[key] = (void *)value;

    //     return 0;
    // }

    return EINVAL;
}

/* Hook function to force linking this file */
void pthread_include_pthread_local_storage_impl(void)
{
}
