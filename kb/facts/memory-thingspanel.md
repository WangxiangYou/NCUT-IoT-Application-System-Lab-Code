# Memory report — ThingsPanel firmware (`IoT_wsn_05_TP`)

**Scope**: this file is about the **currently active** ThingsPanel firmware only.
The ThingsCloud twin is compared in §7; the shared engineering background lives in
`kb/facts/memory-map.md`.

**Measurement**: build of **2026-11-25 15:04**, `scons -j8`, WSL `Ubuntu-RTT-C6`.
Every number below carries that date. An undated number is stale by definition.

**Two kinds of content**: §3 is generated from source by `check_kb.py --update` and fails
the gate when source changes; all other numbers are measured and must be refreshed by hand
after a build.

---

## 1. Linker segment snapshot (2026-11-25 15:04)

| Segment | Used | Region size | % used |
|---|---|---:|---:|
| `iram0_0_seg` | 115 KB | 452112 B | 26.05 % |
| `irom_seg` | 549112 B | 16777184 B | 3.27 % |
| **`dram0_0_seg`** | **443824 B** | 452112 B | **98.17 %** |
| `drom_seg` | 753296 B | 16777184 B | 4.49 % |
| `lp_ram_seg` | 104 B | 16360 B | 0.64 % |

`rtthread.elf`: `text 677000 / data 172940 / bss 1014156`.
`rtthread.bin`: **850048 B**.
**Static headroom: 8288 B** (`452112 − 443824`).

---

## 2. Who actually consumes the 443824 B

The WiFi stack, IDF runtime and reserved regions dominate. Our own application and
components are small — this is the single most useful fact for deciding where to optimise.

Compiled objects of the 14 assembled components + `app_main.c` (2026-11-25):

| Object | text | data | bss |
|---|---:|---:|---:|
| `IoT_wsn_05_TP/app_main.o` | 12889 | 4 | 988 |
| `mqtt_client/mqtt_client.o` | 4914 | 178 | 304 |
| `net_sta/net_sta.o` | 3874 | 0 | 173 |
| `net_port/net_port.o` | 1313 | 0 | 93 |
| `run_log/run_log.o` | 511 | 0 | 56 |
| `run_task/run_task.o` | 576 | 0 | 96 |
| `run_time/run_time.o` | 56 | 0 | 0 |
| 4 × `sensor_*` (ldr / dht11 / pir / chip_temp) | 514 | 0 | 0 |
| 4 × `actuator_*` (servo / relay / fan / ir) | 331 | 0 | 0 |
| **Total (our code)** | **24978** | **182** | **1710** |

**Our static RAM = 1892 B** (data 182 + bss 1710), about **0.43 %** of `dram0_0_seg`.
The remaining ~442 KB is the WiFi/IDF stack, the reserved heap and stack, and IDF hot code.

Reading the table correctly:
- `size` on a `.o` reports the *compiled* contribution. The linked firmware may differ
  slightly after `--gc-sections` and alignment, so do not sum these into `dram0_0_seg`.
- `build/` also contains `net_ap.o` and `net_prov.o` from earlier experimental builds.
  They are **not** in this firmware (not in `components.list`, no symbols in the ELF)
  and are excluded from the table above.
- The 9 `dev_*` instances are 12 B each (108 B total, in `.data`); every sensor/actuator
  component's data/bss is zero because each instance is a const ops table + 12 B handle.

---

## 3. Compile-time configuration (generated — do not edit by hand)

<!-- AUTO:BEGIN tp_config -->
| Kind | Name | Value / size | Source |
|---|---|---|---|
| `macro` | `APP_MQTT_IP` | `0x0AD0A851` | `IoT_wsn_05_TP/app_main.c:29` |
| `macro` | `APP_MQTT_PORT` | `1883` | `IoT_wsn_05_TP/app_main.c:30` |
| `macro` | `APP_MQTT_KEEPALIVE` | `60` | `IoT_wsn_05_TP/app_main.c:34` |
| `macro` | `APP_PUBLISH_PERIOD_MS` | `60000` | `IoT_wsn_05_TP/app_main.c:74` |
| `macro` | `APP_NET_WAIT_MS` | `30000` | `IoT_wsn_05_TP/app_main.c:75` |
| `macro` | `APP_IP_STALE_AFTER` | `3` | `IoT_wsn_05_TP/app_main.c:76` |
| `macro` | `APP_EVT_MIN_INTERVAL_MS` | `60000` | `IoT_wsn_05_TP/app_main.c:77` |
| `macro` | `APP_BACKOFF_MAX_MS` | `30000` | `IoT_wsn_05_TP/app_main.c:78` |
| `macro` | `APP_EVT_QUEUE_LEN` | `8` | `IoT_wsn_05_TP/app_main.c:81` |
| `macro` | `APP_CACHE_MAX_AGE_MS` | `(24u * 3600u * 1000u)` | `IoT_wsn_05_TP/app_main.c:82` |
| `macro` | `APP_FLUSH_INTERVAL_MS` | `5000` | `IoT_wsn_05_TP/app_main.c:83` |
| `macro` | `APP_FLUSH_RETRY` | `2` | `IoT_wsn_05_TP/app_main.c:84` |
| `macro` | `APP_FLUSH_ACK_WAIT_MS` | `1000` | `IoT_wsn_05_TP/app_main.c:85` |
| `macro` | `APP_FLUSH_BACKOFF_MIN_MS` | `15000` | `IoT_wsn_05_TP/app_main.c:86` |
| `macro` | `APP_FLUSH_BACKOFF_MAX_MS` | `60000` | `IoT_wsn_05_TP/app_main.c:87` |
| `buffer` | `s_cmd_topic` | `96` | `IoT_wsn_05_TP/app_main.c:98` |
| `buffer` | `s_cmd_payload` | `192` | `IoT_wsn_05_TP/app_main.c:99` |
| `buffer` | `s_pend_attr` | `128` | `IoT_wsn_05_TP/app_main.c:102` |
| `buffer` | `s_pend_evt` | `APP_EVT_QUEUE_LEN` | `IoT_wsn_05_TP/app_main.c:105` |
| `thread` | `STA_WORKER_PRIO` | `16` | `common/components/net_sta/net_sta.c:44` |
| `thread` | `STA_WORKER_STACK` | `2048` | `common/components/net_sta/net_sta.c:47` |
<!-- AUTO:END tp_config -->

---

## 4. Application buffers (why the 988 B bss exists)

| Symbol | Size | Role |
|---|---:|---|
| `s_cmd_topic[96]` | 96 | staged downlink topic (copy made in frame context) |
| `s_cmd_payload[192]` | 192 | staged downlink payload |
| `s_pend_attr[128]` | 128 | one full attribute snapshot; **overwrite**, not a queue |
| `s_pend_evt[8][64]` | 512 | 8-deep event ring, FIFO order |
| counters / flags / `s_ac_auto_on` | ~60 | bookkeeping |

Rules already encoded in `app_main.c`:
- Attribute is **state** → newest wins; keeping an old snapshot would make the platform
  display a stale value after reconnection.
- Events are **discrete** → FIFO with drop-oldest and a logged drop counter; losing an
  event silently would be worse than losing the newest one.
- Both buffers are 24 h-bounded; a `cache: older than 24h, discarded` line is expected
  after a long outage, not a bug.

Buffer sizes are autogenerated in §3 — changing one updates the table on `check_kb.py --update`.

---

## 5. Heap vs static DRAM (do not confuse them)

| Section | Size | % of `dram0_0_seg` |
|---|---:|---:|
| `.heap` (`__HEAPSIZE__=0x2C000`) | 180224 B | 40.6 % |
| `.iram0.text` (IDF WiFi + kernel hot code) | 117240 B | 26.4 % |
| `.stack` (IDF main task, reserved at link) | 90964 B | 20.5 % |
| `.dram0.bss` | 35352 B | 8.0 % |
| `.dram0.data` | 20028 B | 4.5 % |

- Thread stacks created by `run_task` come **from the heap at runtime**, not from static
  DRAM. Shrinking a runtime stack buys heap, not `dram0_0_seg`.
- `.dram0.dummy` (~117 KB in `rtthread.map`) is a linker fill marker; `size` reporting
  `bss ~1 MB` double-counts it and the flash segments. The linker's own
  `dram0_0_seg: 443824 B` line is authoritative.
- `98.17 %` therefore does **not** mean "about to run out of memory". The real constraint
  is the 8288 B static headroom.

---

## 6. Thread stacks — **field measurement pending**

> **Leave the `—` rows as they are until a real `list_thread` output is pasted.**
> No numbers are copied from the pre-componentisation firmware or from the ThingsCloud twin.

| Firmware | Thread | prio | stack (B) | max used (B) | % | Measured on |
|---|---|---:|---:|---|---|---|
| lab 5 · TP | `net_sta` | 16 | 2048 | — | — | — |
| lab 5 · TP | `tshell` | 20 | system | — | — | — |

`net_sta` is the only user thread. It is created by `run_task` through
`STA_WORKER_PRIO=16` / `STA_WORKER_STACK=2048` (both generated in §3), so its stack is a
**heap allocation**. The 1-tick `10` in `task_cfg_t` is the startup delay, not a period.

Collection procedure (under load):

```
# flash the TP firmware, wait for at least two [APP] attr sent cycles and one command
list_thread
# paste the "max used" column here together with the build date
```

`max used` is a never-falling high-water mark; `stack size` alone is not a sizing input
(DECISIONS D-021).

---

## 7. ThingsPanel vs ThingsCloud twin

| | ThingsPanel (this file) | ThingsCloud twin |
|---|---|---|
| Switch | `using_app_IoT_wsn_05_TP=1` | `using_app_IoT_wsn_05_MQTT=1` |
| Components | same 14 | same 14 |
| `dram0_0_seg` | 443824 B / 98.17 % (2026-11-25) | 443536 B / 98.10 % (2026-11-21) |
| `rtthread.bin` | 850048 B | 847760 B |
| Headroom | 8288 B | 8576 B |

Delta: **+288 B DRAM / +2288 B flash**. It was not itemised — the only application-level
differences are longer topic strings and a differently shaped payload formatter. Treat the
delta as a measurement, not as an explanation.

Both variants have the identical thread set, so one `list_thread` capture covers both.

---

## 8. Flash budget

- Physical flash is **4 MB**; the 16 MB `irom_seg` / `drom_seg` sizes in the linker script
  are address windows, not physical memory.
- Partitions: bootloader 0x0 / table 0x8000 / NVS 0x9000 (24 KB) / phy 0xF000 /
  **factory 0x10000 = 1 MB**.
- `rtthread.bin` 850048 B = **81.06 % of factory**, ~199 KB free.
- `ac_codes.h`'s 16 IR frames (16 × 236 B) are `static const` → `drom_seg` (flash), not DRAM.
  Cutting that table to save DRAM is a known wrong move.

---

## 9. Re-measure after any source change

```bash
# authoritative segment + bin size (force a relink if scons says "up to date")
wsl -d Ubuntu-RTT-C6 -- bash -lc 'cd /home/rtt/rt-thread-5.2.1/bsp/A__TDY_C6_master && \
  rm -f rtthread.elf rtthread.bin && scons -j8 2>&1 | grep -A6 "Memory region"'

# per-section anatomy (JSON)
wsl -d Ubuntu-RTT-C6 -- bash -lc 'cd /home/rtt/rt-thread-5.2.1/bsp/A__TDY_C6_master && \
  python3 kb/tools/_collect_mem.py'

# per-object contribution (takes the object list from components.list)
wsl -d Ubuntu-RTT-C6 -- bash -lc 'export PATH=/usr/bin:/bin:/home/rtt/riscv32-esp-elf/bin; \
  cd /home/rtt/rt-thread-5.2.1/bsp/A__TDY_C6_master && python3 kb/tools/tp_obj_size.py'

# static probe vs recorded baseline
wsl -d Ubuntu-RTT-C6 -- bash -lc 'cd /home/rtt/rt-thread-5.2.1/bsp/A__TDY_C6_master && \
  python3 kb/tools/probe_a.py'
```

After measuring, update §1, §2, §5, §7 and §8 **with the new build date**, then run
`python3 kb/tools/check_kb.py --update` for §3.

---

## 10. Tuning levers, in payoff order

1. `.heap` 176 KB → ~100 KB: measure the runtime peak with `rt_memory_info()` across a
   full connect / publish / replay cycle first. Cutting blind risks real crashes.
2. `.stack` 89 KB → 8–16 KB: identify what backs it (IDF main-task config) before touching.
3. `.iram0.text` (117 KB) partially out: disable IDF WiFi IRAM optimisation; costs speed and
   needs re-validation of timing-sensitive ARP windows.

**Already tried and rejected — do not retry**: moving the ~110 B `wifi_config_t` off the
stack (hit 100.00 %, reverted); shaving bytes out of `.bss` (112 B scale); hoping for PSRAM
(ESP32-C6 has none).

---

## 11. Gate status at the recorded build

```
check_kb.py         [OK] knowledge base consistent with source
gen_msh_doc --check [OK] 手册与源码一致
probe_a.py          PASS  (text 677000 / data 172940 / bss 1014156)
scons -j8           0 warning / 0 error
```
