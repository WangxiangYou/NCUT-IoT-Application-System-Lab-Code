#ifndef __ESP_LOG_REDIRECT_H__
#define __ESP_LOG_REDIRECT_H__

#include <rtthread.h>

// 完全替换 ESP-IDF 的日志宏，使其调用 rt_kprintf 而非 printf
#define ESP_LOGE(tag, fmt, ...) rt_kprintf("[E][%s] " fmt "\n", tag, ##__VA_ARGS__)
#define ESP_LOGW(tag, fmt, ...) rt_kprintf("[W][%s] " fmt "\n", tag, ##__VA_ARGS__)
#define ESP_LOGI(tag, fmt, ...) rt_kprintf("[I][%s] " fmt "\n", tag, ##__VA_ARGS__)
#define ESP_LOGD(tag, fmt, ...) /* 空实现 */
#define ESP_LOGV(tag, fmt, ...) /* 空实现 */

// 阻止 ESP-IDF 包含原始的 esp_log.h
#define _ESP_LOG_H_

#endif