#include "esp_netif.h"

// 完全匹配头文件声明，无任何类型冲突
esp_netif_t* esp_netif_create_default_wifi_sta(void) { return NULL; }
void esp_netif_destroy(esp_netif_t *esp_netif) { }
esp_err_t esp_netif_attach_wifi_driver(esp_netif_t *esp_netif, void *wifi_driver) { return ESP_OK; }