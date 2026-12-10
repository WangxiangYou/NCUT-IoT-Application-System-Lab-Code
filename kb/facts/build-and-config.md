# Build & Configuration

## Active build switch

<!-- AUTO:BEGIN switches -->
| Active switch | Value |
|---|---|
| `using_app_IoT_wsn_06_Proj2` | `1` |

_Total `using_app_*` entries: 47. Exactly one must be 1._
<!-- AUTO:END switches -->

Only **one** `using_app_xxx=1` may be set in `applications/SConscript`; the last assignment to `src` wins.
Each enabled branch sets `CPPPATH = [cwd + '/<branch dir>'] + _COMMON_INC` and then either lists
`src` by hand (labs 1–3) or calls `_assemble_components()` with that branch's `components.list`
(labs 4–5).
The two lab-5 branches — `IoT_wsn_05` (ThingsCloud) and `IoT_wsn_05_TP` (ThingsPanel) — are
**twins**: same components, same `mqtt_client`, different application layer only. Enabling both
builds the wrong `main()` twice; only one may be 1.

## Build commands (WSL only)

```bash
# Windows shells have no write permission on this tree; Z: is the WSL root.
wsl -d Ubuntu-RTT-C6 -- bash -lc 'cd /home/rtt/rt-thread-5.2.1/bsp/A__TDY_C6_master && scons -j8'

# Syntax-only check for files not in the current build target
# (derive the command from build/compile_commands.json, replace the sample source path)
```

Toolchain: `/home/rtt/riscv32-esp-elf/bin/`. Python in WSL: 3.10.12 (`python3`).
`wsl.exe` prints `Failed to translate 'z:\...'` warnings from the Windows side — harmless.

Delivery gate: `scons -j8` must finish with **0 warning / 0 error**, `rtthread.bin` timestamp updated, `dram0_0_seg` checked, changed files read back.

## Configuration files

| File | Rule |
|---|---|
| `rtconfig.h` | Hand-edited macros. **Never run `scons --menuconfig`** — it overwrites from `.config`. |
| `applications/SConscript` | Own file; registers `using_app_xxx`, `src`, `CPPPATH`. |
| `applications/common/config/exp3_cfg.h` | Periods, thresholds, priorities, stack sizes, IPC depths, command words. Mostly `#ifndef` overridable. |
| `applications/common/config/wifi_cfg.h` | AP/STA credentials and channel; `#ifndef` overridable. |
| `applications/common/thread/wifi_mgr.h` | `EXP4_WIFI_PRIO=14`, `STACK=3072`, `POLL_MS=200`, `MB_DEPTH=8`. |

Macros deliberately commented OUT in `rtconfig.h` (WiFi group): restoring them breaks linking (`rt_work_submit`, `ipaddr_ntoa`). **Ask the user before restoring.**

## Key timing / threshold values

| Macro | Value | Meaning |
|---|---|---|
| `EXP3_LDR_PERIOD_MS` | 200 | `relay_evt` light sampling |
| `EXP3_ENV_PERIOD_MS` | 5000 | DHT11 + die temperature |
| `EXP3_REPORT_PERIOD_MS` | 1000 | `display` log period |
| `EXP3_RELAY_ON_LUX` / `OFF_LUX` | 35 / 50 | hysteresis 15 |
| `EXP3_MQ_DEPTH` / `MB_DEPTH` | 8 | 16 B x 8 = 192 B / 4 B x 8 |
| `RT_WLAN_CONNECT_WAIT_MS` | 10000 | official framework connect timeout |
| `EXP4_RETRY_PROBE` | 1 | programming exercise (1) switch: 1 = event-started exponential backoff, 0 = fixed 10 s poll fallback |
| `WIFI_RETRY_TIMES` / `GAP_MS` | 5 / 3000 | **deprecated**, no longer used after the 2026-11-13 port fix |
| `RGB_LED_PIN` / `RGB_LED_BRIGHTNESS` | 8 / 30 | `common/drv_rgb.h`; brightness 0..255 |

## Git

Local repository only (no remote). `core.autocrlf=false`.
Baseline `d38cc4f`; port fix `46092d2`; docs `e06dd64`.
`.gitignore` excludes `build/`, binaries, `.sconsign.dblite`, `Zone.Identifier`, backups.
