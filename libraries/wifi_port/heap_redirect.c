#include "esp_heap_caps.h"
#include "esp_err.h"

#include <rtthread.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>

static esp_alloc_failed_hook_t s_failed_alloc_cb;

static void call_failed_hook(size_t size, uint32_t caps, const char *func)
{
    if (size != 0 && s_failed_alloc_cb) {
        s_failed_alloc_cb(size, caps, func);
    }
}

esp_err_t heap_caps_register_failed_alloc_callback(esp_alloc_failed_hook_t callback)
{
    if (callback == RT_NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    s_failed_alloc_cb = callback;
    return ESP_OK;
}

void *heap_caps_malloc(size_t size, uint32_t caps)
{
    void *ptr = rt_malloc(size);

    if (ptr == RT_NULL) {
        call_failed_hook(size, caps, __func__);
    }

    return ptr;
}

void *heap_caps_malloc_default(size_t size)
{
    return heap_caps_malloc(size, MALLOC_CAP_DEFAULT);
}

void *heap_caps_malloc_prefer(size_t size, size_t num, ...)
{
    (void)num;
    return heap_caps_malloc(size, MALLOC_CAP_DEFAULT);
}

void heap_caps_free(void *ptr)
{
    rt_free(ptr);
}

void *heap_caps_realloc(void *ptr, size_t size, uint32_t caps)
{
    void *new_ptr = rt_realloc(ptr, size);

    if (new_ptr == RT_NULL) {
        call_failed_hook(size, caps, __func__);
    }

    return new_ptr;
}

void *heap_caps_realloc_default(void *ptr, size_t size)
{
    return heap_caps_realloc(ptr, size, MALLOC_CAP_DEFAULT);
}

void *heap_caps_realloc_prefer(void *ptr, size_t size, size_t num, ...)
{
    (void)num;
    return heap_caps_realloc(ptr, size, MALLOC_CAP_DEFAULT);
}

void *heap_caps_calloc(size_t n, size_t size, uint32_t caps)
{
    void *ptr = rt_calloc(n, size);

    if (ptr == RT_NULL && n != 0) {
        call_failed_hook(n * size, caps, __func__);
    }

    return ptr;
}

void *heap_caps_calloc_prefer(size_t n, size_t size, size_t num, ...)
{
    (void)num;
    return heap_caps_calloc(n, size, MALLOC_CAP_DEFAULT);
}

void *heap_caps_aligned_alloc(size_t alignment, size_t size, uint32_t caps)
{
    (void)alignment;

    /*
     * First bring-up path: ESP32-C3 has no cache DMA alignment requirement
     * for the basic Wi-Fi control allocations that pass through this shim.
     * Keep this simple until rt_malloc_align availability is normalized.
     */
    return heap_caps_malloc(size, caps);
}

void heap_caps_aligned_free(void *ptr)
{
    heap_caps_free(ptr);
}

void *heap_caps_aligned_calloc(size_t alignment, size_t n, size_t size, uint32_t caps)
{
    size_t total = n * size;
    void *ptr = heap_caps_aligned_alloc(alignment, total, caps);

    if (ptr) {
        memset(ptr, 0, total);
    }

    return ptr;
}

size_t heap_caps_get_free_size(uint32_t caps)
{
    (void)caps;
    return rt_memory_get_free();
}

size_t heap_caps_get_total_size(uint32_t caps)
{
    (void)caps;
    return 0;
}

size_t heap_caps_get_minimum_free_size(uint32_t caps)
{
    return heap_caps_get_free_size(caps);
}

size_t heap_caps_get_largest_free_block(uint32_t caps)
{
    return heap_caps_get_free_size(caps);
}

void heap_caps_get_info(multi_heap_info_t *info, uint32_t caps)
{
    size_t free_size = heap_caps_get_free_size(caps);

    if (info) {
        memset(info, 0, sizeof(*info));
        info->total_free_bytes = free_size;
        info->largest_free_block = free_size;
        info->minimum_free_bytes = free_size;
    }
}

bool heap_caps_check_integrity(uint32_t caps, bool print_errors)
{
    (void)caps;
    (void)print_errors;
    return true;
}

bool heap_caps_check_integrity_all(bool print_errors)
{
    (void)print_errors;
    return true;
}

bool heap_caps_check_integrity_addr(intptr_t addr, bool print_errors)
{
    (void)addr;
    (void)print_errors;
    return true;
}

void heap_caps_malloc_extmem_enable(size_t limit)
{
    (void)limit;
}

void heap_caps_dump(uint32_t caps)
{
    rt_kprintf("heap free: %u\n", (unsigned)heap_caps_get_free_size(caps));
}

void heap_caps_dump_all(void)
{
    heap_caps_dump(MALLOC_CAP_DEFAULT);
}

size_t heap_caps_get_allocated_size(void *ptr)
{
    (void)ptr;
    return 0;
}
