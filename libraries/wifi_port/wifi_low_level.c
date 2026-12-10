#include "wifi_low_level.h"
#include <rtdbg.h>

#define DBG_TAG "wifi.ll"

extern int esp_wifi_internal_reg_rxcb(int interface, void (*fn)(void*, uint16_t, void*));
extern void esp_wifi_internal_free_rx_buffer(void *eb);
extern int ic_tx_pkt(int vif_id, void *data, int len);

void esp_wifi_internal_issue_disconnect(int reason)
{
    LOG_W(DBG_TAG, "WiFi disconnected, reason: %d", reason);
}

static wifi_rx_cb_t g_rx_handler = NULL;
static int g_inited = 0;

static void wifi_rx_bridge(void *buffer, uint16_t len, void *eb)
{
    if (g_rx_handler) {
        g_rx_handler(buffer, len, eb);
    } else {
        esp_wifi_internal_free_rx_buffer(eb);
    }
}

int wifi_low_level_init(void)
{
    if (g_inited) return 0;
    
    LOG_I(DBG_TAG, "Registering RX callback...");
    
    int ret = esp_wifi_internal_reg_rxcb(0, wifi_rx_bridge);
    if (ret != 0) {
        LOG_E(DBG_TAG, "Failed to register RX callback: %d", ret);
        return -1;
    }
    
    g_inited = 1;
    LOG_I(DBG_TAG, "Low level init success");
    return 0;
}

int wifi_low_level_tx(void *buffer, uint16_t len)
{
    if (!g_inited) return -1;
    
    int ret = ic_tx_pkt(0, buffer, len);
    if (ret != 0) {
        LOG_W(DBG_TAG, "TX failed: %d", ret);
    } else {
        LOG_D(DBG_TAG, "TX %d bytes", len);
    }
    return ret;
}

void wifi_low_level_register_rx(wifi_rx_cb_t handler)
{
    g_rx_handler = handler;
    LOG_I(DBG_TAG, "RX handler registered: %p", handler);
}
