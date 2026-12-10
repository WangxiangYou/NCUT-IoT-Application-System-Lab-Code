# Experiment 4 — AP provisioning (current)

**What this firmware is now:** a hotspot + frame-level HTTP form. It does *not* connect
to an external AP, and it has no mode switch. It exists only to learn an SSID/password
on a device with no keyboard.

Assembled from `applications/IoT_wsn_04/components.list`:

```
net_port   frame dispatch + TX
net_ap     hotspot + frame-level DHCP/ARP server
net_prov   frame-level HTTP form (10.10.0.1)
run_log    logging
run_task   ap_tx thread (heap-allocated stack)
run_time   run_ms / run_elapsed / run_delay_ms
```

Entry: `applications/IoT_wsn_04/app_wifi_main.c` (~100 lines).

## What changed on 2026-11-21

The previous firmware ran **AP / STA / NEXT as three runtime modes of one build**,
switched by the `wmode` msh command. That design had a structural flaw: a firmware
running as STA still contained the AP code path, so `wmode ap` (and the 5-retry
fallback) could drag it back into AP — a P0-class bug.

The component model removes it by construction: `net_ap` and `net_sta` are mutually
exclusive at assembly time (the assembler aborts if both are listed), so a STA firmware
simply contains no AP code.

The entire old implementation — `wifi_app.c` (783 lines: three-mode state machine + RGB
+ power save + RSSI + `wmode`), `wifi_mgr.c`, `wifi_if.c`, `wifi_drv.c`, `cfg_store.c`,
`ap_dhcpd.c`, `net_httpd.c` — is archived in `applications/_archive_20261121/`, along
with its design documents (`实验四设计方案.md`, `WiFi踩坑全集.md`, `线程说明.md`,
`内存占用分析.md`, `文档同步审计.md`, `编程练习任务完成清单.md`,
`WiFi接口环境检查.md`, `探针A基线报告.md`) in `applications/_archive_20261121/docs/`.

## Why provisioning needs two firmwares

ESP32-C6 cannot run AP and STA concurrently on this BSP (`drv_wlan_mode()` exposes a
single mode; there is no APSTA). Therefore:

1. Flash **lab 4** → phone joins `word_esp32` → open `http://10.10.0.1/` → submit form.
2. The serial log prints a ready-to-paste snippet:
   ```
   [PROV]   #define APP_WIFI_SSID     "..."
   [PROV]   #define APP_WIFI_PASSWORD "..."
   ```
3. Paste into `applications/IoT_wsn_05/app_main.c`, flash **lab 5**.

The provisioning firmware deliberately does **not** store credentials in NVS: it will
never act on them (it cannot switch to STA), so saving them would only create a
"why does it still come up as a hotspot after reboot" mystery.

## Fabrication details worth keeping

| Concern | Behaviour |
|---|---|
| DHCP server | 8 leases, gateway `10.10.0.1`, pool `10.10.0.100+`, 24 h |
| Lease / xid endianness | both must be read in **network order** (`net_port_rd32`); a little-endian copy flips the bytes and the phone silently discards the OFFER |
| ARP | replies only when the target protocol address equals `10.10.0.1` |
| RX/TX split | the frame callback only enqueues a descriptor; the `ap_tx` thread builds and sends. Sending inside the WiFi callback re-enters the firmware TX path |
| HTTP | single-connection state machine, streamed request buffer (browsers split POST across segments), URL-decoded SSID (otherwise `%E4%B8%AD` lands in the field) |

## Memory

`dram0_0_seg` 443248 / 452112 = **98.04 %** (2026-11-21 build). Largest of the five
experiments: AP keeps a lease table, a 512 B TX frame and a 384 B POST buffer.
Details and the re-measure procedure: `kb/facts/memory-map.md`.
