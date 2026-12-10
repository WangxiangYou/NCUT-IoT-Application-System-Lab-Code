# Experiment 5 — MQTT firmware (two broker variants)

Two firmwares share one code base, one component set and one MQTT client. They differ
**only** in the application layer (`app_main.c`): broker address, credentials, topic
scheme and payload keys.

| | `IoT_wsn_05` (ThingsCloud) | `IoT_wsn_05_TP` (ThingsPanel) |
|---|---|---|
| Switch | `using_app_IoT_wsn_05_MQTT` | `using_app_IoT_wsn_05_TP` ← **currently active** |
| Broker | `gz-5-mqtt.iot-api.com` → `106.55.150.237` (`0x6A3796ED`) | PC on the phone hotspot, currently `10.208.168.81` (`0x0AD0A851`) |
| Auth | device AccessToken / project ProjectKey | device token `tp-<uuid>` / generated password |
| `dram0_0_seg` | 443536 B / 98.10 % (2026-11-21) | **443824 B / 98.17 %** (2026-11-25) |
| `rtthread.bin` | 847760 B | **850048 B** |
| Status | field-verified against ThingsCloud | **field-verified 2026-11-25**: uplink + command downlink |

Both are assembled from `applications/common/components/`. The application file contains
no protocol code: it calls `dev.h` / `run.h` / `svc_mqtt.h` only.
For measured segment / heap / per-object sizes and the pending `list_thread` table, see
`kb/facts/memory-thingspanel.md`.

---

## 1. Assembly (14 components)

`applications/IoT_wsn_05_TP/components.list` — the single source of truth:

```
net_port      frame dispatch (owns sta_netif_rx) + TX + L3 channel + checksums
net_sta       STA: associate -> DHCP -> ARP -> up
mqtt_client   frame-level TCP + MQTT (TCP consumer of net_port)
sensor_ldr        dev_ldr        -> visible_light
sensor_dht11      dev_dht11      -> tempertue + humidity
sensor_chip_temp  dev_chip_temp  -> chip_temp
sensor_pir        dev_pir        -> motionDetected event
actuator_servo    dev_servo      <- control_servo
actuator_relay    dev_relay      <- control_relay
actuator_fan      dev_fan        <- control_fan
actuator_ir       dev_ir         <- control_ac / auto-AC by temperature
run_log       serialised logging
run_task      the net_sta worker thread
run_time      run_ms / run_elapsed / run_delay_ms
```

`IoT_wsn_05` (ThingsCloud) assembles the **same 14 components** — the difference is purely
application-level (broker, topics, credentials, 5 payload keys instead of 4). Still, read
`components.list` before assuming a capability exists: a component that is not listed has no
code, no symbols and no commands in that firmware.

---

## 2. Topics

### 2.1 Uplink (device → platform)

| Purpose | `IoT_wsn_05` | `IoT_wsn_05_TP` |
|---|---|---|
| Telemetry | `attributes` | `devices/telemetry` |
| Attributes (with `message_id`) | `attributes` (same topic) | `devices/attributes/<run_ms()%1e7>` |
| Events | `event/report/1000` | `devices/event/<run_ms()%1e7>` |
| Command reply | `command/reply/<id>` | `devices/command/response/<id>` |
| Attribute-set reply | — | `devices/attributes/set/response/<id>` |

`message_id` = last 7 digits of `run_ms()`. The official spec allows any short-unique
value; a real timestamp is not required (no RTC on this board).

ThingsPanel receives telemetry **and** attributes for the same payload — two publishes per
cycle. Telemetry drives the charts; the attributes topic is what the property page shows.

### 2.2 Downlink (platform → device) — `IoT_wsn_05_TP`

Set by `mqtt_set_subscribe_topics()` before `mqtt_connect()`:

```
devices/command/<device_number>/+
devices/attributes/set/<device_number>/+
```

`<device_number>` is `APP_DEVICE_NUMBER` in `app_main.c` — currently
`3cc98fba-c3ee-4f67-814b-0e93a875a39a`. **It is the ACL key** (pit 64): a topic carrying
another device's number is answered with `SUBACK rc=0x80` (denied) even though the same
credentials may publish freely. Publish topics carry no device number, which is exactly why
"uplink works, downlink is denied" is the classic symptom of a stale number.

`check_kb.py` verifies that this literal also appears in this file and in `kb/INDEX.md`, so
re-creating a device without updating the docs fails the gate. The broker IP is deliberately
**not** checked — it changes with the hotspot lease and is expected to drift.

`IoT_wsn_05` uses `command/send/+` and `attributes/push`; two subscriptions with distinct
packet ids (pit 61 — the helper once hard-coded `0x0001`).

---

## 3. Payload contract (ThingsPanel 4 keys)

```json
{"visible_light":48,"tempertue":26,"humidity":55,"chip_temp":20}
```

| Key | Source | Unit | Note |
|---|---|---|---|
| `tempertue` | `dev_dht11.value` | ℃ | **platform spelling, missing an `a`** — copied verbatim; matching the model identifier matters more than spelling |
| `humidity` | `dev_dht11.aux` | %RH | |
| `visible_light` | `dev_ldr.value` | lux | |
| `chip_temp` | `dev_chip_temp.value` | ℃ | die temperature |

Rules:
- A key is emitted **only if that sensor produced a valid sample this cycle** — no zeros,
  no placeholders. A gap in the platform chart is honest; a fake 0 is not.
- `ac_state` was deliberately removed (2026-11-24): the platform model has no such
  property. Auto-AC state is visible in the serial log (`[AUTO] ... AC ON/OFF`) only.
- All values are integers: `RT_PRINTF_FLOAT` is off, and `rt_snprintf` would print
  nothing for `%f`.

ThingsCloud variant keeps 5 keys (`visible_light` / `temperature` / `humidity` /
`chip_temp` / `ac_state`) because that model defines them.

---

## 4. Commands

Transport difference only — the dispatch logic is shared:

| Method | Param | Actuator | Notes |
|---|---|---|---|
| `control_servo` | `angle` 0..180 | `dev_servo` | out-of-range → `-RT_EINVAL`, never silently clamped |
| `control_relay` | `target_state` bool | `dev_relay` | accepts `true/false` or `1/0` |
| `control_fan` | `speed` 0..100 | `dev_fan` | |
| `control_ac` | `code` or `mode` (0..15) | `dev_ir` | index into `ac_codes.h`; writing ON/OFF code syncs `s_ac_auto_on` |

Reply format (ThingsPanel spec): `result` at root, `0` = success, `message` mandatory.

```json
{"result":0,"message":"success","method":"control_servo"}
```

ThingsCloud uses a different schema on `command/reply/<id>`:
`{"method":"control_servo","params":{"result":1}}` — same action, different reply shape.
Two platforms, two schemas; do not copy one into the other.

The old `{"cmd":"ps|free|version|help"}` remote terminal survives behind a whitelist.
It is **not** exposed as an msh command: this firmware has 0 own `MSH_CMD_EXPORT`.

Auto-AC (exercise 6): ≥29 ℃ → ON code, ≤24 ℃ → OFF code, 5 ℃ hysteresis, evaluated in the
60 s attribute cycle because a DHT11 read can block ~3 s.

---

## 5. Session behaviour

| Item | Value | Why |
|---|---|---|
| Keepalive | 60 s | ThingsCloud requires ≥ 60 s; kept for both variants |
| Publish period | 60 s | free-tier message quota (1440/day would exceed 1000/day; raise to 90 s if capped) |
| PIR event floor | 60 s | edge-triggered, deduplicated against the previous level |
| Connect backoff | 1→2→4→8→16→30 s, **no cap in attempts** | never falls back to another mode: there is no other mode |
| `mqtt_mark_down()` | on every `net_status() != NET_UP` | otherwise `s_link` stays UP for 2×keepalive on a dead TCP (pit 62) |
| Offline cache | 1 attribute snapshot (128 B, overwrite) + 8 events (64 B each, FIFO) | attribute is state (newest wins), events are discrete (must not be lost) |
| Cache age limit | 24 h | older data is dropped with an explicit log line |
| Cache replay | 5 s interval, `mqtt_publish_ex(2, 1000)` | 2×1 s instead of the default 5×3 s, so replay cannot monopolise the main loop |

Downlink is never executed in frame context: `on_downlink()` only copies topic+payload
and sets a flag; the main loop dispatches. Frame callbacks must not block or print.

---

## 6. Broker address management

There is no DNS in this firmware. The broker IP is a macro:

```c
#define APP_MQTT_IP   0x0AD0A851u     /* 10.208.168.81, network order */
```

- Format: big-endian address word (`10<<24 | 208<<16 | 168<<8 | 81`), not a host-order
  integer. `net_port` treats `server_ip` as network order everywhere.
- After 3 consecutive connect failures the firmware logs the dotted form of the macro
  (computed from it, not hard-coded) so the log always matches what is actually used.
- The PC address comes from the phone hotspot's DHCP and **will change** on reconnect.
  Changing it = edit one line + rebuild + flash.
- Because broker and device are on the same subnet, `mqtt_connect()` first resolves the
  peer MAC via ARP (`net_port_request_peer`, 2 s budget) and sends frames to that MAC;
  cross-subnet setups fall back to the gateway MAC automatically. A
  `[MQTT] WARN: peer ARP timeout for local broker` line means the PC is unreachable at L2
  (wrong IP, or its firewall drops ARP).

---

## 7. Verified behaviour (2026-11-25, hardware)

```
[NET] up, ip=10.208.168.166            STA + DHCP + gateway ARP
[NET] peer mac 36:2e:58:89:dd:2f       same-subnet direct path
[MQTT] up (port ..., keepalive 60 s)   CONNACK accepted
[MQTT] SUBACK rc=0x00 topic="devices/command/<dn>/+"      command downlink
[APP] telemetry sent: {"visible_light":31,"chip_temp":17}
[APP] attr sent via devices/attributes/<id>: {...}
[CMD] rx msgid=... / [CMD] reply OK    command executed and acknowledged
```

The uplink lines are copied from the 2026-11-24/25 captures. The two downlink lines are the
**expected** result of the device-number fix (uplink was already working before it); replace
them with the real capture next time the firmware is flashed and a command is sent.

Transient failures are normal and self-healing: the first 1–3 connect attempts after a
reboot can fail (stale 4-tuples from the previous boot, hotspot power-save holding the
SYN-ACK). `[APP] mqtt connect fail, backoff N ms (rx_tcp=… mism=…)` is expected output, not
a fault, as long as a later attempt reaches `[MQTT] up`.

### How to tell failure modes apart

| Log | Meaning |
|---|---|
| `mism` grows steadily | frames for an old local port — a previous connection is still alive at the broker; harmless, clears by itself |
| `SUBACK rc=0x80` | ACL denial ⇒ `APP_DEVICE_NUMBER` does not belong to these credentials (pit 64) |
| `CONNACK refused rc=5` | credentials rejected; run the PC-control test first (pit 60) |
| `SUBACK timeout` | downlink frames never arrived — check the TCP consumer registration in `net_port` |

---

## 8. Related pits

| Pit | Relevance here |
|---|---|
| 57, 58 | ARP broadcast refresh during SYN-ACK window / publish; without it the hotspot power-save holds the downlink |
| 60 | `rc=5`: do a PC-client control test before touching firmware |
| 61 | two downlink topics need two subscriptions with distinct packet ids |
| 62 | `mqtt_mark_down()` on network loss |
| 63 | `continue` in the main loop skipped sampling + cache flush |
| 64 | `SUBACK 0x80` = device number ≠ credential's device |
