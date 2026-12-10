# ESP-IDF Official Documentation (v5.4.1, ESP32-C6)

## Online sources

| Source | URL |
|---|---|
| Wi-Fi API Reference | `https://docs.espressif.com/projects/esp-idf/en/v5.4.1/esp32c6/api-reference/network/esp_wifi.html` |
| Wi-Fi Driver programming guide | `https://docs.espressif.com/projects/esp-idf/en/v5.4.1/esp32c6/api-guides/wifi.html` |

The API Reference page is mostly a signature list; **function-specific `Attention` / `Returns` detail is in the local Doxygen headers** (below), which are the authoritative source in this project.

## Local authoritative headers

| Item | Path (project root `bsp/A__TDY_C6_master`) |
|---|---|
| `esp_wifi_connect()` declaration + returns | `libraries/esp_wifi/include/esp_wifi.h:404` (comments `:395-403`) |
| `esp_wifi_disconnect()` | `esp_wifi.h:415` (comments `:406-414`) |
| `esp_wifi_set_mode()` | `esp_wifi.h:326` (comments `:312-325`) |
| `esp_wifi_start()` | `esp_wifi.h:355` (comments `:340-354`) |
| `esp_wifi_stop()` | `esp_wifi.h:368` (comments `:357-367`) |
| `wifi_mode_t` (`WIFI_MODE_NULL=0`, STA, AP, APSTA, NAN) | `libraries/esp_wifi/include/esp_wifi_types.h:20-27` |
| 802.11 reason codes | `esp_wifi_types.h:80-139` |
| Prebuilt implementation of `esp_wifi_connect()` | `libraries/esp_wifi/lib/esp32c6/libnet80211.a` -> `ieee80211_api.o` (`nm`: `T esp_wifi_connect`, linked at `0x42027768`) |

## Official lifecycle (Wi-Fi Driver guide)

```
init -> configure (esp_wifi_set_mode + set_config) -> esp_wifi_start()
     -> WIFI_EVENT_STA_START / WIFI_EVENT_AP_START -> esp_wifi_connect()
     -> WIFI_EVENT_STA_CONNECTED -> DHCP / IP_EVENT_STA_GOT_IP

Deinit order: esp_wifi_disconnect() -> esp_wifi_stop() -> esp_wifi_deinit()
```

Key facts used by the 2026-11-13 port fix:

- `esp_wifi_set_mode()` only sets the mode; `esp_wifi_start()` creates the STA/AP control blocks **according to the current mode**.
- `esp_wifi_start()` is idempotent when already started and **does not re-emit** `STA_START` / `AP_START`. Switching from STA back to AP therefore requires `stop()` first.
- `esp_wifi_stop()` in `WIFI_MODE_AP` stops the soft-AP and frees its control block; it emits `WIFI_EVENT_AP_STOP` (the BSP event handler already forwards this to `RT_WLAN_DEV_EVT_AP_STOP`, so do not report it twice).
- `esp_wifi_disconnect()` returns `ESP_ERR_WIFI_NOT_INIT` / `ESP_ERR_WIFI_NOT_STARTED` when not usable. Wrapping it in `ESP_ERROR_CHECK()` aborts the firmware — use tolerant handling.
- The guide places reconnect policy in the application (Disconnect Phase), which is why the BSP should only report events.
- `WIFI_EVENT_WIFI_READY` is never generated; ignore it.

## Error codes

`esp_err_t` WiFi codes are `0x3000`-based; `esp_err_t` generic codes are `0x100`-based. See `kb/glossary.md` for the full table used in this project, and `esp_wifi_types.h` for the 802.11 reason codes (201 NO_AP_FOUND, 15/204 handshake timeout, 202 auth fail, ...).
