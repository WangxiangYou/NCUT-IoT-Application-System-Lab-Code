# TDY_C6 Engineering Knowledge Base

**Owner**: single user (self-facing, not for submission or teaching).
**Language**: English for all `kb/` content. Existing Chinese documents are referenced by their original paths and are NOT renamed.
**Scope**: `applications/IoT_wsn_06` (project firmware, active), `applications/IoT_wsn_05`, `applications/IoT_wsn_05_TP`, `applications/IoT_wsn_03`, `applications/IoT_wsn_04`, `applications/common`, `drivers/drv_wifi.c`, `applications/SConscript`, `rtconfig.h`, `msh_doc`, and this KB.
**Excluded**: `applications/Elementary_Experiments/**` (basic experiments), `IoT_wsn_01/02`, the inherited `IoT_wsn_06/mqtt_ctrl_main.c` + `IoT_wsn_06/README.md` (third-party ThingsCloud leftovers, never compiled), LVGL and vendor library internals.
**Established**: 2026-11-14. Everything before Experiment 3 is a frozen historical conclusion.

---

## 1. Why this KB exists

`SKILL.md` defines *how to work*, `EXPERIMENT_NOTES.md` keeps *why it happened* (numbered pitfalls), and the experiment folders hold *designs written at the time*. This KB is the **single body of current facts**: values that are true now, verified against source / ELF / measurement. It is the mandatory entry point before any code change (see §3).

责任边界（用户确认 2026-11-17）：

| 文档 | 只负责 | 不负责 |
|---|---|---|
| `SKILL.md` | 流程规则、提问确认、红线、验证清单 | 当前数值 / 能力结论 / 坑号全文 |
| `kb/`（本文件及分册） | 当前事实、能力边界、架构决策、坑检索表 | 操作流程 / 排查长文 |
| `EXPERIMENT_NOTES.md` | 编号坑的现象→根因→定位→修复全文与历史决策 | 不再自称“当前事实唯一来源” |

Design principle: **code, ELF, SConscript and measured logs are the only source of truth; documents are views.** Anything extractable from source is generated or verified by `kb/tools/check_kb.py`, never maintained by hand.

## 2. Authority order (user-approved 2026-11-14; kb/ tier added in the 2026-11-17 split)

```
Measurement (serial log / msh / nm / scope / real hardware)
    >= Source code + rtthread.elf + SConscript + rtconfig.h
    >  kb/ (current facts, this knowledge base)
    >  EXPERIMENT_NOTES.md (historical evidence, numbered pits)
    >  Design docs in applications/IoT_wsn_0X/
    >  Historical comments (e.g. "148th round" notes in drivers/) and daily memory logs
```

This must stay identical in substance to the authority order in `SKILL.md` §0;
`check_kb.py` verifies both renderings agree.

Scope of this order: it settles **what is true now**, not **what the design should be**.
Source and measurement can agree while the implementation is still wrong — empty `ops` stubs,
hard-coded credentials and missing features are all "true" in code and ELF. A fact that is
correctly recorded but suspicious by design must be raised as a question, never written into
the KB as a settled decision.

- A design doc that contradicts code is **outdated: edit the doc**, do not argue from it.
- Historical comments in `drivers/drv_wifi.c` record guesses that were later disproved; they are evidence of process, not facts.
- When `EXPERIMENT_NOTES.md` and a measured result disagree, trust the measurement and append a correction to the notes.

## 3. Mandatory read order (every code change)

1. `kb/INDEX.md` (this file) — status, triggers, authority, responsibility split.
2. `kb/facts/interfaces.md` + `kb/facts/hardware.md` — when touching any driver, pin, LEDC, ADC, UART.
3. `kb/facts/capabilities.md` — **current capability boundaries** (WLAN layering, `ops` stubs, PS, RGB, mesh/BLE, memory limits). This absorbed the domain facts formerly kept in `SKILL.md`.
4. `kb/experiments/exp6-thingspanel.md` — **the currently flashed firmware** (`using_app_IoT_wsn_06_Proj`): layering contract, uplink/downlink, command table, all timing macros, cache replay, self-protection, status LED, 2026-11-28 field numbers.
   `exp5-mqtt.md` — the lab-5 **baseline** and its two broker variants (ThingsPanel / ThingsCloud); still a buildable variant, no longer the active build. `exp4-wifi.md` for the AP-provisioning firmware, `exp3-thread-ipc.md` for the IPC skeleton.
5. `kb/pitfalls/PITFALLS.md` — **symptom → pit-number index only**. Full root-cause text lives in `EXPERIMENT_NOTES.md` §二 G; load a pit there only when its number is relevant.
6. `kb/official-docs/RT-THREAD.md` / `ESP-IDF.md` — **before writing any `rt_*` or `MSH_*` call**, and before any `esp_wifi_*` change.
7. `EXPERIMENT_NOTES.md` — only for the full text of a referenced pit, or when adding a new numbered pit.

Then run `python3 kb/tools/check_kb.py` after the change. Exit code must be 0 before reporting completion.

## 4. Experiment 5 firmware — lab-5 baseline (one page)

This variant is no longer flashed; it is kept buildable and documented because §4c was derived from it.

| Item | Value |
|---|---|
| Switch | `using_app_IoT_wsn_05_TP` is **0** since 2026-11-28 (the active build is `06_Proj`, see §4c); set it back to 1 to build this baseline. `using_app_IoT_wsn_05_MQTT` is its ThingsCloud twin; exactly one may be 1 |
| Entry | `applications/IoT_wsn_05_TP/app_main.c` — 896 lines, calls only `dev.h` / `run.h` / `svc_mqtt.h`; contains zero protocol code |
| Twin firmware | `applications/IoT_wsn_05/app_main.c` — same components and same MQTT client, different broker/topics/payload keys. Both documented in `experiments/exp5-mqtt.md` |
| Assembly | `applications/IoT_wsn_05_TP/components.list` — 14 components, the **single source of truth**. See §4b |
| Code layout | `common/iface` (the only public interface layer) + `common/components` (18 plug-ins) + `common/driver` (drivers wrapped by components, still shared with labs 2/3) + `common/thread` (lab-3 skeleton, lab 5 does not link it) + `common/config` |
| Interface families | **Device** `dev.h` (sensor / actuator / netdev / indicator) · **Runtime** `run.h` (log / task / ipc / time / cmd) · **Service** `svc_mqtt.h` (application protocol over a network device) |
| Threads in lab 5 | 1 user thread: `net_sta`(16) + tshell + idle/timer. Lab 3's 5-thread skeleton is **not** linked |
| Own msh commands | **0** — lab 5 exposes no msh command. `wmode` retired with the old WiFi stack; the `{"cmd":...}` remote terminal is an MQTT downlink with a `ps/free/version/help` whitelist, not an msh export |
| Boot mode | No such concept. The firmware is assembled with `net_sta`; there is **no AP code path in it at all**. See §4b |
| STA | `word_phone` / `ygq20050228`, hard-coded in `app_main.c` (`APP_WIFI_SSID/PASSWORD`) |
| AP / provisioning | Not in this firmware. `net_ap` + `net_prov` exist as components but require a **separate firmware** (single-mode BSP, no APSTA). See DECISIONS D-026 |
| MQTT broker | ThingsPanel on the PC, same hotspot subnet: **`10.208.168.81` = `0x0AD0A851`**, port 1883, keepalive 60 s. No DNS in this firmware — the address is a macro; 3 failures log its dotted form |
| Downlink (subscribed) | `devices/command/<device_number>/+` and `devices/attributes/set/<device_number>/+` |
| `device_number` | `3cc98fba-c3ee-4f67-814b-0e93a875a39a` (`APP_DEVICE_NUMBER`). **It is the ACL key**: a topic carrying another device's number gets `SUBACK rc=0x80` while publishing still works (pit 64) |
| Telemetry keys | 4, exactly matching the platform model: `tempertue` (**platform spelling**, missing an `a`) / `humidity` / `visible_light` / `chip_temp`. `ac_state` intentionally not reported |
| Official `wifi` | Occupied by `dev_wlan_cmd.c`; never reuse the name |
| Radio | **2.4 GHz only** (ESP32-C6 has no 5 GHz PHY); phone hotspot must be 2.4 GHz |
| Build | WSL `Ubuntu-RTT-C6` only: `scons -j8`; toolchain `/home/rtt/riscv32-esp-elf/bin/` |
| Firmware | `rtthread.bin` **850048 B**; `dram0_0_seg 443824/452112 = 98.17 %` (headroom **8288 B**) — measured 2026-11-25 |
| Security stack | **WPA2-PSK only** since 2026-11-18: WPA3-SAE / OWE / WPS / EAP removed, `mesh` retained for a hard `libnet80211` reference; see `kb/facts/capabilities.md` |
| Capabilities | see `kb/facts/capabilities.md` (WLAN / PS / RGB / mesh / BLE / memory limits) |
| VCS | local git only, no remote; original port baseline `d38cc4f` |
| Open on hardware | ThingsPanel variant **field-verified 2026-11-25**: STA/DHCP, same-subnet ARP, CONNACK, `SUBACK rc=0x00` on both downlink topics, telemetry + attributes, command execution and reply. ThingsCloud twin last field-verified 2026-11-21 (pits 56-63). Still unmeasured: thread stack watermarks (`list_thread` not yet pasted), relay physical actuation, DHT11 pull-up, `SEAT_LEAVE_LUX` calibration, power-save current draw |

## 4b. How the firmware is assembled (2026-11-21)

`components.list` is read by `_assemble_components()` in `applications/SConscript`.
Each line names a plug-in directory under `applications/common/components/`.
The assembler defines `PKG_<NAME>`, runs that component's `SConscript`, and appends
its objects to the build. **A capability that is not listed does not exist in the
firmware** — not "is disabled", does not exist: no code, no symbols, no msh commands.

Lab 5 currently assembles:

```
net_port      frame dispatch (owns sta_netif_rx) + TX + L3/peer channel + checksums
net_sta       STA: associate -> DHCP -> ARP -> up
mqtt_client   frame-level TCP + MQTT (registers as a TCP consumer of net_port)
sensor_ldr        dev_ldr        -> visible_light
sensor_dht11      dev_dht11      -> tempertue + humidity
sensor_chip_temp  dev_chip_temp  -> chip_temp
sensor_pir        dev_pir        -> motionDetected event
actuator_servo    dev_servo      <- control_servo
actuator_relay    dev_relay      <- control_relay
actuator_fan      dev_fan        <- control_fan
actuator_ir       dev_ir         <- control_ac, auto-AC by temperature
run_log       serialised logging
run_task      the net_sta worker thread
run_time      run_ms / run_elapsed / run_delay_ms
```

Hard rules enforced by the assembler:
- `net_sta` and `net_ap` are **mutually exclusive**; listing both aborts the build
  with an explicit message (single-mode BSP, no APSTA).
- A missing dependency fails at link time with the symbol named (no auto-completion).
- `net_port` / `net_ap` / `net_prov` each own one BSP weak symbol
  (`sta_netif_rx` / `ap_dhcpd_rx` / `ap_http_rx`); two components cannot own the same one.

## 4c. Experiment 6 firmware — the active build (user-confirmed 2026-11-27, implemented the same day)

The active build is now **`using_app_IoT_wsn_06_Proj=1`** (the new project firmware), which
replaces `IoT_wsn_05_TP` as the flashed target; 05_TP remains an intact build variant.
This is a ThingsPanel simulation ("smart classroom energy saving + library seat management"),
**not** the inherited `IoT_wsn_06/mqtt_ctrl_main.c` (ThingsCloud, reference-only).

| Item | Value |
|---|---|
| Entry / assembly | `applications/IoT_wsn_06/app_main.c` + `indicator_status.c/.h` + `components.list` — **16 components** (05_TP's 14 + `run_ipc` + `indicator_rgb`) |
| Differences from 05_TP | telemetry key **`temperature`** (v9 spelling, not `tempertue`); no local auto-AC; PIR min interval **60 s** (was 120 s until 2026-11-28); publish period **30 s** (was 60 s); keepalive **30 s** (PINGREQ is driven by `mqtt_client` from `keepalive_s`, no component change needed); chip-junction self-protection **>=80 ℃ -> fan 70 %, <=70 ℃ recover**; MQTT link status LED via `indicator_status.c` (event-set wake + read `mqtt_is_up()`: disconnected = red blink 500 ms, online = dim green) |
| Broker / ACL / topics | identical to 05_TP (same PC broker, same device number, same subscribe/reply topics) |
| Design source | workspace root `最终设计文档.md` (design layer, not a source of current facts) |
| Detail file | `kb/experiments/exp6-thingspanel.md` — uplink/downlink tables, AC code index map, **all timing macros**, cache replay order, self-protection, status LED, 2026-11-28 field measurements, not-covered list |
| Build | WSL `scons -j8` PASS 2026-11-28 (after status LED), 0 warning / 0 error; `dram0_0_seg 446160/452112 = 98.68 %` (headroom 5952 B); Probe A PASS (static RAM +241 B < 256 B budget); `check_kb.py` exit 0 |
| Field verification | Partially field-verified 2026-11-28 by user: MQTT connect, 4-command downlink + reply, v9 `temperature` telemetry, status LED **not yet verified**. Earlier drop/reconnect was diagnosed as hotspot holding downlink ACK (self-healed by `mqtt_client` keepalive). |

## 4d. Four-thread firmware — experiment 6 refactor (2026-12-01, active build)

`using_app_IoT_wsn_06_Proj2=1` is now the flashed target; `_Proj` is kept intact as the
verified rollback branch (commit `8086fc3`). This is still a ThingsPanel simulation; the
protocol stack (frame-level TCP/MQTT, no lwIP) is unchanged — only the application threading
changed, following the classic community MQTT model.

| Item | Value |
|---|---|
| Switch | `using_app_IoT_wsn_06_Proj2=1`; `_Proj`=0, `05_TP`=0, `06_Cloud`=0 — exactly one is 1 |
| Entry | `applications/IoT_wsn_06_Proj2/app_main.c` (single file) + reused `IoT_wsn_06/indicator_status.c` |
| Assembly | same 16 components as `_Proj` via `IoT_wsn_06_Proj2/components.list` |
| User threads | **4**: `mqtt_biz`(8) / `act`(12) / `biz`(18) / `samp`(22); `net_sta`(16) and `ind_sta`(24) unchanged |
| `main()` | init + start 4 threads + **return**; no business loop |
| IPC | `rt_mq` data queue (sample→biz) + three `rt_mb` (pub/cmd/rsp) + `rt_mempool` work blocks — **all created from heap**, static RAM only 5 handles + the reply pending slot (28 B; Probe A +24 B) |
| Block ownership | pool → mailbox pointer → next station → final station (mqtt thread) frees; sender frees on send failure |
| Non-blocking publish | `mqtt_publish_nb()` in `mqtt_client` (new API, fire-and-forget QoS0; no ACK wait, no component-internal retry) |
| Downlink | `mqtt_poll()` in mqtt thread → `on_downlink()` copies into a block → command mailbox → actuator thread → reply mailbox → mqtt thread publishes `{result,message,method}`; a failed reply is kept in a pending slot and retried for 15 s (pit 73) |
| DHT11 / ADC | intentionally **synchronous oneshot**, no DMA (software bit-bang cannot DMA; ADC continuous needs private API + GDMA and 30 s light sampling does not justify it) |
| Build | WSL `scons -j8` PASS 2026-12-02, 0 warning / 0 error; `dram0_0_seg 447632/452112 = 99.01 %` (headroom **4480 B**); Probe A PASS (static RAM **+24 B**); `check_kb.py` exit 0 |
| Field verification | **2026-12-02 PASS**: link up, telemetry + attribute both arrive, all four `control_*` commands execute and the platform accepts the reply (no more silent retry of the same msgid), PIR event reported, serial log clean. Two regressions found and fixed first: reply payload missing `method` (pit 73) and log line truncation (pit 74); cache replay topics + a use-after-free on the handed-off block fixed the same day (pit 75) |

## 5. Sync triggers (hard rules)

| Change | Must update | Automated check |
|---|---|---|
| **Pin / LEDC / UART / ADC assignment** | `common/*.h`, `common/wsn_drivers.h` header table, `kb/facts/hardware.md` AUTO block | `check_kb.py` |
| **Thread priority or stack** | `exp3_cfg.h` / `wifi_mgr.h`, `kb/experiments/*.md`, `kb/facts/hardware.md` AUTO block | `check_kb.py` |
| msh command added/renamed/removed or usage text changed | `msh_doc/MSH命令手册.md` (run `gen_msh_doc.py`) + `kb/facts/interfaces.md` | `check_kb.py` + `gen_msh_doc.py --check` |
| `rtconfig.h` macro | `kb/facts/build-and-config.md` | `check_kb.py` |
| `using_app_xxx` switch | this file §4 + `kb/facts/build-and-config.md` AUTO block | `check_kb.py` |
| **MQTT topic / payload key / `device_number` / broker IP** | `kb/experiments/exp5-mqtt.md` + §4 rows | **manual** — platform-side facts cannot be derived from source |
| **Experiment-6 firmware: period / dedup window / keepalive / cache policy / self-protection threshold / LED semantics** | `kb/experiments/exp6-thingspanel.md` §5-§8 + §4c row | `check_kb.py` catches the TP config AUTO block only; these app macros are **manual** |
| STA credentials | `wifi_cfg.h`, `kb/experiments/exp4-wifi.md`, `msh_doc` | `check_kb.py` |
| New architecture decision | `kb/decisions/DECISIONS.md` | manual |
| New pitfall / bug fix | `EXPERIMENT_NOTES.md` (numbered full text) + `kb/pitfalls/PITFALLS.md` (one index row) | `check_kb.py` (pit number range + index header) |
| Capability conclusion / "cannot do X" | `kb/facts/capabilities.md` (+ related `facts/` file); **do not put it back into `SKILL.md`** | manual |
| Official doc path / API semantics discovered | `kb/official-docs/*.md` | manual |
| **Component added / removed / merged** | `kb/facts/interfaces-map.md` — §5 table auto-regenerates, prose must be edited | `check_kb.py` (AUTO) + manual |
| **Interface signature changed** | `kb/facts/interfaces-map.md` §2–§4 prose | **manual only** — no automation |
| **New build recorded / memory re-measured** | `kb/facts/memory-map.md` §1, §2, §4 (thread watermarks) and `kb/facts/memory-thingspanel.md` §1, §2, §5, §7, §8 (ThingsPanel) | manual (numbers) + `check_kb.py` (config AUTO block in the TP report) |
| **Project skill relocated** | `.workbuddy/skills/...` path in `kb/INDEX.md`, `SKILL.md`, and `check_kb.py`'s `required` list | `check_kb.py` (file existence) |

**After every code batch** run `python3 kb/tools/probe_a.py` (Probe A, no hardware needed):
it compares static RAM growth, thread/IPC/export counts and new ELF symbols against
`kb/tools/probe_a_baseline.json`; exit code must be 0. Runtime probes B/C
(`list_thread` stack watermark, `free` heap, stress logs) are **user-gated** — do not
assume they have been run. Baseline snapshot: `kb/tools/probe_a_baseline.json`
(re-baselined 2026-11-21 after the componentisation; see D-026).

## 6. Map of existing Markdown files

| Status | Files |
|---|---|
| **Live / maintained** | `EXPERIMENT_NOTES.md`, `.workbuddy/skills/rtt-c6-dev-rules/SKILL.md`, `kb/facts/interfaces-map.md`, `kb/facts/memory-map.md`, `kb/facts/memory-thingspanel.md`, `kb/experiments/exp5-mqtt.md`, `msh_doc/*`, `IoT_wsn_03/演示方案.md`, `IoT_wsn_03/线程设计.md`, `IoT_wsn_03/线程设计详解.md`, `IoT_wsn_05/README.md`, `IoT_wsn_06/README.md` |
| **Frozen historical** (do not update, read as background) | `applications/_archive_20261121/**` — the whole pre-componentisation WiFi stack and its 11 design docs, including `业务设计.md`, `日志信息.md`, `实验四设计方案.md`, `WiFi踩坑全集.md`, `线程说明.md`, `内存占用分析.md`, `文档同步审计.md`, `编程练习任务完成清单.md`, `WiFi接口环境检查.md`, `探针A基线报告.md`, `IPC与线程框架检查报告.md`; `IoT_wsn_02/readme.md`; `.workbuddy-ai/memory/*.md` |
| **Out of scope** | `Elementary_Experiments/**`, `drivers/lvgl_8.3.11/**`, vendor readmes |

## 7. AI reminder policy (user-approved)

The assistant should proactively remind the user when:

- a §5 trigger fired but the corresponding document was not updated;
- a design doc contradicts code or ELF;
- an `rt_*` / `MSH_*` / `esp_wifi_*` change is about to be written without consulting §2/§3 official-doc rules;
- a hardware fact is needed that cannot be read from files (actual wiring, hotspot band, manual/scoring points);
- the git working tree is dirty before a risky change, or a build has not been re-run after source edits;
- a 30-day-old memory log should be distilled (existing memory policy).

## 8. Layout

```
kb/
  INDEX.md                     this file — the only entry point
  facts/interfaces.md          driver + skeleton + WiFi API reference
  facts/hardware.md            pin map, LEDC, UART, ADC (AUTO verified)
  facts/build-and-config.md    switches, toolchain, build commands (AUTO verified)
  facts/memory-map.md          DRAM / heap / flash facts
  facts/memory-thingspanel.md  ThingsPanel firmware memory report (config AUTO block)
  facts/capabilities.md        current capability boundaries (WLAN, PS, RGB, mesh, BLE)
  experiments/exp3-thread-ipc.md
  experiments/exp4-wifi.md
  experiments/exp5-mqtt.md     lab-5 baseline: ThingsPanel + ThingsCloud variants
  experiments/exp6-thingspanel.md  ACTIVE build: project firmware (16 components)
  decisions/DECISIONS.md       ADR-style architecture decisions
  pitfalls/PITFALLS.md         live pitfalls + historical index
  official-docs/RT-THREAD.md   how to fetch docsify markdown, path table
  official-docs/ESP-IDF.md     local header/lib paths, error codes, reason codes
  glossary.md                  terms, abbreviations, two error-code tables
  tools/check_kb.py            consistency checker / AUTO block generator
  tools/probe_a.py             compile-time / static probe (baseline + --compare)
  tools/probe_a_baseline.json  pre-change ELF/source snapshot (git commit 95f1f8d)
```

## 9. Project direction (user-confirmed 2026-11-27)

- **Platform route = ThingsPanel only.** ThingsCloud is no longer a target. The inherited `applications/IoT_wsn_06/**` (ThingsCloud README + `mqtt_ctrl_main.c`) is third-party leftover, low reference value, **not an implementation baseline**. See D-028.
- **In-house completed scope = experiments 1-5.** Everything labelled experiment 6 or later in this tree was left by others and is reference-only.
- **New project** ("smart classroom energy saving + library seat management") is an original design, not a literal experiment-6 implementation. Goal is a faithful simulation, not field deployment.
- **Three layers**: sensing (acquire / report / actuate), network (maintain link state), user (all business logic and decisions). PINGREQ keepalive is the user's top network-layer priority.
- Design draft (not a source of current facts) lives at workspace root `设计雏形文档.md`. Current facts remain §4 of this file.
- **Implemented 2026-11-28**: the project firmware (`using_app_IoT_wsn_06_Proj`) runs the full uplink / downlink / cache-replay loop and was partly field-verified. Pitfalls found while building it are numbered 65-71 (`EXPERIMENT_NOTES.md` §二 H).
