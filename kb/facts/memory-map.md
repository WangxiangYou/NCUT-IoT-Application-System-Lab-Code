# Memory map

Source: `scons -j8` linker output, `rtthread.map`, `riscv32-esp-elf-nm -S --size-sort rtthread.elf`,
`kb/tools/_collect_mem.py`. Everything here is measured, not estimated.

For a component-by-component account of the **active ThingsPanel firmware**, including
per-object sizes, application buffers and the (still empty) thread-watermark table, see
`kb/facts/memory-thingspanel.md`.

This file has two kinds of content: a **generated** block (§2, experiment structure) that
`check_kb.py` keeps in sync, and **hand-written** numbers that must be refreshed whenever a
build is recorded. Every table below names the build date it came from — an undated number
is a stale number.

---

## 1. Segment snapshot — lab 5 (ThingsPanel variant), build 2026-11-25 15:04

| Segment | Used | Size | % |
|---|---|---|---|
| `iram0_0_seg` | 115 KB | 452112 B | 26.05 % |
| `irom_seg` | 549112 B | 16777184 B | 3.27 % |
| `dram0_0_seg` | **443824 B** | 452112 B | **98.17 %** |
| `drom_seg` | 753296 B | 16777184 B | 4.49 % |
| `lp_ram_seg` | 104 B | 16360 B | 0.64 % |

`rtthread.elf`: `text 677000 / data 172940 / bss 1014156`.
`rtthread.bin`: **850048 B**.
Static headroom: **8288 B**.

Same firmware family as the 2026-11-21 snapshot (443536 B / 847760 B / 8576 B headroom).
The delta is +288 B DRAM / +2288 B flash; it was **not itemised** — the only app-level
differences are the longer ThingsPanel topic strings and the 4-key payload formatter, so
treat "288 B" as a measurement, not as an explanation.

Offline store-and-forward cache (`app_main.c`, 2026-11-21): **+672 B DRAM**, deliberate —
`s_pend_attr[128]` (latest attribute snapshot, overwrite semantics) +
`s_pend_evt[8][64]` = 512 B (event ring, in-order) + 32 B bookkeeping. This is real data,
not a measurement artefact (bss delta and linker-map delta agree exactly at 672 B).

Note on the `ac_codes.h` IR table (16 × 236 B): it is `static const`, linked into
`drom_seg` (**Flash**, +6824 B there), **not** into DRAM. DRAM grew only 864 B for the
command buffers + actuator ops. `probe_a.py`'s "static RAM (nm)" counts `nm` type `d`
symbols regardless of the segment they land in, so it reports +4910 B — that is a
measurement artefact, the linker map is authoritative (same class of error as pit 54).

## 2. Per-experiment figures

Numbers are `dram0_0_seg` used / 452112, measured with each experiment built
alone (`using_app_xxx=1`, all others 0): labs 1–4 and the ThingsCloud lab-5 on 2026-11-21,
the ThingsPanel lab-5 on 2026-11-25. **They are not portable to another build date** —
after any source change, re-measure with the command in §9.

| Lab | Build | dram0_0_seg | % | bin | Notes |
|---|---|---|---|---|---|
| 1 · Blink | 2026-11-21 | 441184 B | 97.58 % | — | smallest: one driver (`drv_irtrans`) + no threads |
| 2 · Sensor | 2026-11-21 | 441472 B | 97.65 % | — | + hcsr501 / ldr / servo, two threads |
| 3 · Thread IPC | 2026-11-21 | 442560 B | 97.89 % | — | all 8 drivers + exp3 5-thread skeleton |
| 4 · AP provisioning | 2026-11-21 | 443248 B | 98.04 % | — | `net_port` + `net_ap` + `net_prov`; **largest**, because AP keeps lease table + HTTP buffers |
| 5 · MQTT | 2026-11-21 | **443536 B** | **98.10 %** | **847760 B** | `net_port` + `net_sta` + `mqtt_client` + 4 sensors + 4 actuators + offline cache（含红外码表，Flash +6.8 KB，DRAM +864 B +672 B 缓存） |
| 5 · MQTT (ThingsPanel) | 2026-11-25 | **443824 B** | **98.17 %** | **850048 B** | 同一套 14 个组件、同一个 `mqtt_client`；差异只在应用层（本地 broker、4 键载荷）。**当前激活的是这一行** |

Observation worth keeping: lab 4 being *large* is not a regression. AP keeps an
8-entry lease table, a 512 B TX frame and a 384 B POST buffer. Lab 5 trades those for the
TCP/MQTT client plus the sensor/actuator set and still fits under 98.2 %; all five
experiments are within 3 KB of each other because the WiFi stack, not the application,
dominates `dram0_0_seg`.

### 2b. Structure of each experiment (generated)

<!-- AUTO:BEGIN experiments -->
| Lab | Entry | #components | Assembly list |
|---|---|---|---|
| `IoT_wsn_01` | `Blink_main.c` | 0 | _(manual src list)_ |
| `IoT_wsn_02` | `Sensor_main.c` | 0 | _(manual src list)_ |
| `IoT_wsn_03` | `exp3_main.c` | 0 | _(manual src list)_ |
| `IoT_wsn_04` | `app_wifi_main.c` | 6 | `net_port`, `net_ap`, `net_prov`, `run_log`, `run_task`, `run_time` |
| `IoT_wsn_05` | `app_main.c` | 14 | `net_port`, `net_sta`, `mqtt_client`, `sensor_ldr`, `sensor_dht11`, `sensor_chip_temp`, `sensor_pir`, `actuator_servo`, `actuator_relay`, `actuator_fan`, `actuator_ir`, `run_log`, `run_task`, `run_time` |
| `IoT_wsn_05_TP` | `app_main.c` | 14 | `net_port`, `net_sta`, `mqtt_client`, `sensor_ldr`, `sensor_dht11`, `sensor_chip_temp`, `sensor_pir`, `actuator_servo`, `actuator_relay`, `actuator_fan`, `actuator_ir`, `run_log`, `run_task`, `run_time` |
| `IoT_wsn_06` | `app_main.c, mqtt_ctrl_main.c` | 16 | `net_port`, `net_sta`, `mqtt_client`, `sensor_ldr`, `sensor_dht11`, `sensor_chip_temp`, `sensor_pir`, `actuator_servo`, `actuator_relay`, `actuator_fan`, `actuator_ir`, `run_log`, `run_task`, `run_time`, `run_ipc`, `indicator_rgb` |
| `IoT_wsn_06_Proj2` | `app_main.c` | 16 | `net_port`, `net_sta`, `mqtt_client`, `sensor_ldr`, `sensor_dht11`, `sensor_chip_temp`, `sensor_pir`, `actuator_servo`, `actuator_relay`, `actuator_fan`, `actuator_ir`, `run_log`, `run_task`, `run_time`, `run_ipc`, `indicator_rgb` |
<!-- AUTO:END experiments -->

## 3. SRAM anatomy (lab 5 ThingsPanel, 443824 B, 2026-11-25)

| Section | Size | % | What it is |
|---|---|---|---|
| `.heap` | 180224 B (176 KB) | 40.6 % | RT-Thread system heap reserved at link: WiFi buffers, runtime thread stacks, MQTT session buffers |
| `.iram0.text` | 117240 B | 26.4 % | IDF WiFi driver + kernel hot code executing from SRAM |
| `.stack` | 90964 B | 20.5 % | IDF main-task stack etc., reserved at link; **likely oversized** |
| `.dram0.bss` | 35352 B | 8.0 % | mostly WiFi statics + our few KB (was 38928 B before componentisation) |
| `.dram0.data` | 20028 B | 4.5 % | initialised statics |

Root cause unchanged: a full WiFi stack on a 440 KB single SRAM where code and data share
the same physical memory on ESP32-C6. Our own code is tens of KB.

`size` reporting `bss ~1 MB` includes the `.dram0.dummy` phantom (a `*fill*` counter marking
the iram end) and double-counts flash segments — **not** real SRAM usage.

## 4. Thread stack usage — field measurement

> **Status: not yet measured for the componentised builds.**
> Fill this in from a real `list_thread` after flashing. Leave the row as `—` until then;
> do not copy numbers from the pre-2026-11-21 firmware, the thread set changed.
> Both lab-5 variants (ThingsPanel / ThingsCloud) have the identical thread set — the
> variant difference is application-level only, so one measurement covers both.

| Firmware | Thread | prio | stack (B) | max used (B) | % | Measured on |
|---|---|---|---|---|---|---|
| lab 5 | `net_sta` | 16 | 2048 | — | — | — |
| lab 5 | `tshell` | 20 | sys | — | — | — |
| lab 4 | `ap_tx` | 18 | 1536 | — | — | — |
| lab 3 | `pir_evt` | 8 | 1024 | — | — | — |
| lab 3 | `ctrl` | 12 | 1024 | — | — | — |
| lab 3 | `relay_evt` | 20 | 1024 | — | — | — |
| lab 3 | `env_smp` | 22 | 1536 | — | — | — |
| lab 3 | `display` | 25 | 1024 | — | — | — |

How to collect (per firmware, under load):

```
# 1. flash the target firmware, let it reach steady state
#    lab5: wait for [APP] attr sent at least twice
#    lab4: connect a phone and complete one DHCP lease
# 2. in msh:
list_thread
# 3. paste the "max used" column here, with the build date
```

Why "max used" and not "stack size": `max used` is a never-falling high-water mark, so it
is the only honest sizing input. Historical lesson (DECISIONS D-021): three stacks were
halved and one was doubled based on measured watermarks, not on guesses.

## 5. Flash facts (2026-11-18, still valid)

- **Physical flash is 4 MB** (`flasher_args.json: --flash_size 4MB`). The 16 MB `irom_seg` /
  `drom_seg` lengths in the map are address windows, not physical flash.
- Partitions: bootloader 0x0 (22448 B) / table 0x8000 / **nvs 0x9000 24 KB** / phy 0xF000 /
  **factory 0x10000 = 1 MB** / unpartitioned ~3 MB.
- Lab 5 `rtthread.bin` **850048 B = 81.06 % of factory**, headroom ~199 KB.
  (Was 872832 B before the 2026-11-21 componentisation, 830672 B after it.)
- WPA2-only trim (D-020) removed WPA3-SAE/OWE/WPS/EAP sources; `mesh` kept because
  `libnet80211` references `mesh_sta_auth_expire_time`.

## 6. Why 97.76 % is not "heap exhausted"

`.heap` is an explicitly reserved 176 KB region (`__HEAPSIZE__=0x2C000`) already counted
inside `dram0_0_seg`. The real constraint is **static data headroom** — 8288 B today.

Thread stacks created with `rt_thread_create()` are allocated from the heap at runtime, not
from static DRAM. Consequence for budgeting: shrinking a runtime stack buys **heap**, not
static DRAM. Measured proof (2026-11-18): trimming 4096 B of stack requests moved
`dram0_0_seg` by only 256 B — exactly the one *static* stack array that was also cut.

After 2026-11-21 there is **no static thread stack left** in any firmware: `net_ap`'s
`ap_tx` and `net_sta`'s worker both go through `run_task` (heap).

## 7. Common misjudgements

- `ac_codes.h`'s 16 IR frames are `const`, in `drom_seg` (flash). Cutting the table to save
  DRAM is wrong.
- The provisioning HTML page is a string constant — flash, not DRAM.
- `-Wl,--gc-sections` removes unused symbols, so `nm` missing a symbol does not prove the
  API is absent. Conversely, after the component refactor a **listed but unused** component
  can vanish entirely — that is the point, not a bug.
- A write-only `static` can disappear from `nm`; missing symbol ≠ missing code.

## 8. If more DRAM is needed

Levers, in order of payoff (from pitfall 54, still current):

1. `.heap` 176 KB → ~100 KB: FIRST measure the runtime heap peak with `rt_memory_info()`
   across full scan/connect/publish scenarios. Cutting blind risks real crashes.
2. `.stack` 89 KB → 8–16 KB: find out what backs it (IDF main-task stack config) before
   touching it.
3. `.iram0.text` partially out (tens of KB): disable IDF WiFi IRAM-optimisation options;
   costs speed and needs re-validation of timing-sensitive windows (pitfall 51).

**Already tried and rejected (do not retry)**: moving the ~110 B `wifi_config_t` out of the
stack (+112 B bss, hit 100.00 %, reverted); picking bytes out of `.bss` (112 B scale);
ESP32-C6 has no PSRAM.

## 9. Re-check commands

```bash
# segment table of the currently active firmware
wsl -d Ubuntu-RTT-C6 -- bash -lc 'cd /home/rtt/rt-thread-5.2.1/bsp/A__TDY_C6_master && scons -j8 2>&1 | grep -A6 "Memory region"'

# per-section anatomy (map -> JSON)
wsl -d Ubuntu-RTT-C6 -- bash -lc 'cd /home/rtt/rt-thread-5.2.1/bsp/A__TDY_C6_master && python3 kb/tools/_collect_mem.py'

# partition table / bin reconciliation
wsl -d Ubuntu-RTT-C6 -- bash -lc 'cd /home/rtt/rt-thread-5.2.1/bsp/A__TDY_C6_master && python3 kb/tools/_parse_pt.py'

# static probe vs recorded baseline
wsl -d Ubuntu-RTT-C6 -- bash -lc 'cd /home/rtt/rt-thread-5.2.1/bsp/A__TDY_C6_master && python3 kb/tools/probe_a.py'
```

To re-measure §2, flip `using_app_xxx` one at a time in `applications/SConscript`, run
`scons -j8`, and record the `dram0_0_seg` line together with the date.
