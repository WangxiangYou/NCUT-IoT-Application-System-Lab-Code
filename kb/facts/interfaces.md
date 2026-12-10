# API Reference (project-owned)

All application and driver code calls RT-Thread official APIs. ESP-IDF / HAL / LL types must not appear in public headers.
The single include for application code is `applications/common/driver/wsn_drivers.h`.

## 1. Sensor / input drivers

| Module | Init | Read / control | Notes |
|---|---|---|---|
| `drv_hcsr501` (PIR, GPIO21) | `rt_err_t hcsr501_init(void)` | `int hcsr501_get_level(void)` (1=motion), `rt_uint32_t hcsr501_edge_count(void)`, `hcsr501_last_rise_ms/fall_ms/edge_ms(void)`, `rt_err_t hcsr501_wait_event(rt_int32_t ms)` | both-edge IRQ -> semaphore; `ms<0` blocks forever |
| `drv_ldr` (GPIO5 / ADC1_CH5) | `rt_err_t ldr_init(void)` | `rt_err_t ldr_read(ldr_data_t *out)` | `ldr_data_t`: `raw/mv/r_ohm/lux/valid`; 8-sample average |
| `drv_dht11` (GPIO2) | `rt_err_t dht11_init(void)` | `rt_err_t dht11_read(dht11_data_t *out)` | one-wire, worst case 3 s; `temp/humi/raw[5]/valid` |
| `drv_chip_temp` | `rt_err_t chip_temp_init(void)` | `rt_err_t chip_temp_read(float *celsius)` | die temperature, -10..80 C, +/-1 C |

## 2. Actuator / output drivers

| Module | Init | Control | Notes |
|---|---|---|---|
| `drv_servo` (GPIO15) | `rt_err_t servo_init(void)` | `rt_err_t servo_set_angle(int angle)` (0..180), `int servo_get_angle(void)`, `rt_uint32_t servo_get_pulse(void)` | PWM device `servo`, 50 Hz, pulse 500..2500 us, boot position 90 |
| `drv_relay` (GPIO10) | `rt_err_t relay_init(void)` | `rt_err_t relay_set(rt_bool_t on)`, `rt_bool_t relay_get(void)` | `RELAY_ACTIVE_LEVEL=0`; default OFF |
| `drv_fan` (GPIO20) | `rt_err_t fan_init(void)` | `rt_err_t fan_set_duty(rt_uint8_t percent)` (0..100), `rt_uint8_t fan_get_duty(void)`, `rt_err_t fan_off(void)` | 25 kHz; duty 1..11 auto-raised to 12 (start threshold) |
| `drv_irtrans` (UART1) | `rt_err_t irtrans_init(void)` | `rt_err_t irtrans_send(const rt_uint8_t *frame, rt_size_t len)`, `rt_err_t irtrans_send_frame(const rt_uint8_t frame[236])` | write-only; `F1` reply cannot be received; `sent OK` only means bytes written |

`common/ac_codes.h`: 16 static IR frames, `AC_CODE_COUNT=16`, each `{alias, name, data[236]}`.
Because it contains `static` definitions, **exactly one `.c` per firmware may include it** (currently `common/thread/exp3_cmd.c`).

## 2b. On-board RGB LED (experiment 4 programming exercise)

Header: `applications/common/driver/drv_rgb.h`, implementation `drv_rgb.c`. Compiled **only** in the
Experiment 4 branch (`SConscript` `_exp3_common`), so Experiment 3 is unaffected; it is not
included by `wsn_drivers.h`.

```c
rt_err_t rgb_init(void);                  /* configure GPIO8, LED off, call once */
void     rgb_off(void);                   /* clear cached level and turn off */
void     rgb_show_client_count(int n);    /* 0=red, 1=green, >=2=blue, brightness 30 */
```

`RGB_LED_PIN=8`, `RGB_LED_BRIGHTNESS=30`. Bit-bang GRB timing from `01_blink_LED/blink.TXT`
(user-verified). `gpio_config/gpio_set_level` are a documented local exception confined to
the `.c`; the public header exposes only RT-Thread types.

## 3. Reusable experiment-3 skeleton

Header: `applications/common/thread/exp3_core.h`.

```c
rt_err_t exp3_core_start(void);   /* init IPC + drivers, create 5 user threads, no main() */
```

`applications/common/config/exp3_cfg.h` supplies the shared objects and macros:
`s_evt` (event), `s_mq` (16 B x 8), `s_mb` (4 B x 8), `s_state_mtx`, `s_ir_mtx`, `s_print_mtx`,
`g_state`, `g_report_period_ms`, `g_relay_test`.
Command word: `CMD_PACK(type,val)` / `CMD_TYPE(w)` / `CMD_VAL(w)`; types `CMD_SERVO=1`, `CMD_FAN=2`, `CMD_IR=3`, `CMD_RELAY_TEST=4`.
Print macro `EXP3_PRINT(...)` serialises output via `s_print_mtx` — **thread context only**, never from an ISR or IDF event callback.

## 4. WiFi layer (experiment 4)

Application calls `wifi_drv_*`, which calls official `rt_wlan_*`. It never calls `drivers/drv_wifi.c` directly.
Official `rt_wlan_dev_*()` forwards through `rt_device_control()` into `struct rt_wlan_dev_ops ops` implemented by the BSP — see `kb/official-docs/RT-THREAD.md`.

| Layer | Functions | File |
|---|---|---|
| App state machine | `wifi_app_init`, `wifi_app_poll`, `wifi_app_on_evt`, `wifi_app_request_mode`, `wifi_app_status`, `wifi_app_clear_cred`, `wifi_app_set_cred`, `wifi_app_help` | `common/thread/wifi_app.c/.h` |
| Thread / mailbox | `wifi_mgr_start`, `wifi_mgr_post_evt`, `wifi_mgr_post_cmd`, `wifi_mgr_post_cred` | `common/thread/wifi_mgr.c/.h` |
| Wrapper | `wifi_drv_init`, `wifi_drv_ap_start`, `wifi_drv_ap_stop`, `wifi_drv_sta_connect`, `wifi_drv_sta_disconnect`, `wifi_drv_get_ap_mac`, `wifi_drv_sta_is_connected` | `common/driver/wifi_drv.c/.h` |
| Credentials | `cfg_store_save`, `cfg_store_load`, `cfg_store_clear`, `cfg_store_exist` | `common/driver/cfg_store.c/.h` |
| Frame servers | `ap_dhcpd_init`, `ap_dhcpd_rx`, `httpd_init`, `ap_http_rx` | `common/driver/ap_dhcpd.c`, `net_httpd.c` |

## 5. msh commands in the current firmware

<!-- AUTO:BEGIN commands -->
| Command | Source | In ELF |
|---|---|---|
<!-- AUTO:END commands -->

Full manual (auto-generated tables + hand-written details): `msh_doc/MSH命令手册.md`.
Rule: the command name is the first argument of `MSH_CMD_EXPORT(func, desc)`; use `MSH_CMD_EXPORT_ALIAS` for aliases. See `kb/glossary.md` for error codes.

## 6. Network interfaces (2026-11-21, replaces `wifi_if`)

**`wifi_if.h` / `wifi_if.c` are retired** — archived at
`applications/_archive_20261121/`. They exposed STA-only entry points but started
`wifi_mgr` in AP mode, so every caller silently inherited the whole three-mode
state machine. Network capability is now three separately-assembled components
whose interface lives in `common/iface/dev_net.h`:

| Component | `dev_t` instance | Owns BSP weak symbol | Scope |
|---|---|---|---|
| `net_port` | — | `sta_netif_rx` | frame dispatch, TX, L3 channel, byte-order/checksum helpers |
| `net_sta` | `dev_sta` | — | associate -> DHCP -> ARP -> up |
| `net_ap` | `dev_ap` | `ap_dhcpd_rx` | hotspot + frame-level DHCP/ARP server |
| `net_prov` | — | `ap_http_rx` | frame-level HTTP provisioning form |

```c
/* dev_net.h — the only header an application needs */
rt_err_t net_init(const dev_handle_t *d);                       /* once */
rt_err_t net_open(const dev_handle_t *d, const char *ssid, const char *pwd);
rt_err_t net_close(const dev_handle_t *d);
rt_err_t net_status(const dev_handle_t *d, net_status_t *out);  /* non-blocking */
rt_err_t net_reconnect(const dev_handle_t *d);                  /* STA only */

/* net_prov.c provides this; not assembling net_prov makes the call fail to link */
rt_err_t net_prov_start(net_prov_cb_t cb);
```

Semantics:
- `net_sta` and `net_ap` are **mutually exclusive**; the assembler aborts the build
  if both appear in `components.list` (single-mode BSP, no APSTA).
- `net_open()` always tears down an existing link first. The old `wifi_if` returned
  "already in STA mode" and silently ignored new credentials.
- `net_status().ip` carries a real address: `net_sta` performs DHCP itself and
  publishes `{ip, gw, gw_mac}` to `net_port_set_l3()`; `mqtt_client` reads it via
  `net_port_get_l3()` and therefore does not depend on `net_sta`.
- Credentials have exactly one path: the arguments of `net_open()`. The old design
  had three sources (macro / NVS / function argument) with implicit priority.
- `net_port` owns `sta_netif_rx` (the BSP weak symbol) and dispatches by
  EtherType -> IP protocol -> destination port. `NET_PORT_ANY_PORT` is allowed so a
  consumer can filter itself (TCP local ports change on every reconnect).
- RGB and print-lock stubs are gone: `indicator_rgb` / `run_log` are components now,
  and a firmware that does not assemble them simply does not reference them.

## 6b. MQTT service (`svc_mqtt.h`)

Third interface family: neither a device (no pins) nor a runtime facility (no
threads/IPC) — an application protocol running over a network device.

```c
rt_err_t mqtt_init(const mqtt_cfg_t *cfg);
rt_err_t mqtt_set_downlink_cb(mqtt_down_fn cb);
rt_err_t mqtt_connect(void);      /* blocking: TCP + CONNACK, -RT_EIO = no L3 */
rt_err_t mqtt_publish(const char *topic, const char *payload);   /* QoS0 */
rt_err_t mqtt_poll(void);         /* per-loop: ACKs, downlink, keepalive */
rt_bool_t mqtt_is_up(void);
void      mqtt_get_diag(mqtt_diag_t *out);   /* rx_tcp / rx_mismatch / fails */
```

- Depends on `net_port` only; never on `net_sta`.
- Creates no thread: `connect`/`publish` block, `poll` does not.
- `rx_mismatch` counts frames whose IP matched but destination port did not —
  the signature of reusing a local port after reconnect.

## 7. IPC / thread-framework hardening hooks (2026-11-20)

Four small interfaces added to break cross-thread coupling without new threads/IPC objects:

| Symbol | File | Purpose |
|---|---|---|
| `rt_err_t ldr_reconfigure(void)` | `common/driver/drv_ldr.c/.h` (in `wsn_drivers.h`) | Re-issues `rt_adc_enable()` so the ADC channel attenuation/pull is rewritten after WiFi PHY calibration. Shared `s_mtx` with `ldr_read()`. |
| `wifi_mode_t wifi_app_get_mode(void)` | `common/thread/wifi_app.c/.h` | Live current-mode getter; backs `wifi_if_status()` so it never goes stale on internal retry→AP. |
| `void wifi_mode_changed_notify(void)` | weak no-op in `wifi_app.c`; strong impl in `exp3_core.c` | On each successful `mode_start()` sets `EVT_WIFI_MODE` in `s_evt`; MQTT (no `exp3_core`) uses the weak no-op. |
| `EVT_WIFI_MODE` (`1<<2`) | `common/config/exp3_cfg.h` | Event bit that wakes `relay_evt` (200 ms timeout) to call `ldr_reconfigure()`. Independent of `EVT_PIR`/`EVT_ENV` used by `display`. |

`wifi_mgr.c` IPC split: command mailbox `s_wifi_cmd_mb` (blocking send, no loss) + atomic event bitmap `s_evt_bits` (mergeable) + 2-slot credential buffer. No `s_wifi_mb`/`WM_MSG_EVT` any more.
