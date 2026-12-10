# Capability boundaries (current facts)

Source of truth: source tree, ELF, `sdkconfig`, `rtconfig.h`, measured linker map.
This file absorbs the capability conclusions that used to live in `SKILL.md`.
It answers **what the firmware can / cannot do now**, not how to work.

## WLAN / network stack

| Item | Current state | Evidence |
|---|---|---|
| RT-Thread WLAN framework | Present: 13 files under `components/drivers/wlan/`; `wlan0` (STA) + `wlan1` (AP); 22 ops entries | `rtconfig.h`, `nm rtthread.elf | grep rt_wlan_*` |
| lwIP / socket / SAL | **Not enabled**. Four WiFi macro groups in `rtconfig.h` are deliberately commented out (restoring them breaks linking: `rt_work_submit`, `ipaddr_ntoa`) | `rtconfig.h`; build log |
| Upper layer | Frame-level DHCP / ARP / HTTP implemented in `ap_dhcpd.c` / `net_httpd.c`; TX uses `esp_wifi_internal_tx()` as a documented exception (`ops->wlan_send_raw_frame` absent) | source + `EXPERIMENT_NOTES.md` pit 39 |
| Mode | BSP is single-mode (STA or AP, no APSTA). Three modes are one firmware with state switching | `drivers/drv_wifi.c` `drv_wlan_mode()` |
| `wifi` msh name | Occupied by official `dev_wlan_cmd.c`; own command is `wmode` | ELF `__fsym_wifi` / `__fsym_wmode` |
| Credentials | Lab 5: hard-coded in `applications/IoT_wsn_05/app_main.c` (`APP_WIFI_SSID` / `APP_WIFI_PASSWORD`) and handed to `net_open()`. The old macro/NVS split (`wifi_cfg.h` + `cfg_store.c`, "run `wmode clear` after changing macros") retired together with the archived WiFi stack — credentials now have exactly one path, the `net_open()` argument | source |
| Radio band | ESP32-C6 is **2.4 GHz only**; no software setting can select 5 GHz | `soc_caps.h`, `wifi_cfg.h` channel 1–13 |
| Frame RX | `esp_wifi_internal_reg_rxcb()` on both interfaces; host must call `esp_wifi_internal_free_rx_buffer(eb)` or firmware RX buffers leak | `drivers/drv_wifi.c` |
| **Security profile (2026-11-18)** | **WPA2-PSK only**. WPA3-SAE / OWE / WPS / EAP enterprise source files and compile macros were removed from `libraries/SConscript`; `espnow` / `smartconfig` / `wapi` link entries cleaned (zero actual saving); `mesh` retained because `libnet80211` calls `mesh_sta_auth_expire_time` | `libraries/SConscript`; measured ELF; ESP-IDF Wi-Fi Security docs |

### WPA2-only trim: current scope and risk

Removed: `sae.c`, `dragonfly.c`, `esp_wpa3.c`, `esp_owe.c`, `esp_wps.c`, all `wps/*`,
`eap_peer/*`, `eap_common/*`; macros `CONFIG_WPA3_SAE`, `CONFIG_OWE_STA`, `CONFIG_WPS`,
`EAP_*`, `USE_WPS_TASK`, `IEEE8021X_EAPOL`. Kept: `CONFIG_IEEE80211W` (PMF), WPA2 AP/STA
auth files, `wpa_common.c`, `rsn_supp/*`, `ccmp/aes-ccm/sha*x-prf/crypto_ops`.

Consequences (based on ESP-IDF Wi-Fi Security / Security and Roaming docs, checked 2026-11-18):

- WPA3-Personal / SAE-only networks: cannot connect; WPA3 side of a WPA2/WPA3 transition AP unavailable.
- WPA2/WPA3 mixed AP **can still use the WPA2 side** if the AP allows WPA2; a WPA3-only or
  transition-disable network will fail.
- OWE-only / OWE-transition networks: unsupported. Ordinary Open networks remain usable.
- WPS PBC/PIN: unsupported; this does **not** affect the project's own HTTP provisioning (`wmode next`).
- WPA2/WPA3 Enterprise (802.1X/EAP): unsupported; only PSK networks are supported.
- Runtime evidence for the current `word_phone` hotspot's security mode is not yet available;
  treat WPA2 STA/AP connection as **pending field verification**.

Measured saving: `rtthread.bin` 975728 -> **871728 B** (-104000 B, factory 93.05% -> 83.14%);
DRAM 452000 -> **449712 B** (headroom 112 -> **2400 B**); 0 warning / 0 error.
(The later 2026-11-18 thread-stack trim moved the tree to `rtthread.bin` 871712 B and
`dram0_0_seg` 449456 B / 99.41 %, headroom 2656 B; the 2026-11-19 common refactor moved it to
872832 B and 449760 B / 99.48 %, headroom 2352 B — see `memory-map.md`.)

## BSP `ops` gaps (official interface is only a forwarder)

`rt_wlan_*` → `rt_wlan_dev_*()` → `ops->wlan_xxx` → `drivers/drv_wifi.c`.
An empty `ops` entry makes the official API return success while doing nothing.
22 entries total; **13 are stubs** returning `RT_EOK` / `0` / `-RT_EINVAL`.

Already fixed in the 2026-11-13 port (pit 49): `ap_stop`, `wifi_init_sta/softap`,
`drv_wlan_mode()` NONE state, disconnect callback, duplicate `drv_wlan_init()` guard
(`s_wifi_hw_inited`). Remaining notable stubs:

| Stub | Current behaviour | Consequence / workaround |
|---|---|---|
| `drv_wlan_get_rssi` (line ~620) | `return 0` | official `wifi status` always prints `RSSI: 0`; app reads via `esp_wifi_sta_get_rssi()` |
| `drv_wlan_get_mac` | `return RT_EOK`, **does not fill mac[]** | caller receives uninitialised buffer on apparent success; app uses `esp_wifi_get_mac()` |
| `drv_wlan_set/get_powersave` (625/630) | `RT_EOK` / `0` | `rt_wlan_set_powersave()` is a no-op; app uses `esp_wifi_set_ps/get_ps()` |
| `ap_deauth`, `cfg_promisc`, `set/get_channel`, `set/get_country`, `set_mac`, `recv` | stub / `-RT_EINVAL` | unsupported; `cfg_filter` is honest (`-RT_EINVAL`) |
| `send` | `esp_wifi_internal_tx()` | real implementation; frame-level TX exception |

Rule: when an official WiFi API appears to do nothing, read the corresponding `ops` function body first.
Filling remaining stubs requires **fresh authorization** to modify `drivers/`.

## Power save

- `esp_wifi_set_ps()` / `esp_wifi_get_ps()` are the working path (wrapper `wifi_drv_set_ps/get_ps/apply_ps`).
- Levels map 1:1 to `wifi_ps_type_t`: `0=none`, `1=min_modem`, `2=max_modem`.
- **STA only**: calling PS in AP mode has no effect; `wmode ps` rejects AP with a message.
- At boot `esp_wifi` may not be ready (`0x3001`), so the chosen level is stored and re-applied on `STA_CONNECTED`.
- `wmode ps [none|min|max]` prints request / return / **readback**; readback is the proof of effect.
- Current hardware current-draw measurement not yet taken (no meter); ping/RTT comparison is the software-side proxy.

## RGB / LED

- WS2812B on GPIO8 **must** use RMT (`led_strip` in `common/drv_rgb.c`).
- Bare GPIO `nop` bit-banging fails under RT-Thread scheduling (24 bits all decoded as 1 → constant white, pit 51).
- API: `rgb_show_client_count()` (AP/NEXT: 0=red, 1=green, ≥2=blue) and
  `rgb_show_rssi()` (STA: green brightness = signal strength; ≥-50 dBm full, ≤-90 floor).
- The two display caches are mutually invalidated: one LED, two semantics.

## Memory

- See `kb/facts/memory-map.md` for the current segment snapshot and levers.
- HP SRAM is 99.48 % full (2352 B static headroom after the 2026-11-18 trims, the 2026-11-19 common refactor and the 2026-11-20 IPC hardening; it was 112 B before the WPA2-only trim).
- WiFi query structs (`wifi_sta_list_t` ~124 B, `wifi_client_t[4]` 32 B) must stay on the thread stack.
- ESP32-C6 has **no PSRAM**; light sleep / tickless PM is not enabled (`CONFIG_PM_ENABLE` not set).

## Mesh / BLE (do not re-investigate from scratch)

- **ESP-MESH classic**: headers `esp_mesh.h` and `libmesh.a` are present, but with `--gc-sections`
  essentially all mesh objects are discarded; current ELF keeps only `mesh_parent.o` two input
  sections (~68 B). Removing `'mesh'` from `libraries/SConscript` **does not link**:
  `libnet80211` references `mesh_sta_auth_expire_time` (`undefined reference`). Keep `mesh`.
  Do not chase the old "226 KB" estimate — it counted `Discarded input sections` (pit 54).
- **esp-mesh-lite**: zero hits in the tree; pure-IDF component, would need a `wifi_port` adapter.
  It is a memory **addition**, not an optimisation; multi-credential provisioning is a prerequisite.
- **Bluetooth / BLE**: silicon capability bits exist (`SOC_BT_SUPPORTED`, `SOC_BLE_50_SUPPORTED`),
  base-band `libbtbb.a` exists, but no controller library, no Host stack, no GAP/GATT headers,
  no `CONFIG_BT_ENABLED`. `SOC_*` is a capability bit, not a feature switch.
  Alternative: UART Bluetooth module (HC-08 / JDY-23) or an external USB HCI dongle with a port.
- ESP32 family band note: ESP32 / S2 / S3 / C3 / C6 / H2 are 2.4 GHz only;
  only C5 is dual-band; P4 has no WiFi.

## Extension (4) current behaviour

| Feature | Implementation | Verification |
|---|---|---|
| AP client list | `esp_wifi_ap_get_sta_list()` via `wifi_drv_ap_get_clients()` | `wmode status` prints MAC + RSSI + `events=N, sta_list.num=M` cross-check |
| STA RSSI | `esp_wifi_sta_get_rssi()`, sampled every 2 s in `wifi_app_poll()` | RGB green brightness; `wmode status` prints dBm |
| Power save | `esp_wifi_set_ps/get_ps()` via `wifi_drv_*` | `wmode ps` request / ret / readback; STA only |

Rationale for not implementing "multi-AP auto select": single credential model
(one macro pair + one NVS record) gives an empty candidate set; a real implementation
needs an NVS schema change and a new provisioning flow.
