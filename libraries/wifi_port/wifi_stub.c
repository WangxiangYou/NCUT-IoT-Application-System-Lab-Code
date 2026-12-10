/*
 * WiFi 库依赖空桩实现
 * 仅用于链接通过，无实际功能
 */
#include <stdint.h>
#include <stdlib.h>

// // 1. 缺失的全局变量
// uint32_t g_misc_nvs = 0;    // WiFi库强制依赖的NVS句柄
// int32_t  g_log_level = 3;   // 日志等级（默认INFO）

// // 2. 缺失的NVS初始化/反初始化函数
// void misc_nvs_init(void)
// {
//     // 空实现，RT-Thread使用自己的Flash存储
// }

// void misc_nvs_deinit(void)
// {
//     // 空实现
// }


#include <stdint.h>
#include <stdlib.h>
#include "esp_err.h"

int wps_registrar_process_msg(void) { return 0; }
int wps_registrar_get_msg(void) { return 0; }

// 新增：网络接口初始化（WiFi 必须依赖）
// esp_err_t esp_netif_init(void) {
//     return ESP_OK;
// }

// 新增：创建默认网卡（空桩即可）
// void* esp_netif_create_default_wifi_sta(void) {
//     return (void*)0x1234; // 非空返回值
// }