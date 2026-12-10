# Interface map (current architecture)

**This file is the single table of "what an application is allowed to call".**
It is partly generated: the component table below is rewritten by
`python3 kb/tools/check_kb.py --update` from the actual `components/` tree, and
`check_kb.py` fails if it is stale. Sections outside the AUTO block are hand-written
and must be updated when an interface signature changes.

Entry point of the whole KB: `kb/INDEX.md`.

---

## 1. Three interface families

| Family | Header | Answers | Must never contain |
|---|---|---|---|
| **Device type** | `dev.h` (+ `dev_sensor/actuator/net/indicator.h`) | "what hardware exists, what can it do" | threads, IPC, scheduling, delays |
| **Runtime** | `run.h` (+ `run_log/task/ipc/time/cmd.h`) | "how things run" | any concrete peripheral, pin, ADC, PWM |
| **Service** | `svc_mqtt.h` | "application protocol over a device" | pins; also no thread of its own |

Application code includes exactly these three headers. It must not include
`drv_*.h`, `wifi_*`, `exp3_cfg.h`, or any `esp_` header.

Why a third family exists: MQTT is neither a device (no pins) nor a runtime facility
(creates no thread/IPC). Forcing it into either family blurs that family's definition.

---

## 2. Device type interfaces

### 2.1 Common base (`dev.h`)

```c
typedef struct dev dev_handle_t;
struct dev {
    const char *name;   /* for logging only — never branch on it */
    const void *ops;    /* ops table in .rodata */
    void       *priv;
};
static inline rt_bool_t dev_valid(const dev_handle_t *d);
```

All `*_init/read/set/...` entry points are **`static inline` forwarders** in the
header. Reason: a forwarding function with no state should not force every firmware
to link an extra "dev core" component — that would be an implicit dependency,
which contradicts "the assembly list is the truth".

### 2.2 Sensors (`dev_sensor.h`)

```c
typedef enum { SENSOR_UNIT_NONE, SENSOR_UNIT_LUX, SENSOR_UNIT_CELSIUS,
               SENSOR_UNIT_PERCENT, SENSOR_UNIT_BOOL } sensor_unit_t;

typedef struct {
    float       value;      /* primary quantity, unit below */
    float       aux;        /* secondary (e.g. humidity); only if aux_valid */
    rt_uint32_t raw;        /* raw sample, diagnostics */
    rt_uint8_t  unit;
    rt_uint8_t  aux_valid;
    rt_uint8_t  valid;      /* 0 => value/aux meaningless */
} sensor_sample_t;

typedef struct {
    rt_err_t (*init)(dev_handle_t *d);
    rt_err_t (*read)(dev_handle_t *d, sensor_sample_t *out);
    rt_err_t (*reconfig)(dev_handle_t *d);   /* NULL if not needed */
} sensor_ops_t;

extern const dev_handle_t dev_ldr, dev_dht11, dev_pir, dev_chip_temp;

rt_err_t sensor_init(const dev_handle_t *d);
rt_err_t sensor_read(const dev_handle_t *d, sensor_sample_t *out);
rt_err_t sensor_reconfig(const dev_handle_t *d);   /* RT_EOK if unsupported */
```

Notes:
- `aux_valid` exists because `aux == 0` is a legal reading (0 %RH).
- `reconfig` returns `RT_EOK` when the device has no such capability, so a
  mode-change broadcast does not fail because one sensor lacks it.
- `ldr_data_t`'s `mv` / `r_ohm` are **not** exposed; only `lux` is used by业务.

### 2.3 Actuators (`dev_actuator.h`)

```c
typedef struct {
    rt_err_t (*init)(dev_handle_t *d);
    rt_err_t (*set)(dev_handle_t *d, rt_int32_t value);   /* angle / duty / 0-1 */
    rt_err_t (*get)(dev_handle_t *d, rt_int32_t *value);
    rt_err_t (*write)(dev_handle_t *d, const void *buf, rt_size_t len); /* IR frames */
} actuator_ops_t;

extern const dev_handle_t dev_servo, dev_relay, dev_fan, dev_ir;

rt_err_t actuator_init/set/get/write(...);
```

Range is validated by each component and returns `-RT_EINVAL` on violation —
never silently clamped (silent clamping makes "set succeeded" a lie).
`dev_ir` fills `set`/`get` with `RT_NULL`; misuse returns `-RT_ENOSYS`.

### 2.4 Network (`dev_net.h`)

```c
typedef enum { NET_DOWN = 0, NET_CONNECTING, NET_UP } net_state_t;
typedef struct { net_state_t state; rt_int32_t rssi; rt_uint32_t ip; } net_status_t;

typedef struct {
    rt_err_t (*init)(dev_handle_t *d);
    rt_err_t (*open)(dev_handle_t *d, const char *ssid, const char *pwd);
    rt_err_t (*close)(dev_handle_t *d);
    rt_err_t (*status)(dev_handle_t *d, net_status_t *out);
    rt_err_t (*reconnect)(dev_handle_t *d);   /* STA only, NULL for AP */
} netdev_ops_t;

extern const dev_handle_t dev_sta, dev_ap;

rt_err_t net_init/open/close/status/reconnect(...);

typedef void (*net_prov_cb_t)(const char *ssid, const char *pwd);
rt_err_t net_prov_start(net_prov_cb_t cb);   /* provided by net_prov only */
```

Semantics that matter:
- **There is no `set_mode`.** The mode is chosen at assembly time, not runtime.
  A `net_sta` firmware has no AP code path at all.
- `net_open()` always tears down an existing link first; the old `wifi_if`
  returned "already in STA mode" and silently ignored new credentials.
- `net_status().ip` is a real address: `net_sta` runs DHCP itself.
- Credentials have exactly one path — the `net_open()` arguments.
- `net_prov_start()` makes no sense without an AP; it is declared here because
  provisioning only exists as a capability of a network device.

### 2.5 Indicators (`dev_indicator.h`)

```c
typedef enum { IND_IDLE = 0, IND_CLIENT_COUNT, IND_LINK_QUALITY } ind_code_t;

typedef struct {
    rt_err_t (*init)(dev_handle_t *d);
    rt_err_t (*show)(dev_handle_t *d, rt_uint8_t code, rt_int32_t level);
} indicator_ops_t;

extern const dev_handle_t dev_rgb;
rt_err_t indicator_init/show(...);
```

`level`'s meaning is decided by `code`; the component owns the display convention
(0 red / 1 green / ≥2 blue for client count; brightness for RSSI).

---

## 3. Runtime interfaces

### 3.1 Log (`run_log.h`)

```c
#define LOG_LINE_MAX 128
void log_printf(const char *fmt, ...);
void log_hex(const char *tag, const void *buf, rt_size_t len);
```

Thread-safe; internally degrades to unlocked output inside an ISR (mutex cannot be
taken there). Buffer on stack, no static RAM.

### 3.2 Task (`run_task.h`)

```c
typedef struct {
    const char *name;
    void      (*entry)(void *arg);
    void       *arg;
    rt_uint8_t  prio;
    rt_uint32_t stack;
    rt_uint32_t tick;
} task_cfg_t;

rt_err_t    task_start(const task_cfg_t *cfg);   /* -RT_EBUSY if name exists */
rt_err_t    task_stop(const char *name);
rt_ssize_t  task_dump(char *buf, rt_size_t len);
```

Static cost: an 8-slot table = 96 B, only in firmwares that assemble this component.

### 3.3 IPC (`run_ipc.h`)

Five primitives, **objects owned by the caller** (no global `s_evt` / `s_mb`):

```c
typedef struct rt_event        ipc_event_t;
typedef struct rt_messagequeue ipc_queue_t;
typedef struct rt_mailbox      ipc_mailbox_t;
typedef struct rt_mutex        ipc_mutex_t;
typedef struct rt_semaphore    ipc_sem_t;

#define IPC_WAIT_FOREVER (-1)
#define IPC_NO_WAIT      (0)

/* event */
ipc_event_init / detach / post / wait(set, opt, timeout_ms, *recv)
/* queue */
ipc_queue_init(q, name, buf, bufsz, msg_size) / detach / send / recv(*bytes)
/* mailbox (depth = number of mails, not bytes) */
ipc_mailbox_init(mb, name, pool, depth) / detach / send / recv
/* mutex / sem */
ipc_mutex_init/take/release ; ipc_sem_init/take/release
```

All timeouts are **milliseconds**; conversion to ticks happens inside. All `recv`
return `rt_err_t` (byte count goes out via a pointer) — this is what makes the
historical `while (rt_mq_recv(...) == RT_EOK)` bug impossible.

### 3.4 Time (`run_time.h`)

```c
void        run_delay_ms(rt_uint32_t ms);
rt_uint32_t run_ms(void);                              /* wrap-safe for diffs */
rt_bool_t   run_elapsed(rt_uint32_t start, rt_uint32_t ms);
```

### 3.5 Command (`run_cmd.h`)

No dispatcher — msh's symbol table is link-time only. This header只 registers
naming prefixes and the list of official names that must not be reused.

---

## 4. Service interface

### 4.1 MQTT (`svc_mqtt.h`)

```c
typedef struct {
    rt_uint32_t server_ip;      /* network order */
    rt_uint16_t server_port;
    const char *client_id;
    const char *username;       /* may be NULL */
    const char *password;       /* may be NULL */
    rt_uint16_t keepalive_s;
} mqtt_cfg_t;

typedef struct {
    rt_uint32_t rx_tcp;         /* frames whose dst port matched this session */
    rt_uint32_t rx_mismatch;    /* same peer, other port: leftovers of a previous session */
    rt_uint32_t connect_fails;  /* consecutive failed connects */
} mqtt_diag_t;

rt_err_t  mqtt_init(const mqtt_cfg_t *cfg);
rt_err_t  mqtt_set_downlink_cb(mqtt_down_fn cb);
rt_err_t  mqtt_set_subscribe_topics(const char *cmd_topic,
                                    const char *att_topic);  /* ≤ 88 B each, before connect */
rt_err_t  mqtt_connect(void);        /* blocking; -RT_EIO = no L3, -RT_ETIMEOUT */
rt_err_t  mqtt_publish(const char *topic, const char *payload);   /* QoS0, 5x3s retry */
rt_err_t  mqtt_publish_ex(const char *topic, const char *payload,
                          rt_uint32_t retry, rt_uint32_t ack_wait_ms);
void      mqtt_mark_down(void);      /* L3 gone: invalidate session immediately */
rt_err_t  mqtt_poll(void);           /* per-loop: ACKs, downlink, keepalive */
rt_bool_t mqtt_is_up(void);
void      mqtt_get_diag(mqtt_diag_t *out);
```

- Depends on `net_port` (L3 info + TX), never on `net_sta`.
- Creates no thread. `app_main.c` drives it from its main loop.
- **Subscriptions are per-platform, and they are the only phase-specific config.**
  Defaults are ThingsCloud (`command/send/+`, `attributes/push`); ThingsPanel overrides
  them with `mqtt_set_subscribe_topics("devices/command/<dn>/+",
  "devices/attributes/set/<dn>/+")` before `mqtt_connect()`. Each topic is copied, so a
  stack-local string is fine; > 88 B returns `-RT_EINVAL` (the app logs a warning and keeps
  the defaults).
- **`mqtt_connect()` marks the link UP *before* subscribing.** A rejected subscription
  (`SUBACK rc=0x80`) therefore leaves `mqtt_is_up() == TRUE` with a **dead downlink** while
  uplink keeps working. That is deliberate (a wrong ACL must not cause a reconnect storm),
  but it means "up" never implies "downlink works" — read the `SUBACK rc` line instead.
  `rc=0x80` is an ACL denial, not a framing error; see pit 64.
- `mqtt_diag_t.rx_mismatch` grows steadily after a reconnect: those are frames addressed to
  a local port of the previous session. Harmless, they stop once the broker notices the old
  socket is gone (up to 2 × keepalive).
- **`mqtt_mark_down()` is mandatory on link loss.** `s_link` is only cleared by
  keepalive timeout (2 × keepalive = 120 s here), so a WiFi drop otherwise leaves the
  session "UP" on a dead TCP: the app sees `mqtt_is_up() == TRUE`, never reconnects,
  and keeps publishing into a black hole. The app main loop calls this whenever
  `net_status()` reports `state != NET_UP`.
- `mqtt_publish_ex()` exists for the offline-cache replay path: it takes explicit retry
  and ACK-wait values so a known-bad link costs 2 × 1 s instead of the default
  5 × 3 s = 15 s, which would otherwise monopolise the caller's loop.

### 4.2 Data plane under the service (`net_port.h`) — component-internal

`svc_mqtt.h` is what the application sees; `net_port.h` is what protocol clients see.
The application must not include it. It exists because `drivers/drv_wifi.c` hands every
received frame to **one** weak symbol (`sta_netif_rx`), while three consumers need frames:
ARP, the DHCP client (UDP :68) and TCP/MQTT. `net_port` owns that symbol and fans out.

```c
typedef rt_bool_t (*net_port_ip_fn)(const rt_uint8_t *ip, rt_size_t ip_len);

rt_err_t net_port_init(rt_uint8_t wifi_if);              /* WIFI_IF_STA / WIFI_IF_AP */
rt_err_t net_port_rx_register(rt_uint8_t proto, rt_uint16_t dport,
                              const char *tag, net_port_ip_fn fn);  /* -RT_EFULL when full */
rt_err_t net_port_arp_register(const char *tag, net_port_arp_fn fn);
rt_err_t net_port_tx(const rt_uint8_t *frame, rt_size_t len);

/* L3 channel: written by the network device, read by protocol clients */
typedef struct { rt_uint32_t ip, gw; rt_uint8_t gw_mac[6]; rt_bool_t gw_mac_ok; } net_l3_t;
void     net_port_set_l3(const net_l3_t *l3);
rt_err_t net_port_get_l3(net_l3_t *out);

/* peer ARP: same-subnet direct routing (broker on the same hotspot) */
void         net_port_request_peer(rt_uint32_t ip);
rt_bool_t    net_port_get_peer_mac(rt_uint32_t ip, rt_uint8_t *out);

/* network-order helpers + checksums (DHCP and TCP both need them) */
net_port_rd16 / rd32 / wr16 / wr32 / csum / csum_l4
```

Design rules:
- Registration is **coarse** (`NET_PORT_ANY_PORT` = match protocol only) for TCP, because
  the local port changes on every reconnect; fine filtering stays inside the consumer.
- A rejected registration returns an error instead of silently dropping — otherwise the
  symptom is "registered but receives nothing".
- The BSP frees the RX buffer after the callback returns (`drv_wifi.c:178`); `net_port`
  must never retain the pointer or free it a second time.

---

## 5. Components in the tree

Generated from `applications/common/components/`. **Do not edit by hand** — change the
code, then run `python3 kb/tools/check_kb.py --update`.

<!-- AUTO:BEGIN components -->
| Component | Provides | Owns BSP weak symbol | Depends on |
|---|---|---|---|
| `actuator_fan` | `dev_fan` | - | - |
| `actuator_ir` | `dev_ir` | - | - |
| `actuator_relay` | `dev_relay` | - | - |
| `actuator_servo` | `dev_servo` | - | - |
| `indicator_rgb` | `dev_rgb` | - | - |
| `mqtt_client` | - | - | `net_port`, `run_log`, `run_time` |
| `net_ap` | `dev_ap` | `ap_dhcpd_rx` | `net_port`, `run_log`, `run_task`, `run_time` |
| `net_port` | - | `sta_netif_rx` | `run_log` |
| `net_prov` | - | `ap_http_rx` | `net_port`, `run_log` |
| `net_sta` | `dev_sta` | - | `net_port`, `run_log`, `run_task`, `run_time` |
| `run_ipc` | - | - | - |
| `run_log` | - | - | - |
| `run_task` | - | - | - |
| `run_time` | - | - | - |
| `sensor_chip_temp` | `dev_chip_temp` | - | - |
| `sensor_dht11` | `dev_dht11` | - | - |
| `sensor_ldr` | `dev_ldr` | - | - |
| `sensor_pir` | `dev_pir` | - | - |

_Total components in tree: 18._
<!-- AUTO:END components -->

Reading the table:
- **Provides** — the `dev_handle_t` instances that component exports. A component with
  no entry here is a runtime facility (e.g. `run_log`) or a service (`mqtt_client`).
- **Owns BSP weak symbol** — the firmware-wide unique symbol. Two components cannot own
  the same one; this is enforced by the linker, and by `net_sta`/`net_ap` being mutually
  exclusive at assembly time.
- **Depends on** — inferred from `#include "<component>.h"`. Component-to-component
  coupling only ever takes that form.

---

## 6. Assembly

```python
# applications/SConscript (excerpt — the real logic lives there)
# one branch per firmware; each reads its own components.list
if using_app_IoT_wsn_05_TP == 1:
    objs += _assemble_components(os.path.join(cwd, 'IoT_wsn_05_TP'), 'IoT_wsn_05_TP')
elif using_app_IoT_wsn_05_MQTT == 1:
    objs += _assemble_components(os.path.join(cwd, 'IoT_wsn_05'), 'IoT_wsn_05')
```

Rules the assembler enforces:
1. `components.list` is the truth. A component not listed contributes nothing.
2. `net_sta` + `net_ap` together → build aborts with an explicit message.
3. Missing dependency → link error naming the symbol (no silent auto-completion).
4. Component count > 24 → abort (catches a pasted directory listing).

## 7. Keeping this file current

| Change | What goes stale | Caught by |
|---|---|---|
| Component added/removed | §5 table | `check_kb.py` (AUTO block) |
| Component starts providing a `dev_*` | §5 "Provides" | `check_kb.py` |
| Interface signature changes | §2–§4 prose | **manual** — no automation |
| Assembly list changes | §5 note + lab entry | `check_kb.py` (memory-map experiments block) |

The last row is the honest gap: prose is not machine-checked. When a signature changes,
update it in the same commit — `SKILL.md` §7 lists this file under the sync triggers.
