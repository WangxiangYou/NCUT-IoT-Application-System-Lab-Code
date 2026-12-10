# Glossary and Error Codes

## Terms

| Term | Meaning in this project |
|---|---|
| BSP | `drivers/` + `libraries/` board support code shipped with the RT-Thread 5.2.1 BSP; normally read-only per the project rules |
| `ops` | `struct rt_wlan_dev_ops` function pointer table — official interface, BSP implementation |
| `wlan0` / `wlan1` | registered STA / AP devices; both map to one ESP32-C6 radio, no APSTA |
| frame-level | DHCP/ARP/HTTP implemented directly on 802.11 frames; no lwIP, no socket |
| `EXP3_PRINT` | application print macro wrapping `s_print_mtx`; thread context only |
| `s_mb` / `s_wifi_cmd_mb` | Experiment 3 command mailbox / Experiment 4 independent WiFi **command** mailbox (blocking send, no loss). WiFi events use the mergeable `s_evt_bits` bitmap, not a mailbox (since 2026-11-20) |
| `NVS` | non-volatile credential store (`cfg_store.c` namespace `wifi_cfg`) |
| AUTO block | region between `<!-- AUTO:BEGIN key -->` and `<!-- AUTO:END key -->`; generated/verified by scripts, never hand-edited |
| pit N | numbered pitfall in `EXPERIMENT_NOTES.md`; retrieval layer in `kb/pitfalls/PITFALLS.md` |
| D-xxx | architecture decision in `kb/decisions/DECISIONS.md` |

## RT-Thread error codes

This build has **no `RT_USING_LIBC`**, so `include/klibc/kerrno.h:43-53` (non-POSIX branch) applies.

| Value | Macro | Typical source here |
|---|---|---|
| `0` | `RT_EOK` | success |
| `-1` | `-RT_ERROR` | `rt_wlan_connect()` did not get CONNECT within 10 s; `rt_wlan_disconnect()` timeout; NVS failure |
| `-2` | `-RT_ETIMEOUT` | scan / connect timeout; `rt_mq_recv()` empty |
| **`-3`** | **`-RT_EFULL`** | mailbox/queue full — `rt_mb_send()` when a mailbox (e.g. `s_mb`, `s_wifi_cmd_mb`, 8 slots) overflows |
| `-4` | `-RT_EEMPTY` | `cfg_store_load()` found no credentials |
| `-5` | `-RT_ENOMEM` | framework could not create a completion object |
| `-6` | `-RT_ENOSYS` | unimplemented |
| `-7` | `-RT_EBUSY` | device/state conflict; also `RT_DEVICE_CTRL_CONFIG` with mismatched `bufsz` |
| `-8` | `-RT_EIO` | `_sta_is_null()` — device not registered or mode not set |
| `-9` | `-RT_EINTR` | interrupted |
| `-10` | `-RT_EINVAL` | empty/over-long SSID or password, invalid `rt_wlan_set_mode()` argument |

Note: with `RT_USING_LIBC` defined the same macros map to POSIX errno values (`ENOSPC`, `EBUSY`, ...), so `-3` would mean something else. Always check the branch in `kerrno.h`.

## ESP-IDF error codes

| Value | Meaning |
|---|---|
| `0x101` / `0x102` / `0x103` | `ESP_ERR_NO_MEM` / `INVALID_ARG` / `INVALID_STATE` |
| `0x105` / `0x107` | `NOT_FOUND` / `TIMEOUT` |
| `0x3001`.. | `ESP_ERR_WIFI_NOT_INIT`, `NOT_STARTED`, `NOT_STOPPED`, `IF`, `MODE`, `STATE`, `CONN`, `SSID`, `PASSWORD`, `TIMEOUT`, `NOT_CONNECT` |
| `0x3005` / `0x3006` | `ESP_ERR_WIFI_MODE` / `STATE` — typical when changing mode while WiFi is running |
| `0x300F` | `ESP_ERR_WIFI_NOT_CONNECT` — `esp_wifi_disconnect()` while not connected |

## 802.11 reason codes (serial `[STA] DISCONNECTED reason=N`)

| N | Meaning |
|---|---|
| 2 / 3 / 8 | auth expire / deauth leaving / STA leaving (normal on deliberate disconnect) |
| 4 | assoc expire / inactivity |
| 15 | 4-way handshake timeout — usually a **wrong WPA2 password** |
| 200 | beacon timeout — weak signal or AP disappeared |
| 201 | `NO_AP_FOUND` — often a 5 GHz-only hotspot with a 2.4 GHz-only radio |
| 202 / 203 | auth fail / assoc fail |
| 204 / 205 | handshake timeout / connection fail |
| 210-212 | no AP found within compatible security / authmode threshold / RSSI threshold |

## Abbreviations

`PIR` HC-SR501 motion sensor; `LDR` GL5516 light resistor; `IR05T` IR transceiver module;
`LEDC` ESP32 LED PWM controller; `AP` soft-AP; `STA` station; `NEXT` web provisioning Mode;
`DHCPD` frame-level DHCP server; `msh` RT-Thread shell; `ADR` architecture decision record.
