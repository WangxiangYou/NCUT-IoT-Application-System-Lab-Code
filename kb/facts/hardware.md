# Hardware Map

Authority: `applications/common/driver/*.h` (`#define` values) and `applications/common/driver/wsn_drivers.h` header comment.
Physical wiring is already recorded there; **the user will explicitly say so if it changes** — do not invent wiring.
Blocks marked AUTO are regenerated/verified by `python3 kb/tools/check_kb.py`.

<!-- AUTO:BEGIN pins -->
| Macro | Value | Source |
|---|---|---|
| `DHT11_PIN` | `2` | `applications/common/driver/drv_dht11.h:20` |
| `FAN_PWM_PIN` | `20` | `applications/common/driver/drv_fan.h:44` |
| `FAN_PWM_HZ` | `25000` | `applications/common/driver/drv_fan.h:47` |
| `FAN_DEV_NAME` | `"fan"` | `applications/common/driver/drv_fan.h:52` |
| `HCSR501_PIN` | `21` | `applications/common/driver/drv_hcsr501.h:18` |
| `IRTRANS_DEV_NAME` | `"uart1"` | `applications/common/driver/drv_irtrans.h:29` |
| `IRTRANS_BAUDRATE` | `9600` | `applications/common/driver/drv_irtrans.h:31` |
| `LDR_DEV_NAME` | `"adc"` | `applications/common/driver/drv_ldr.h:17` |
| `LDR_PIN` | `5` | `applications/common/driver/drv_ldr.h:19` |
| `LDR_ADC_CHANNEL` | `5` | `applications/common/driver/drv_ldr.h:21` |
| `RELAY_PIN` | `10` | `applications/common/driver/drv_relay.h:19` |
| `RELAY_ACTIVE_LEVEL` | `0` | `applications/common/driver/drv_relay.h:22` |
| `RGB_LED_PIN` | `8` | `applications/common/driver/drv_rgb.h:21` |
| `SERVO_PIN` | `15` | `applications/common/driver/drv_servo.h:22` |
| `SERVO_DEV_NAME` | `"servo"` | `applications/common/driver/drv_servo.h:24` |
| `SERVO_FREQ_HZ` | `50` | `applications/common/driver/drv_servo.h:26` |
<!-- AUTO:END pins -->

<!-- AUTO:BEGIN threads -->
| Macro | Value | Source |
|---|---|---|
| `PRIO_PIR` | `8` | `applications/common/config/exp3_cfg.h:50` |
| `PRIO_CTRL` | `12` | `applications/common/config/exp3_cfg.h:51` |
| `PRIO_RELAY` | `20` | `applications/common/config/exp3_cfg.h:52` |
| `PRIO_ENV` | `22` | `applications/common/config/exp3_cfg.h:53` |
| `PRIO_DISPLAY` | `25` | `applications/common/config/exp3_cfg.h:54` |
| `STACK_PIR` | `1024` | `applications/common/config/exp3_cfg.h:55` |
| `STACK_CTRL` | `1024` | `applications/common/config/exp3_cfg.h:57` |
| `STACK_RELAY` | `1024` | `applications/common/config/exp3_cfg.h:58` |
| `STACK_ENV` | `1536` | `applications/common/config/exp3_cfg.h:59` |
| `STACK_DISPLAY` | `1024` | `applications/common/config/exp3_cfg.h:60` |
| `STA_WORKER_PRIO` | `16` | `applications/common/components/net_sta/net_sta.c:44` |
| `STA_WORKER_STACK` | `2048` | `applications/common/components/net_sta/net_sta.c:47` |
<!-- AUTO:END threads -->

### User thread stack profile (2026-11-18 trim)

`list_thread` "max used" is the **historical high-water mark** (it scans the `#` fill pattern and never falls),
so it is the only trustworthy sizing input. Measured on hardware before the trim:

| Thread | Old stack | Measured peak | Old usage | New stack | New usage (projected) |
|---|---|---|---|---|---|
| `pir` | 1024 | ~430 B | ~42 % | 1024 | ~42 % |
| `ctrl` | 2048 | 328 B | 16 % | 1024 | 32 % |
| `relay` | 2048 | 348 B | 17 % | 1024 | 34 % |
| `env` | 2048 | 1085 B | 53 % | 1536 | 71 % |
| `display` | 3072 | 399 B | 13 % | 1024 | 39 % |
| `wifi_mg` | 2048 | ~1946 B | 95 % | **3072** | ~63 % |

Target band is 50–70 %: high enough not to be fragile, low enough to catch a regression.
`env` at 71 % is the tightest because it calls the DHT11 path; `relay` keeps headroom for `ldr_read()`'s `powf`.

- All six stacks come from `.heap` via `rt_thread_create()`. Trimming them buys **heap** for MQTT/lwIP,
  not static DRAM (see `memory-map.md`).
- `wifi_mg` was raised, not trimmed: 95 % is too close to overflow and the peak comes from the
  `wifi_drv_sta_connect()` scan/associate chain, which the app cannot shorten.
- `ap_dhcpd.c: s_dhcpd_tx_stack` is the **only** static stack array; it went 1536 -> 1280 in the same change.


## Fixed resources (not in the AUTO tables)

| Resource | Assignment | Note |
|---|---|---|
| UART0 | GPIO16 / GPIO17 | FinSH console, never reuse |
| UART1 | GPIO18 / GPIO19 | IR05T, 9600-8N1, `RT_DEVICE_FLAG_INT_RX` only |
| LEDC TIMER_0 / CH_0 | BSP device `pwm`, GPIO22 | fixed by `drivers/drv_pwm.c` |
| LEDC TIMER_1 / CH_1 | device `servo`, 50 Hz | channels on one LEDC timer share frequency |
| LEDC TIMER_2 / CH_2 | device `fan`, 25 kHz, 10 bit | do not mix with `servo` |
| GPIO8 | on-board WS2812B RGB LED | experiment 4 programming exercise (2); `RGB_LED_PIN` in `drv_rgb.h`; user-verified via `blink.TXT` |
| DHT11 GPIO2 | shares SPI2 MISO mux | `rt_pin_mode()` switches IO_MUX back to GPIO; SPI devices unused |

Constraints worth remembering:

- `RELAY_ACTIVE_LEVEL=0` means low-level trigger. `relay test` (3 x ON 500 ms / OFF 500 ms) is the first check when the relay does not actuate; `EXP3_RELAY_BOOT_TEST=1` runs the same test at boot.
- DHT11 read can block up to ~3 s, so it must never sit in a high-priority thread.
- LDR direction / `SEAT_LEAVE_LUX` still needs field calibration.
- DHT11 may need an external 10 K pull-up.
- Never open UART1 with `RT_DEVICE_FLAG_STREAM`: it rewrites `0x0A` into `0x0D 0x0A` and corrupts the 236-byte IR frame.

## Change protocol

1. Edit the `#define` in `applications/common/driver/drv_*.h`.
2. Update the table in the `wsn_drivers.h` header comment.
3. Run `python3 kb/tools/check_kb.py --update` then `--check` (must exit 0).
4. Rebuild `scons -j8` and confirm with `pins` in msh.
