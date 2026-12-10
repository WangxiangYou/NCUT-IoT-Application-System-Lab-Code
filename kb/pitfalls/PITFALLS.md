# Pitfall index

This file is the **retrieval layer only**: symptom → pit number → one-line root cause.
Canonical full text lives in `EXPERIMENT_NOTES.md` §二 G + §二 H (numbered **pits 33-76**, split G = 33-64 and H = 65-76) and §二 A–F (pits 26-32).
When a new bug is found: append a numbered entry to `EXPERIMENT_NOTES.md` first, then add one index row here.

Pits 1–25 are frozen Experiment-2 history. **Live pits are 26-76.**

## A. IPC and runtime behaviour (26–32)

| Symptom | Root cause / fix | Pit |
|---|---|---|
| Sensor readings always 0, state machine never runs | `rt_mq_recv()` returns `rt_ssize_t` (byte count), not `rt_err_t`; `== RT_EOK` is false but the message was already consumed | 28 |
| Message larger than hand-computed size | struct padding; `exp3_msg_t` is 16 B not 12 B; use `RT_MQ_BUF_SIZE`, verify with `nm -S` | 26, 27 |
| Serial log interleaved / garbled | bare `rt_kprintf` has no lock; route application logs through `EXP3_PRINT` | 29 |
| DHT11 reads all zeros | `drv_gpio.c` leaves `io_conf.intr_type` set; disable IRQ in `dht11_pin_mode()` | 30 |
| `rt_device_control(CONFIG)` returns `-RT_EBUSY` | inherit `bufsz` from the opened device; never send `RT_SERIAL_CONFIG_DEFAULT` | — |
| 236-byte IR frame corrupted | `RT_DEVICE_FLAG_STREAM` rewrites `0x0A` → `0x0D 0x0A`; open UART1 INT_RX only | — |
| `strings` “device registered” conclusion is wrong | use `list device`; `--gc-sections` also hides symbols from `nm` | 43 |
| Chinese comments garbled at compile time | C comments do not nest | — |

## B. WiFi framework and naming (33–44)

| Symptom | Root cause / fix | Pit |
|---|---|---|
| `wifi` command behaves unexpectedly | official `dev_wlan_cmd.c` owns `wifi`; own command is `wmode` | 33 |
| Crash / re-entrancy from event callbacks | callbacks run in an IDF system task; only post IPC, never print / lock / write NVS | 34, 41 |
| `uart_write_bytes` always -1 | BSP commented out `uart_driver_install` | — |
| PSK mismatch log line | BSP software SHA1 vs hardware PSK; noise, not a fault | 40 |
| Hotspot visible but cannot connect | ESP32-C6 is 2.4 GHz only; check band first | 46 |
| Wrong target SSID after editing macros | NVS credentials take priority; run `wmode clear` | — |
| Thread priority conflicts | check `RT_MAIN_THREAD_PRIORITY=10`, `FINSH_THREAD_PRIORITY=20` | 44 |
| `http://10.10.0.1/` is not a website | private address served by `net_httpd.c` in the device; browser is the provisioning UI | 42 |
| Manual says `using_app_WSN06_WiFi_AP` but path is `IoT_wsn_04` | manual inconsistency; confirm scope with user | 41 |

## C. Static objects and mode switching (45, 49, 55) — highest value

| Symptom | Root cause / fix | Pit |
|---|---|---|
| `(obj != object) assertion failed at rt_object_init:383` on `wmode next` | `ap_dhcpd_init()` re-ran `rt_thread_init()` on a static thread; fixed with `s_tx_inited` guard. Never disable assertions | 45 |
| Connects only once; cannot switch back to AP; `wmode error -3` | BSP `ops` gaps + competing reconnect loops. Full evidence in pit 49; current state in `kb/facts/capabilities.md` | 49 |
| `-3` in logs | `-RT_EFULL`, mailbox full; `wifi_mgr` now counts and reports drops | — |
| **Switch STA → AP: LED goes dark instead of red**, then client join/leave works normally | late async DISCONNECT event consumed **after** AP red LED was lit; unconditional `rgb_off()` killed it. Guard with `s_cur_mode == STA`; invalidate both display caches mutually | 55 |

Rule: any init function called once per mode entry must not `rt_*_init()` a static object without a guard.
Rule: any cross-mode event handler must check the **current mode** before changing display/state.

## D. WiFi events, state machine, RGB (50–54)

| Symptom | Root cause / fix | Pit |
|---|---|---|
| Every WiFi event printed twice | two wlan devices share one `ops`; `drv_wlan_init()` ran twice → handler registered twice; fixed with `s_wifi_hw_inited` guard | 50 |
| RGB constant white, red/green/blue never appear | bare GPIO `nop` timing fails under RT-Thread; use RMT `led_strip` | 51 |
| After power-on failure never reconnects | first failure had no `STA_FAIL` retry start | 52 |
| Backoff stuck at #1 forever | `rt_wlan_connect()` fails in synchronous scan and emits **no event**; call sites must advance on non-EOK return | 52 |
| Backoff takes 41.8 s instead of 31 s; AP fallback waits 10.5 s | 2686 ms scan per failure + disconnect event never arrives; documented, accepted | 53 |
| `wifi_mg` 96 % but enlarging stack fails | historical high-water mark; DRAM full; moving 100 B structs out of stack gained ~1 % and was reverted | 53 |
| New RSSI display overflowed the link before the 2026-11-18 trim | `wifi_sta_list_t` ~124 B had to live on the thread stack; static headroom was 112 B then (2640 B now) | 54 |
| SRAM 99.98 % interpreted as "about to crash" | static allocation was full, runtime safety depends on heap/stack; expansion is what breaks; the 2026-11-18 trims later raised headroom to 2656 B, the 2026-11-19 common refactor left 2640 B | 54 |
| `wifi status` shows RSSI 0 / `rt_wlan_set_powersave()` does nothing | BSP `ops` stubs; current facts and workaround in `kb/facts/capabilities.md` | 49, 54 |

## E2. Componentisation migration losses (56–58) + broker session (59) + downlink topics (61) + offline cache (62–63) + platform identity (64) — lab-5 field work

| Symptom | Root cause / fix | Pit |
|---|---|---|
| `rt_wlan_connect()` fails synchronously: `connect call failed`, no scan/L2/reason; `wifi scan` returns -10 | `net_sta` omitted `rt_wlan_set_mode(STATION)`; framework `_sta_mgnt.device` stays NULL so `_sta_is_null()` short-circuits. Restore set_mode in `sta_op_init()` | 56 |
| MQTT publish succeeds for a few frames then all ACK-timeout (`publish FAIL`) with no link-loss event — "fake online" | `mqtt_client` dropped the per-retry ARP broadcast (hotspot power-save holds downlink ACK); restore ARP refresh via `net_port_tx` in `mqtt_publish()` | 57 |
| MQTT never reaches `up`: repeated `connect fail`, `rx_tcp` stalls at 2-4, `mism=0` | same workaround lost at a second entry: `tcp_connect()` had no SYN-ACK-window ARP broadcast; plus `net_sta` never re-applied `WIFI_PS_NONE` after L2 up as its comment promised. Restore both; close power-save at source (community-standard), ARP as fallback | 58 |
| `CONNACK refused rc=5` (Not authorized) with correct credentials; `mism` climbs; works only after power-cycle | ~~stale broker session, fix by unique clientId~~ **SUPERSEDED by pit 60** — clientId is not used for device identification at all | 59 |
| `CONNACK refused rc=5` from both firmware **and** PC client (MQTT.fx) with same credentials | **device AccessToken invalid** (device removed/recreated; or wrong token mix-up). Re-copy AccessToken from console 设备详情 → 连接 page; ProjectKey is project-level and unchanged | 60 |
| Platform push on `attributes/push` produces no device output, while `command/send/+` works | the two downlinks are **separate topics**; only `command/send/+` was subscribed. Subscribe both, with **distinct packet ids** (the helper hard-coded `0x0001`) | 61 |
| WiFi comes back (`[NET] up`) but `[MQTT] up` never reappears; `cache flush ... FAIL` repeats; command reply latency jumps 0–30 s | network-layer loss never invalidates the MQTT session — `s_link` stays UP until keepalive 2×N times out (120 s), so the app sees `mqtt_is_up()==TRUE`, never reconnects, and keeps publishing into a dead TCP. Add `mqtt_mark_down()` and call it from the main loop whenever `net_status()` reports `!= NET_UP`; back off replays 15→30→60 s and use `mqtt_publish_ex(2, 1000)` for them | 62 |
| Offline for 2–3 minutes, yet the log shows **zero** `attr cached` / `event cached`; no `cache flush` after recovery | the main loop's `if (need_connect) { if (net down) { ...; continue; } }` skips the **whole remaining iteration** — sampling, event handling and cache_flush never run while offline, so the cache stays empty. Replace that `continue` with a guard that only skips the connect attempt | 63 |
| Publishing works (`telemetry`/`attributes` accepted) but **both** subscriptions get `SUBACK rc=0x80`; platform commands time out; MQTTX with the same credentials receives them | `APP_DEVICE_NUMBER` still holds the **previous** device's number. Publish topics carry no device id (broker attributes by credential), subscribe topics do — a foreign number is an ACL denial, not a framing error. Copy the number from the platform's topic list, and log it at boot | 64 |

Rule 3: **`continue` / `return` must skip exactly the one action you mean to skip.** In a long main loop, using `continue` for "not this round" silently skips every later step; the symptom then masquerades as "feature X was never implemented" when in fact X's caller never ran. When a feature fails only in an abnormal scenario, count the `continue` / `return` / `goto` in the loop first.

Rule 2: **a lower layer failing must notify the upper layer — a timeout is not a substitute for an event.** Whenever a timeout value is treated as a correctness guarantee, ask what the upper layer does during that window. If it is doing work that is certain to fail, add the event hook.

Rule: **CONNACK rc triage** — rc=4 = bad credentials (check strings); rc=5 = not authorized (check token/session/authorization). Verify spoken credentials against the original source file.

Rule: **run a same-credential/different-client control test first** (MQTT.fx or `mosquitto_pub`). PC also rejected ⇒ platform/credential problem, do not touch firmware; PC works ⇒ then investigate the firmware. This one-minute test beats ten rounds of firmware guesses.

Rule: when a component wraps previously-working code, **every runtime registration call made elsewhere** (`rt_wlan_set_mode`, event handler registration, etc.) and **every fix described in comments** must be verified present in the new component. Compile success cannot detect a missing call.

Rule: a field workaround often exists in **several phases** (ARP refresh in both connect and publish here). When the same fault reappears in a different phase after a fix, audit all sibling entry points instead of piling more code onto the original one. Prefer the community-standard root fix (disable STA power save via `WIFI_PS_NONE` for low-latency links; 802.11 PS-Poll is the standards-based alternative) over trigger-based workarounds.

## H. Experiment 6 project firmware (65–76) — build branch, platform identity, new thread

| Symptom | Root cause / fix | Pit |
|---|---|---|
| New app under `IoT_wsn_06/` links with dozens of undefined `dev_*` / `run_*` / `svc_mqtt_*`; the 14 components are simply absent | the inherited `06_Cloud` branch compiles **one** legacy file, with no `_COMMON_INC` and no `_assemble_components()`. Add a component-assembled branch (`06_Proj`) instead of reusing it | 65 |
| `peer ARP timeout for local broker`, `rx_tcp=0`, and the warning prints `10.208.168.71` while the PC is `.70` | hand-written hex IP off by one byte: `10.208.168.70` = `0x0AD0A846`, not `0x47`. Convert per byte and read the dotted form back | 66 |
| Publish "succeeds" and the capture shows the frame, yet the platform value card / curve stays empty | device key `tempertue` vs platform v9 `temperature`; unknown keys are dropped **silently**, on both telemetry and attributes | 67 |
| About to patch `mqtt_client` in order to "add" PINGREQ | it is already implemented and driven by `keepalive_s` (CONNACK init, PINGRESP refresh, idle `2 x period` = link lost); only the app's keepalive needs lowering. Prove absence before touching a shared component | 68 |
| Status LED cannot "just set a colour" | `rgb_write()` is `static`; the driver exposes **semantics**. Reuse `IND_CLIENT_COUNT(0/1)` = red/green, brightness 30/255 already reads as dim green; blink by toggling red/off at 500 ms | 69 |
| Probe A FAIL: static RAM **+265 B** against a 256 B budget, only 9 B over | `task_cfg_t` was `static const`, but `task_start()` **copies** it into a slot; move it to a stack `const`. Never raise the budget constant to pass | 70 |
| `check_kb.py --update` exits non-zero and **other** AUTO blocks stay stale | the writer is all-or-nothing: one unwritable file rolls back the whole batch. Write the script-computed values by hand and re-run `check_kb.py`. A second `.c` in the app dir being listed is legitimate, not a bug | 71 |
| Panic `Load access fault`, `MTVAL`/`S0` look like ASCII (`0x72747461` = `attr`); before the crash the topic prints truncated (`ibutes/46597`) or two strings glued together; after reboot it "reconnects the hotspot" | `rt_mp_create(name, block_count, block_size)` called with the last two swapped: **292 blocks of 6 bytes**, each written with a 292-byte struct → heap trampled. Fix the argument order. The three `*_create` helpers all take `rt_size_t` in different orders, so a swap compiles cleanly | 72 |
| Platform shows the command as failed / never executed although the device log has `[CMD] servo angle=.. -> OK`; the platform keeps re-sending the same msgid every few seconds | reply payload lost `method` (gen-1 sends `{"result":0,"message":"success","method":"control_xxx"}`); the platform correlates `command-executions` by method + msgid, so a reply without it is discarded and the command is retried. Also give the reply a retry window — non-blocking publish has no built-in retry | 73 |
| Serial log looks garbled: a line ends at `payload=` and the next thread's output continues on the same line; the payload is actually intact | the formatted line exceeded `LOG_LINE_MAX` (128) — `rt_vsnprintf` truncates and drops the trailing `\r\n`, so the next write appends to it. Print only the msgid tail, and make `log_printf` always terminate the line | 74 |
| Offline replay publishes to a fixed `devices/attributes/cache` / `devices/event/cache`; and the producer logs `b->topic` right after handing the block to the publish mailbox | refactor replaced `make_topic()` with a literal, and kept printing a field of a block whose ownership already moved (use-after-free). Generate the topic with `make_topic()`, log from a local copy, and advance the event queue head only after the send succeeds | 75 |
| Everything looks fine, but PIR events take up to 30 s to appear; a person walking past within one report period can be missed entirely | the sampling thread reused the 30 s report period as its loop tick, so PIR was polled once per period. Split the cadence: fast tick (200 ms) polls PIR, a counter gates the 30 s environmental sample | 76 |

Rule: **never reuse a leftover build branch because the directory "already has files".** Read its `CPPPATH` and `src`, compare with the working branch, and confirm `_COMMON_INC` + `_assemble_components()` are present. A capability absent from `components.list` does not exist — no source, no symbol, no command, and no compile error.

Rule: **"reported" is not "stored".** Platform-style pipelines drop unknown payload keys without an error code; verify field names character-by-character against the platform model, and check that a curve actually plots, not just that a PUBLISH left the device.

Rule: **before editing a shared component to add a feature, prove the feature is absent** (grep the symbol, read the implementation). Two heartbeat sources are harder to debug than none.

## E. Environment / tooling (31–32, 47–48)

| Symptom | Fix | Pit |
|---|---|---|
| Cannot write project files from Windows shell | `Z:` is the WSL root; use `wsl -d Ubuntu-RTT-C6 -- bash -lc '...'` | 47 |
| `python - <<'EOF'` with `/tmp/x` fails | Git Bash converts `/tmp/...` only in command-line args, not inside heredoc strings | 48 |
| `scons` fails on `Program Files (x86)` parentheses | use absolute toolchain path + explicit `env={'PATH': ...}` | 32 |
| `rtconfig.h` hand edits lost | never run `scons --menuconfig` | 1 |
| Official docs WebFetch returns `Loading ...` | docsify SPA: drop `#/`, append `.md` (procedure in `SKILL.md` §3) | — |

## F. Capability conclusions (moved out of SKILL.md)

BLE / 5 GHz / lwIP / mesh / PS / RGB RMT / memory limits / `ops` stubs:
see `kb/facts/capabilities.md` and `kb/facts/memory-map.md`. Do not re-investigate from scratch.

## G. Still open on hardware

Relay physical actuation, DHT11 pull-up, `SEAT_LEAVE_LUX` calibration, and current-draw measurement
for power-save levels. `list_thread` watermarks were collected once (96 % for `wifi_mg`);
new builds need a fresh check. See `kb/INDEX.md` §4 for the current “open on hardware” row.

For the active experiment-6 firmware the open items are listed in `kb/experiments/exp6-thingspanel.md` §10:
status-LED colour never photographed, alert notification channel unconfigured, platform OFFLINE threshold
not yet tuned against the 30 s PINGREQ period, and chip self-protection never triggered (ambient 11-20 ℃).
