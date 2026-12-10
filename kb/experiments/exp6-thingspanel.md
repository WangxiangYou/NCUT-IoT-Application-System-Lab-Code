# Experiment 6 — project firmware (smart classroom + library seat)

**Status**: implemented and field-verified (single-loop `_Proj` 2026-11-28; four-thread `_Proj2` 2026-12-02).
This file records **current facts** for the active firmware. Design intent lives in the workspace-root
`最终设计文档.md` (not a source of current facts); pit full text lives in `EXPERIMENT_NOTES.md` §二 H (pits 65-76).

Scope note: `applications/IoT_wsn_06/mqtt_ctrl_main.c` and `IoT_wsn_06/README.md` are **third-party ThingsCloud
leftovers** and are never compiled by this branch. Only `app_main.c` + `indicator_status.c` belong to this firmware.

## 1. Identity and build

| Item | Value |
|---|---|
| Build switch | `using_app_IoT_wsn_06_Proj=1` (exactly one `using_app_*` may be 1; 05_TP is set to 0 and left intact) |
| Entry | `applications/IoT_wsn_06/app_main.c` — protocol-free: calls only `dev.h` / `run.h` / `svc_mqtt.h` / `indicator_status.h` |
| Extra source | `applications/IoT_wsn_06/indicator_status.c` + `.h` — MQTT link status LED thread (application layer, no public interface added) |
| Assembly | `applications/IoT_wsn_06/components.list` — **16 components** = 05_TP's 14 + `run_ipc` + `indicator_rgb` |
| Also added to `src` | `common/driver/drv_rgb.c` (the `indicator_rgb` component needs the driver object; 05_TP never linked it) |
| Broker | ThingsPanel on the PC, same hotspot subnet: `10.208.168.70` = **`0x0AD0A846`**, port 1883, keepalive **30 s** |
| Device number | `3cc98fba-c3ee-4f67-814b-0e93a875a39a` (ACL key, pit 64) — identical to 05_TP |
| Own msh commands | **0** (the `{"cmd":...}` remote terminal is an MQTT downlink, not an `MSH_CMD_EXPORT`) |
| Threads | 9 (`list_thread` 2026-11-28): `main`(10), `net_sta`(16), `tshell`(20), `ind_sta`(24), `tidle0`, `timer`, `wifi`, `sys_evt`, `esp_time` |
| Build | WSL `scons -j8` PASS 2026-11-28, 0 warning / 0 error; `dram0_0_seg 446160/452112 = 98.68 %`, headroom **5952 B** |
| Probe A | PASS — static RAM **+241 B** against a 256 B per-batch budget (pit 70) |

## 2. Layering contract (user-confirmed 2026-11-27)

- **Sensing layer** — acquire, report, actuate. Provides interfaces only, makes **no** business decisions.
- **Network layer** — maintain link state (associate, DHCP, ARP, MQTT session, PINGREQ keepalive, reconnect).
- **User layer** — every business judgement: temperature thresholds, 19:00 schedule, "no one" logic,
  three-state seat logic. Configured on the platform, not compiled into the firmware.

One deliberate exception: **chip-junction self-protection** (§7). Hardware protection cannot wait for a
network round trip, so it runs locally. This exception is documented rather than hidden.

Consequence worth keeping: the firmware contains **no temperature branch and no timer branch**. Changing a rule
never requires a rebuild.

## 3. Uplink

| Kind | Topic | Payload |
|---|---|---|
| Telemetry | `devices/telemetry` | `{"visible_light":..,"temperature":..,"humidity":..,"chip_temp":..}` |
| Attribute | `devices/attributes/<message_id>` | same payload, published a second time |
| Event | `devices/event/<message_id>` | `{"method":"motionDetected","params":{"pir":1\|0}}` |
| Command reply | `devices/command/response/<message_id>` | `{"result":0,"message":"success","method":"control_xxx"}` |
| Attribute reply | `devices/attributes/set/response/<message_id>` | same shape |

- Key spelling is **`temperature`** (platform v9). The lab-5 firmware still uses `tempertue`; do not copy that here (pit 67).
- `message_id` = last 7 digits of `run_ms()` — the board has no RTC, and the platform only needs short-term uniqueness.
- Telemetry and attribute publishes are **one period, two topics**, 0.06-0.08 s apart (measured 2026-11-28).
- `ac_state` is **intentionally not reported**: the air conditioner is IR, one-way, no state readback.

## 4. Downlink and commands

Subscribed topics (both must carry this device's number, otherwise `SUBACK rc=0x80`):

```
devices/command/<device_number>/+
devices/attributes/set/<device_number>/+
```

Payload shape parsed by the firmware: `{"method":"control_xxx","params":{...},"id":...}` — `method` selects the
handler, `msgid` is taken from the **last topic segment**, not from the body.

| Command | Parameter | Range / meaning | Handler |
|---|---|---|---|
| `control_servo` | `angle` | 0-180; **0 = curtain open, 180 = curtain closed** (default closed) | `dev_servo` |
| `control_relay` | `target_state` | bool; relay is **active-low** on GPIO10 | `dev_relay` |
| `control_fan` | `speed` | 0-100 (%) | `dev_fan` |
| `control_ac` | `code` | **0-15 index into a 16-frame Gree IR table** | `dev_ir` |

AC code indices that matter (full table in `applications/common/driver/ac_codes.h`, 16 rows):

| Index | Meaning | Index | Meaning |
|---|---|---|---|
| 0 | power on | 13 | dry |
| 1 | power off | 14 | fan only |
| 2 / 3 | temp up / down | 15 | cool |
| 4-5 | swing | 7-9 | fan speed |
| 6 | timer | 10-12 | air direction |

Out-of-range values are rejected with `out of range 0..15` and **no** IR frame is emitted.
The user layer owns the decision (35 ℃ on / 16 ℃ off, 45 min cooldown); the device only executes.

**Execution context (verified in source 2026-11-28, supersedes an earlier wrong claim).**
A command passes through three contexts and is *executed in `main`*, never in `net_sta`:

| Step | Context | Action |
|---|---|---|
| 1 | `wifi` / `sys_evt` | `sta_netif_rx` -> `net_port` dispatch -> `mqtt_client::tcp_rx` parses; `handle_downlink()` copies topic/payload into the **single** slot `s_down_topic` / `s_down_buf` and sets `s_down_flag` |
| 2 | `main` | `mqtt_poll()` sees the flag, clears it, calls `s_down_cb` |
| 3 | `main` | `on_downlink()` only records `s_cmd_pending` + topic/payload |
| 4 | `main` | `handle_command()` runs later in the same 20 ms iteration, drives the actuator and sends the reply |

Consequence: the downlink buffer is **one deep**. Two commands inside the same 20 ms window overwrite each
other; accepted because commands are manual and the platform supplies an idempotency key. A real `rt_mq`
would be required for batch downlink. Detail: `applications/IoT_wsn_06/线程说明.md` §5.

## 5. Timing parameters (live values, 2026-11-28; sampling cadence corrected 2026-12-02)

| Macro | Value | Meaning |
|---|---|---|
| `APP_PUBLISH_PERIOD_MS` | **30000** | telemetry + attribute period (was 60 s until 2026-11-28) |
| `SAMP_TICK_MS` | **200** | sampling-thread tick — **PIR is polled every tick** (was effectively 30 s, pit 76) |
| `SAMP_ENV_EVERY` | **150** (= 30 s / 200 ms) | environmental sample (LDR / DHT11 / chip temp) once per this many ticks |
| `APP_EVT_MIN_INTERVAL_MS` | **60000** | PIR edge dedup window (was 120 s until 2026-11-28) |
| `APP_MQTT_KEEPALIVE` | **30** | CONNECT keepalive; `mqtt_client` derives the PINGREQ period from it |
| `APP_REPLY_RETRY_MS` | **15000** | how long a failed command reply is kept and retried (pit 73) |
| `APP_NET_WAIT_MS` | 30000 | boot wait for STA link up |
| `APP_BACKOFF_MAX_MS` | 30000 | MQTT reconnect backoff ceiling (1-2-4-8-16-30 s) |
| `APP_IP_STALE_AFTER` | 3 | failed connects before the "check the PC address" warning |
| `APP_CACHE_MAX_AGE_MS` | 24 h | cached samples older than this are dropped |
| `APP_FLUSH_INTERVAL_MS` | 5000 | minimum spacing between cache flush attempts |
| `APP_FLUSH_RETRY` / `APP_FLUSH_ACK_WAIT_MS` | 2 / 1000 ms | flush publish retries and ack wait |
| `APP_FLUSH_BACKOFF_MIN_MS` / `MAX` | 15000 / 60000 | flush backoff, doubling, capped at 60 s |
| `APP_EVT_QUEUE_LEN` | 8 | FIFO depth for discrete events |
| `IND_BLINK_PERIOD_MS` | 500 | status LED toggle period while disconnected |
| main loop | `run_delay_ms(20)` | polling granularity |

Derived behaviour — **the ~92 s self-healing drop** (2026-11-28): keepalive 30 s makes `mqtt_client` declare the
link dead after `2 x period = 60 s` without downlink activity; one failing publish blocks `5 x 3 s = 15 s`
(`MQTT_PUB_RETRY` x `MQTT_PUB_ACK_WAIT_MS`), and flush backoff adds 15/30/60 s. Combined, the visible outage is
~92 s. Not a firmware bug: the hotspot (AP) holds downlink unicast ACKs during its own power saving. See pits 57/58
for the ARP-refresh workaround and pit 62 for `mqtt_mark_down()`.

## 6. Offline cache and replay

- **Attributes are state**: only the newest sample is kept (overwrite). **Events are facts**: 8-slot FIFO, oldest dropped when full.
- Replay order on reconnect is **attributes first, then events in enqueue order**.
- Measured 2026-11-28 (90 s outage): 1 attribute + 2 events cached, replayed as `attr -> pir:0 -> pir:1`.
- Replayed blocks **must reuse the normal topics** `devices/attributes/<message_id>` and
  `devices/event/<message_id>` (fresh `run_ms()%1e7` suffix per attempt). The 12-01 refactor briefly
  hard-coded `devices/attributes/cache` / `devices/event/cache`; fixed 12-02 (pit 75) because every
  replay would otherwise share one fixed suffix.
- A block handed to the publish mailbox is **owned by the mqtt thread**; the producer must not read
  `b->topic` / `b->payload` afterwards (pit 75).
- A failed send leaves the sample **queued**, not dropped: attribute keeps `s_pend_attr_valid`,
  event head is not advanced until the send succeeds.

## 7. Chip-junction self-protection

| Item | Value |
|---|---|
| Trigger | `chip_temp >= 80 ℃` -> `control_fan speed = 70` |
| Recover | `<= 70 ℃` (10 ℃ hysteresis) |
| Sensor range | -10 .. 80 ℃ ±1 ℃; **above 80 ℃ the official driver returns `ESP_FAIL`** |
| Interaction | during protection a user `control_fan` command is **refused** — hardware protection wins |
| Status | **never triggered in the field**: measured 11-20 ℃, far below threshold |

## 8. Status LED (`indicator_status.c`)

- Two states only: **disconnected = red blinking (500 ms)**, **online = dim green steady**. A third
  "power-save" colour was dropped by the user because this firmware has **no power-save mode at all**
  (`net_sta` forces `WIFI_PS_NONE`; there is no `get_ps` interface to read).
- Colour comes from existing `dev_rgb` semantics: `IND_CLIENT_COUNT(0)` = red, `(1)` = green; brightness is
  `30/255`, which already reads as dim green. `rgb_write()` is static, so **no new interface was added** (pit 69).
- **State-driven, not event-driven**: the event set only wakes the thread; the thread then reads `mqtt_is_up()`
  and decides the colour. `app_main` posts the event only when the state actually flips, not every 20 ms loop.
- Thread: prio 24, stack 1024 B, measured watermark **76 %**.

## 9. Field evidence (2026-11-28, log + Wireshark capture)

| Metric | Measured | Source |
|---|---|---|
| Uplink period | 30.02 s / 29.99 s | frames 820/1707/2944 |
| Telemetry / attribute frame | 110 B / 118 B | frames 820/827 |
| Command -> reply latency | 29-33 ms | frames 1173->1175, 2508->2512 |
| Outage duration | 321.354 s -> 411.2 s (~90 s) | log |
| WiFi rejoins during outage | 9 successes, **8 immediately `link lost`** -> fault is AP-side, not the RF driver | log |
| PIR edges | 7 total: 4 sent directly + 3 via cache (1 before MQTT up, 2 during the outage) | log |
| DHT11 failure | `dht11 skip` -> payload carries **only 2 keys**, no fake 0 | log |
| Threads / worst stack | 9 threads; `ind_sta` 76 %, `tidle0` 81 % (no overflow) | `list_thread` |
| Heap | used 93952 / max 96416 / total 180136 B (peak 53.5 %) | `free` |
| Auth anomaly | one `CONNACK refused rc=5`, recovered by backoff + new source port | capture |

## 10. Not covered / open

- Status LED colour never photographed; only RMT log activity proves the blink.
- Alert notification channel not configured on the platform.
- OFFLINE threshold on the platform side still to be tuned against the 30 s PINGREQ period.
- Chip self-protection never exercised (ambient 11-20 ℃). Reaching 80 ℃ requires an artificial heat source.

## 11. Four-thread refactor — `_Proj2` (2026-12-01, active build)

The active firmware is now `using_app_IoT_wsn_06_Proj2=1`; `_Proj` is the verified rollback
branch at commit `8086fc3`. Same 16 components, same frame-level stack — only the application
threading changed, to match the classic community MQTT model (client-owned task + queue-based
callbacks + non-blocking publish). Thread-level walkthrough (who blocks where, IPC capacities,
ownership rules, data paths): `applications/IoT_wsn_06_Proj2/线程说明.md`.

| Thread | prio | Stack | Responsibility |
|---|---|---|---|
| `mqtt_biz` | **8** | 2048 | **only** caller of `mqtt_client`: `mqtt_poll`, PINGREQ, reconnect, non-blocking publish, reply publish |
| `act` | 12 | 1024 | receives command block, drives actuator, posts reply block |
| `net_sta` | 16 | 2048 | link state machine — unchanged |
| `biz` | 18 | 2048 | receives samples, builds telemetry/attribute/event payloads, posts publish blocks |
| `samp` | 22 | 2048 | DHT11 (synchronous), LDR (oneshot ADC), chip temp, PIR edge detection |
| `ind_sta` | 24 | 1024 | status LED — unchanged |

IPC: one `rt_mq` (samples → biz), three `rt_mb` (`pub_mb` biz→mqtt, `cmd_mb` mqtt→act,
`rsp_mb` act→mqtt), one `rt_mempool` of `work_block_t` (topic[96] + payload[192] + result).
**All IPC objects are created from the heap** — static RAM is just 5 handles (20 B), which is
why Probe A passes at +24 B against the 256 B budget. Do not convert them back to static arrays
(+2364 B, FAIL — pit 70).

Ownership relay (user-confirmed 2026-12-01): pool → sender posts pointer → receiver processes →
same block forwarded to next station → mqtt thread frees. Send failure is freed by the sender.
Command reply uses a **reply mailbox** carrying the result block (Q1A); publish requests use the
same block type (Q2A). The block also carries `char method[24]` — the reply payload **must** repeat
the original `method` (`{"result":0,"message":"success","method":"control_xxx"}`, table row above),
because the platform correlates `command-executions` by method + msgid; a reply without it is
discarded and the command is re-sent (pit 73). Because `mqtt_publish_nb()` has no internal retry,
the mqtt thread keeps a failed reply in a single pending slot and retries it for **15 s** before
dropping, otherwise one link glitch loses the reply permanently.

`mqtt_publish_nb()` (new in `mqtt_client`, user-authorized 2026-12-01 as component optimization):
builds and sends one QoS0 PUBLISH, advances `s_my_seq`, returns immediately. No ACK wait
(removes the worst-case 5×3 s = 15 s stall), no component-internal retransmission — packet loss is
covered by the application-level cache/replay already present in the `biz` thread. The existing
blocking `mqtt_publish()` / `mqtt_publish_ex()` are unchanged for other firmware.

Priority inversion check: with `act`(12) above `net_sta`(16), no medium-priority thread sits
between the high waiter (`mqtt_biz`, 8) and the block holder (`act`, 12) — no classic inversion.
All waits in the mqtt thread use `IPC_NO_WAIT`/`RT_WAITING_NO`; it never blocks on a mailbox.

Build: `scons -j8` 0 warning / 0 error; `dram0_0_seg 447632/452112 = 99.01 %`, headroom 4480 B;
Probe A PASS; `check_kb.py` exit 0.

**Field verification 2026-12-02 (PASS)**: link up, telemetry + attribute both arrive on the platform,
all four `control_*` commands execute and are acknowledged, PIR event delivered, serial log clean.
The first flash attempt failed on two regressions that only appear on hardware, both fixed the same
day: reply payload without `method` (pit 73) and the over-long `downlink READY` log line (pit 74).
**Not yet verified**: cache replay path (needs a deliberate outage on this firmware), chip-temperature
self-protection (ambient 11-20 ℃, never reaches 80 ℃), and per-thread stack watermarks for the four
new threads (`list_thread` not yet captured on this build).

## 12. Pit references

65 build branch, 66 hex IP, 67 key spelling, 68 PINGREQ already exists, 69 RGB reuse, 70 Probe A budget,
71 AUTO-block write-back. Full text: `EXPERIMENT_NOTES.md` §二 H.
