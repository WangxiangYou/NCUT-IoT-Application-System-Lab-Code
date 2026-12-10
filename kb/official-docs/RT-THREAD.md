# RT-Thread Official Documentation

## Fetching rule (docsify SPA)

Browser URLs look like
`https://www.rt-thread.org/document/site/#/rt-thread-version/rt-thread-standard/<path>`.
A direct fetch returns only `Loading ...`. **Replace `#/` with `/` and append `.md`**:

```
https://www.rt-thread.org/document/site/rt-thread-version/rt-thread-standard/<path>.md
```

Full index (use this when a path guess fails):
`https://www.rt-thread.org/document/site/rt-thread-version/rt-thread-standard/_sidebar.md`

| Topic | md path |
|---|---|
| Thread management | `programming-manual/thread/thread.md` |
| IPC: semaphore / mutex / event set | `programming-manual/ipc1/ipc1.md` |
| IPC: mailbox / message queue | `programming-manual/ipc2/ipc2.md` |
| Device framework | `programming-manual/device/device.md` |
| **WLAN framework** | `programming-manual/device/wlan/wlan.md` |

## Four mandatory checks before writing any `rt_*` call

1. Prototype: return type, parameter types and order.
2. Parameter semantics: `size` / `timeout` units (tick vs ms), boundary values (0 / negative).
3. **Return semantics**: is success `RT_EOK`(0), a byte count, or a pointer? This is the highest-frequency failure in this project.
4. Is the API actually present in this BSP? Documentation is not proof — read the `.c` implementation.

Cross-check with local `include/rtthread.h` + `src/ipc.c`. If they disagree with the docs, trust the local header and record the difference in `EXPERIMENT_NOTES.md`.

## WLAN framework layering (verified against local source)

```
app  ->  rt_wlan_connect / rt_wlan_disconnect / rt_wlan_set_mode / rt_wlan_start_ap   (mgnt layer)
      -> rt_wlan_dev_connect / rt_wlan_dev_ap_start / rt_wlan_dev_ap_stop             (dev layer, thin wrappers)
      -> rt_device_control(device, RT_WLAN_CMD_*) -> wlan->ops->wlan_xxx              (BSP function pointer table)
      -> drivers/drv_wifi.c -> ESP-IDF esp_wifi_*
```

Key local paths (RT root = `Z:/home/rtt/rt-thread-5.2.1`):

| Item | Path |
|---|---|
| `struct rt_wlan_dev_ops` | `components/drivers/wlan/dev_wlan.h:494` |
| `RT_WLAN_DEV_EVT_*` enum | `dev_wlan.h:59-73` |
| `rt_wlan_dev_ap_stop()` | `components/drivers/wlan/dev_wlan.c:207` |
| control dispatch (`AP_STOP` at `:800`) | `dev_wlan.c:743-830` |
| `rt_wlan_dev_indicate_event_handle()` | `dev_wlan.c:411` |
| `rt_wlan_set_mode()` (may issue `RT_WLAN_NONE`) | `dev_wlan_mgnt.c:663`, `:718-727` |
| `rt_wlan_connect()` | `dev_wlan_mgnt.c:880` (waits 10 s) |
| `rt_wlan_connect_adv()` | `dev_wlan_mgnt.c:979` |
| `rt_wlan_disconnect()` | `dev_wlan_mgnt.c:1062` (waits DISCONNECT event at `:1093`) |
| event handling CONNECT / FAIL / DISCONNECT | `dev_wlan_mgnt.c:420 / :452 / :467` |
| `RT_WLAN_CONNECT_WAIT_MS=10000` | `dev_wlan_mgnt.h:29` |
| official `wifi` msh command | `dev_wlan_cmd.c:824` |

**Important consequence**: official `rt_wlan_dev_*()` functions are thin wrappers. When an official API returns `RT_EOK` but nothing happens, read the corresponding function body in `drivers/drv_wifi.c`'s `ops` table — the interface is official, the implementation is BSP-provided.

## Documented API semantics used in this project

- `rt_wlan_connect()` is **blocking**; success means associated, not ready for data. Returns `RT_EOK` / `-RT_ERROR`.
- `rt_wlan_ap_stop()` is blocking; documentation says check whether AP is active before stopping.
- `rt_wlan_set_mode()`: one device per mode; the framework may first set a conflicting device to `RT_WLAN_NONE`.
- Events include `RT_WLAN_EVT_AP_START`, `AP_STOP`, `STA_CONNECTED`, `STA_CONNECTED_FAIL`, `STA_DISCONNECTED`.
- `rt_mq_recv()` returns `rt_ssize_t` (>0 byte count, `-RT_ETIMEOUT`); `rt_mq_send`, `rt_mb_recv`, `rt_event_recv`, `rt_sem_take` return `rt_err_t`.
