# Experiment 3 — Threads and IPC (reused by Experiment 4)

Purpose: a pure IPC demonstration. Five user threads, five kinds of IPC, each with a reason it cannot be replaced.
Live design docs: `IoT_wsn_03/演示方案.md`, `线程设计.md`, `线程设计详解.md`.
Frozen earlier business design: `applications/_archive_20261121/docs/业务设计.md` (previous architecture, do not treat as current).

## Threads

| Thread | Prio | Stack | Blocks on | Role |
|---|---|---|---|---|
| `pir_evt` | 8 | 1024 | semaphore from PIR ISR | ISR cannot print; only wakes a thread |
| `ctrl` | 12 | 1024 | mailbox `s_mb` | serialises all actuator / IR commands |
| `relay_evt` | 20 | 1024 | `mdelay(200 ms)` | light sampling + relay hysteresis, contains `powf` |
| `env_smp` | 22 | 1536 | `mdelay(5000 ms)` | DHT11 + die temperature |
| `display` | 25 | 1024 | event set `s_evt` + message queue `s_mq` | all serial formatted output |

Stack sizes are `exp3_cfg.h: STACK_*` and were re-sized on 2026-11-18 against measured
`list_thread` high-water marks (see `kb/facts/hardware.md` -> "User thread stack profile").
`ctrl`/`relay_evt`/`env_smp` were 2048, `display` was 3072; the old figures were guesses, the new
ones are peaks x ~1.4-1.5. All five come from `.heap`, so the change frees heap, not static DRAM.

System context: `RT_MAIN_THREAD_PRIORITY=10`, `FINSH_THREAD_PRIORITY=20`, `RT_THREAD_PRIORITY_MAX=32`, tick 1000 Hz.
Experiment 4 adds `wifi_mgr` at prio 14 (below main, above tshell and slow samplers), 3072 B.

## Five IPC objects and why each is needed

| IPC | Object | Measured size | Reason |
|---|---|---|---|
| Semaphore | inside PIR driver | — | only legal wake-up from ISR context |
| Event set | `s_evt` | 40 B | wake-up only, bit-OR, no payload (`EVT_PIR=bit0`, `EVT_ENV=bit1`) |
| Message queue | `s_mq` | 68 + 192 B | 16 B x 8, carries data and **does not lose messages** |
| Mailbox | `s_mb` | 56 + 32 B | 4 B command word, zero copy, `CMD_PACK()` |
| Mutexes | `s_state_mtx`, `s_ir_mtx`, `s_print_mtx` | 52 B each | snapshot multi-writer / UART1 exclusive / log serialisation |

`g_state` = 92 B. Static total of these objects ~0.9 KB. Thread stacks (12288 B) come from the heap.

## The central invariant

**The event set and the message queue must be paired.** The queue guarantees no message loss; the event set guarantees no polling.
Producer order is mandatory: `rt_mq_send()` succeeds **first**, then `rt_event_send()`.
Consumers drain the queue with a non-blocking receive after being woken by the event.

`rt_mq_recv()` returns `rt_ssize_t` (>0 = bytes received, `-RT_ETIMEOUT` when empty), **not** `rt_err_t`.
Writing `while (rt_mq_recv(...) == RT_EOK)` silently consumes and discards every message — this actually happened and produced all-zero sensor readings.

## Parameters (`exp3_cfg.h`)

`EXP3_LDR_PERIOD_MS=200`, `EXP3_ENV_PERIOD_MS=5000`, `EXP3_REPORT_PERIOD_MS=1000`,
`EXP3_RELAY_ON_LUX=35`, `EXP3_RELAY_OFF_LUX=50`, `EXP3_PIR_SLICE_MS=1000`,
`EXP3_MQ_DEPTH=8`, `EXP3_MB_DEPTH=8`, `EXP3_RELAY_BOOT_TEST=1`.

## Own msh commands (9, all still compiled into the Experiment 4 firmware)

`ir` `servo` `fan` `relay` `sensor` `flow` `bench` `pins` `report` — details in `msh_doc/MSH命令手册.md`.
Control commands only post a 4-byte word to `s_mb`; query commands only copy `g_state` under `s_state_mtx`.

## Verification

`sensor` (one-line snapshot), `flow` (blocking points + IPC counters), `bench` (wake counts, latency min/max/avg, batch peaks),
`pins` (compiled-in GPIO), `list_thread` (stack watermarks), `ps`, `free`, `list device`.
