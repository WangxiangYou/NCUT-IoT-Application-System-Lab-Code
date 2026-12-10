# MSH 命令手册 · TDY_C6

> 工程：`Z:/home/rtt/rt-thread-5.2.1/bsp/A__TDY_C6_master`（ESP32-C6 / RT-Thread 5.2.1）
> 本文档由 `msh_doc/gen_msh_doc.py` 维护：**AUTO 区块自动生成，详解章节人工维护**。
> 新增/改名/删除任何 `MSH_CMD_EXPORT` 后必须重跑脚本（见第 7 节），否则交付验证不通过。

## 0. 先读这一节

**命令名从哪来**：`MSH_CMD_EXPORT(func, desc)` 的 `func` 就是命令名，`desc` 只是 `help` 里的说明；
要别名必须用 `MSH_CMD_EXPORT_ALIAS(func, name, desc)`。**不要凭 usage 文案猜命令名。**

**表格里"本固件"是什么意思**：`applications/SConscript` 里一次只能有一个 `using_app_xxx=1`，
那个开关决定哪个实验参与编译。✅ = 该命令真的在这个固件里（ELF 的 `__fsym_` 符号为证）；
❌ = 源码存在但属于别的实验分支，当前固件里敲了只会报 `command not found`。

**验证命令是否真的编进固件**（不要只看源码）：

```bash
grep -a -o "__fsym_[a-zA-Z0-9_]*" rtthread.elf | sort -u
```

**所有命令都在 msh 里跑**：串口（115200 8N1）敲 `help` 看全量列表，`help <cmd>` 看单条说明。

## 1. 当前固件概况

<!-- AUTO:BEGIN meta -->
- 生成时间：2026-12-01 22:35:23
- 当前固件开关：`using_app_IoT_wsn_06_Proj2=1`
- 源码命令总数：57 条（本固件 0 条 / 其它实验 57 条）
- ELF 实测命令总数：25 条（rtthread.elf）
<!-- AUTO:END meta -->

## 2. 当前固件命令总览

<!-- AUTO:BEGIN overview -->
_（当前固件没有自有 msh 命令）_
<!-- AUTO:END overview -->

## 3. 命令详解

> 本章只覆盖"本固件"的自有命令。命令函数只做两件事之一：
> **投邮箱**（控制类，交给 `ctrl` 线程串行执行）或**读快照**（查询类，加锁拷贝 `g_state`）。
> 因此控制类命令敲完不会立刻有回显，效果在下一个日志周期（1 s）里体现。

### 3.1 传感器与状态查询

#### sensor · 打印一次传感器快照

| 项 | 内容 |
|---|---|
| 语法 | `sensor` |
| 参数 | 无（多敲的参数被忽略） |
| 路径 | 加锁拷贝 `g_state` → 单行打印，不唤醒任何线程 |
| 源码 | `applications/IoT_wsn_03/exp3_cmd.c` |

输出样例：

```
[SENSOR] lux=42 relay=OFF T=26.3C RH=58% CHIP=41.2C servo=90 fan=0% pir_level=0 pir_edges=17
```

字段含义：`lux` 光敏 ADC 换算值、`relay` 继电器当前状态、`T/RH` DHT11 温湿度、
`CHIP` 芯片内部结温、`servo/fan` 执行器当前值、`pir_level` PIR 电平、`pir_edges` 上电以来边沿总数。

注意：DHT11 最坏 3 s 才更新一次，刚上电 `T/RH` 可能是 0，等一个 `EXP3_ENV_PERIOD_MS`(5000 ms) 再看。

#### flow · 打印线程阻塞点与 IPC 用量

| 项 | 内容 |
|---|---|
| 语法 | `flow` |
| 参数 | 无 |
| 路径 | 读快照后打印三行：线程阻塞方式、IPC 计数、继电器判定上下文 |
| 源码 | `applications/IoT_wsn_03/exp3_cmd.c` |

```
[FLOW] threads: pir_evt(8)=sem  ctrl(12)=mailbox  relay_evt(20)=mdelay(200ms)  env_smp(22)=mdelay(5000ms)  display(25)=event(1000ms)
[FLOW] IPC: mq=12/5 max-batch=3  mb=4 max-batch=1  evt=0x3  ir-mtx=held-on-demand  state-mtx=held-on-demand
[FLOW] relay: lux=42 thresholds=35/50 state=OFF
```

- `mq=pir/env`：消息队列累计条数；`max-batch` 是单轮排空的最大条数（用来证明"排队不丢"）。
- `mb=cmd max-batch`：邮箱累计命令数与单轮最大批。
- `evt=0x3`：事件集当前位（bit0 PIR / bit1 ENV），只作叫醒，不携带数据。
- `relay: lux/thresholds`：当前光照与吸合/断开双阈值，用来解释继电器为什么动作或不动作。

#### bench · 打印调度与 IPC 统计

| 项 | 内容 |
|---|---|
| 语法 | `bench` |
| 参数 | 无 |
| 路径 | 读快照，打印唤醒次数、消息时延、批处理深度 |
| 源码 | `applications/IoT_wsn_03/exp3_cmd.c` |

```
[BENCH] wake: pir=31 ctrl=6 relay=302 env=7 display=12
[BENCH] msg latency ms: min=1 max=4 avg=2 samples=39
[BENCH] queue max-batch=3  mailbox max-batch=1  pir=39 env=7  cmd=6  ir-frames=0
```

时延 = 生产者 `rt_mq_send` 时刻到消费者取出时刻的差值（`exp3_msg_t.tick` 字段），
是实验三"消息队列比共享变量更可测"的证据。

#### pins · 打印编译期引脚分配

| 项 | 内容 |
|---|---|
| 语法 | `pins` |
| 参数 | 无 |
| 路径 | 直接打印宏，不访问硬件 |
| 源码 | `applications/IoT_wsn_03/exp3_cmd.c` |

```
[PINS] PIR=21 DHT11=2 LDR=5(ADC1_CH5) RELAY=10 SERVO=15 FAN=20
[PINS] IR05T device=uart1 @9600-8N1 (TX/RX from rtconfig.h: 18/19)
[PINS] LEDC: pwm=T0/GPIO22  servo=T1/GPIO15  fan=T2/GPIO20
```

用来核对"代码里的引脚"和"你手上的杜邦线"是否一致，避免接错后去查代码。

### 3.2 执行器控制（走邮箱）

#### servo · 设置舵机角度

| 项 | 内容 |
|---|---|
| 语法 | `servo <0-180>`；`servo` 不带参数 = 查询当前角度 |
| 参数 | 角度，单位度，整数，范围 0~180，越界打印 `angle out of range` |
| 路径 | `rt_mb_send(CMD_SERVO)` → `ctrl` 线程 → `servo_set_angle()`（LEDC T1/CH1，50 Hz，GPIO15） |
| 回显 | 无（异步）。查询用 `servo` 或 `sensor` |
| 源码 | `applications/IoT_wsn_03/exp3_cmd.c` |

```bash
msh >servo          # servo: 90 deg (usage: servo 0-180)
msh >servo 45       # 只投邮箱，ctrl 线程下一轮执行
msh >servo 200      # angle out of range
```

注意：舵机是 50 Hz PWM，脉宽 500~2500 µs 对应 0~180°。**不要用 `pwm` 命令去改 servo 通道**，
会和 `drv_servo` 抢同一个 LEDC 定时器。

#### fan · 设置风扇占空比

| 项 | 内容 |
|---|---|
| 语法 | `fan <0-100>`；`fan` 不带参数 = 查询当前占空比 |
| 参数 | 百分比整数 0~100，越界打印 `duty out of range` |
| 路径 | `rt_mb_send(CMD_FAN)` → `ctrl` 线程 → `fan_set_duty()`（LEDC T2/CH2，25 kHz，10 bit，GPIO20） |
| 回显 | 无（异步） |
| 源码 | `applications/IoT_wsn_03/exp3_cmd.c` |

```bash
msh >fan            # fan: 0% (usage: fan 0-100)
msh >fan 60
```

25 kHz 是刻意选的：超出人耳可听范围，风扇不会啸叫。

#### relay · 继电器自检

| 项 | 内容 |
|---|---|
| 语法 | `relay test`；其它参数/无参数打印 usage |
| 参数 | 只认 `test` |
| 路径 | `rt_mb_send(CMD_RELAY_TEST)` → `ctrl` 线程执行 3 次（吸合 500 ms / 断开 500 ms） |
| 回显 | 入队成功打印 `[CMD] relay test queued: 3 x (ON 500ms / OFF 500ms)` |
| 源码 | `applications/IoT_wsn_03/exp3_cmd.c` |

执行期间 `g_relay_test=1`，`relay_evt` 线程暂停按光照自动控制，避免 200 ms 周期把测试状态覆盖掉。

这条命令是**排查继电器不动作**的第一手段：能听到"嗒嗒嗒"三声说明接线与极性都对，
问题在业务判定（阈值/光敏方向）；完全没声音则是接线、`RELAY_ACTIVE_LEVEL`（低电平触发=0）
或供电问题。上电时还有一次同样的自检（`EXP3_RELAY_BOOT_TEST=1`）。

#### ir · 发送红外遥控帧

| 项 | 内容 |
|---|---|
| 语法 | `ir list` / `ir <1-16>` / `ir <alias>` |
| 参数 | 索引 **从 1 开始**（不是 0），或下表别名 |
| 路径 | 查询走 `ir list`；发送走 `rt_mb_send(CMD_IR, idx)` → `ctrl` 线程取 `s_ir_mtx` 后经 UART1 发 236 字节帧 |
| 回显 | 无（异步）；非法别名打印 `unknown frame: xxx` |
| 源码 | `applications/IoT_wsn_03/exp3_cmd.c`（码表 `applications/common/ac_codes.h`） |

码表（`ir list` 的实际输出，共 16 帧）：

| 索引 | 别名 | 含义 |
|---|---|---|
| 1 | `on` | 开（状态 26 度制冷） |
| 2 | `off` | 关 |
| 3 | `up` | 升温 |
| 4 | `down` | 降温 |
| 5 | `swing_on` | 开启扫风 |
| 6 | `swing_off` | 关闭扫风 |
| 7 | `timer4h` | 定时 4 小时关 |
| 8 | `fan_low` | 低风速 |
| 9 | `fan_mid` | 中风速 |
| 10 | `fan_high` | 高风速 |
| 11 | `wind_up` | 关闭扫风后手动扫风，风向上 |
| 12 | `wind_down` | 风向向下 |
| 13 | `wind_mid` | 风向向中 |
| 14 | `dry` | 除湿模式（25 度低速扫风） |
| 15 | `vent` | 通风（低速，27 度，自动扫风） |
| 16 | `cool` | 制冷（自动策略用） |

```bash
msh >ir list
msh >ir 1
msh >ir cool
```

注意：UART1 以 `RT_DEVICE_FLAG_INT_RX` 打开，**绝不能加 `RT_DEVICE_FLAG_STREAM`**，
否则帧里的 `0x0A` 会被改写成 `0x0D 0x0A`，空调收到的是坏帧。发送必须持 `s_ir_mtx` 独占，
因为一帧 236 字节在 9600 波特率下要 240 ms 左右，两帧交错就废了。

### 3.3 运行参数与 WiFi

#### report · 设置显示刷新周期

| 项 | 内容 |
|---|---|
| 语法 | `report <1-60>`；`report` 不带参数 = 查询当前周期 |
| 参数 | 秒，整数 1~60，越界打印 `seconds out of range (1-60)` |
| 路径 | 直接改全局 `g_report_period_ms`，`display` 线程下次唤醒时生效 |
| 回显 | `[CMD] report period = 3 s (effective on next display wake)` |
| 源码 | `applications/IoT_wsn_03/exp3_cmd.c` |

注意：这是唯一一条**不加锁直接写全局**的命令，因为 `rt_uint32_t` 在本平台是原子读写，
且 `display` 线程只在唤醒时读一次；改完最多晚一个旧周期生效。

#### wmode · WiFi 模式切换与配网

| 项 | 内容 |
|---|---|
| 语法 | `wmode ap` / `wmode sta` / `wmode next` / `wmode status` / `wmode clear` / `wmode cred <ssid> <pwd>` / `wmode reset` / `wmode probe` / `wmode ps [none\|min\|max]` |
| 参数 | 见下 |
| 路径 | 只投命令邮箱 `s_wifi_cmd_mb`（4 B × 8，阻塞投递不可丢），动作全部在 `wifi_mgr` 线程（prio 14）执行；WiFi 事件走位图合并不占邮箱 |
| 回显 | 无（异步）；无参数或未知子命令打印 help |
| 源码 | `applications/IoT_wsn_04/wifi_app.c`（动作在 `wifi_mgr.c`） |

| 子命令 | 作用 |
|---|---|
| `ap` | 板子开热点 `word_esp32` / `10244096` / ch1，内置帧级 DHCP+ARP 服务器，客户端拿到 10.10.0.100+ |
| `sta` | 连接外部热点（优先用 NVS 里的凭证，没有则用宏 `word_phone` / `ygq20050228`）；掉线按 1/2/4/8/16 s 指数退避重连并打印次数，5 次后停止并回 AP |
| `next` | 配网模式：先开 AP + HTTP 表单服务器，手机浏览器打开 `http://10.10.0.1/` 提交凭证 → 存 NVS → 自动切 STA |
| `status` | 打印当前模式、AP 是否在跑、STA 是否连上、省电等级；**AP/NEXT 下打印设备列表（MAC+RSSI）并与事件计数交叉校验**；**STA 已连接时打印自身 RSSI** |
| `clear` | 只清掉 NVS 里的凭证，不切模式；下次 `sta` 回落到宏默认值 |
| `cred <ssid> <pwd>` | 运行时设置 STA 凭证并存 NVS，随后自动 AP→STA；参数不足 3 个则打印 help |
| `reset` | 清掉 NVS 凭证**并强制切回 AP**（与 `clear` 的差别）；用于重新配网 |
| `probe` | 只读诊断：模式、退避计数/是否激活/剩余时间、主动断开标志、AP 客户端数、NVS 凭证有无、tick。不改任何状态，供探针 B 贴日志用 |
| `ps [none\|min\|max]` | WiFi 省电等级（**仅 STA 生效**）：`none`=关闭（默认）、`min`=每个 DTIM 醒来、`max`=按 listen_interval 醒来最省电。不带参数=查询当前等级。打印 `request/ret/readback` 三段，readback 为 `esp_wifi_get_ps()` 实际生效值 |

```bash
msh >wmode status
msh >wmode next          # 手机连 word_esp32 后浏览器打开 http://10.10.0.1/
msh >wmode cred word_phone ygq20050228
msh >wmode reset         # 忘了旧凭证 / 想重新配网
msh >wmode probe         # 掉线重连时贴这段日志给排查
msh >wmode ps min        # 进省电（仅 STA），再 wmode status 看 readback
msh >wmode ps            # 只查询当前等级
```

注意：

- 命令名是 `wmode` 而不是 `wifi`：**官方 `dev_wlan_cmd.c` 已经占用了 `wifi`**，
  同名的第二条会被链接器按字典序只保留一条，行为不可预测。
- `sta` 的凭证**优先取 NVS**：以前配过网（`wmode next` 提交过表单）的话，
  改 `wifi_cfg.h` 的宏不会生效，必须先 `wmode clear` 再 `wmode sta`。
- ESP32-C6 **只支持 2.4 GHz**：手机热点只开 5 GHz 会扫不到，需在手机热点设置里
  改成 2.4 GHz（或"最大兼容性"）。
- `http://10.10.0.1/` 不是网站，是设备自建局域网的私有地址；网页只是 `net_httpd.c` 里的
  HTML 字符串常量，换别的 WiFi 打不开是正常现象。
- 模式切换是"停旧的 → 等 500 ms → 起新的"，切换期间日志会断 0.5 s 左右。
- 本 BSP 单模式二选一，没有 APSTA；`ap` 与 `sta` 不能同时成立。
- **上电直接进 STA**：NVS 里有凭证时 `wifi_app_init()` 会自动把默认模式从 AP 改成 STA，
  无需再次配网；仍可用 `wmode ap/next` 强制回配网，`wmode reset` 清凭证回 AP。
- **指数退避重连**：断连事件启动序列，`wifi_app_poll()` 按 1/2/4/8/16 s 到点执行，
  每次打印 `reconnect #N/5`；连接成功计数清零，第 5 次仍失败则停止并自动回 AP。
  主动 `wmode ap/reset` 会封锁退避，不会反向发起 STA 重连。
  熔断开关 `EXP4_RETRY_PROBE=0`（`wifi_cfg.h`）可一键退回旧的固定 10 s 轮询。
- **省电等级只在 STA 生效**：`esp_wifi_set_ps()` 对 AP 无效，AP 下执行 `wmode ps`
  会直接提示 `only effective in STA mode`。上电 `drv_wifi` init 时 WiFi 可能还没起来
  （`0x3001`），因此等级会在 STA 连接成功后自动补发一次，`readback` 才是准的。
- **RSSI 指示灯**：STA 已连接时每 2 s 采样一次，RGB 绿色亮度表示强度
  （≥-50 dBm 满亮，-50~-90 线性衰减，≤-90 最低可见），断开即熄灭；
  AP/NEXT 模式仍是"客户端数=红/绿/蓝"。亮度变化 <2 级不刷新，避免闪烁。

## 4. 其它实验的专属命令

> 这些命令在源码里存在，但**不属于当前固件**（开关没编它们）。
> 换实验时先把 `applications/SConscript` 里对应开关改成 1，重编译后再看这张表。

<!-- AUTO:BEGIN others -->
| 命令 | 说明（源码 desc） | 所在实验 | 源文件:行 |
|---|---|---|---|
| `ir` | IR05T code test: ir list \| ir <1-15\|alias> \| ir all | 01_blink_LED（红外测试台） | `01_blink_LED/blink_main.c:115` |
| `wmode` | WiFi mode: ap sta next status clear cred reset probe ps | _archive_20261121 | `_archive_20261121/wifi_app.c:783` |
| `rgb` | RGB driver probe: rgb <raw\|cur> <off\|red\|green\|blue\|white> | rgb_probe | `rgb_probe/rgb_probe_main.c:312` |
| `bench` | print scheduling and IPC statistics | 公共模块 common/ | `common/thread/exp3_cmd.c:216` |
| `fan` | set fan duty 0 to 100 via mailbox | 公共模块 common/ | `common/thread/exp3_cmd.c:131` |
| `flow` | print thread blocking points and IPC usage | 公共模块 common/ | `common/thread/exp3_cmd.c:192` |
| `ir` | send IR frame by index or alias | 公共模块 common/ | `common/thread/exp3_cmd.c:91` |
| `pins` | print compiled-in GPIO assignment | 公共模块 common/ | `common/thread/exp3_cmd.c:228` |
| `relay` | relay self-test: toggle 3 times | 公共模块 common/ | `common/thread/exp3_cmd.c:145` |
| `report` | set display refresh period in seconds | 公共模块 common/ | `common/thread/exp3_cmd.c:250` |
| `sensor` | print sensor snapshot | 公共模块 common/ | `common/thread/exp3_cmd.c:170` |
| `servo` | set servo angle 0 to 180 via mailbox | 公共模块 common/ | `common/thread/exp3_cmd.c:112` |
| `broadcast` | Send broadcast message: broadcast [msg] | 基础实验 · ieee802154_comm | `Elementary_Experiments/ieee802154_comm/comm_sender_main.c:466` |
| `comm_help` | Show communication commands help | 基础实验 · ieee802154_comm | `Elementary_Experiments/ieee802154_comm/comm_sender_main.c:566` |
| `exp` | Run experiment: exp <1\|2\|3\|all> | 基础实验 · ieee802154_comm | `Elementary_Experiments/ieee802154_comm/comm_sender_main.c:518` |
| `multicast` | Send multicast message: multicast [msg] | 基础实验 · ieee802154_comm | `Elementary_Experiments/ieee802154_comm/comm_sender_main.c:485` |
| `rx_groups` | Show multicast groups | 基础实验 · ieee802154_comm | `Elementary_Experiments/ieee802154_comm/comm_receiver_main.c:331` |
| `rx_help` | Show receiver help | 基础实验 · ieee802154_comm | `Elementary_Experiments/ieee802154_comm/comm_receiver_main.c:356` |
| `rx_info` | Show receiver node information | 基础实验 · ieee802154_comm | `Elementary_Experiments/ieee802154_comm/comm_receiver_main.c:284` |
| `rx_reset` | Reset receiver statistics | 基础实验 · ieee802154_comm | `Elementary_Experiments/ieee802154_comm/comm_receiver_main.c:346` |
| `rx_stats` | Show receiver statistics | 基础实验 · ieee802154_comm | `Elementary_Experiments/ieee802154_comm/comm_receiver_main.c:305` |
| `set_addr` | Set local address: set_addr <hex_addr> | 基础实验 · ieee802154_comm | `Elementary_Experiments/ieee802154_comm/comm_receiver_main.c:374` |
| `stats` | Show communication statistics | 基础实验 · ieee802154_comm | `Elementary_Experiments/ieee802154_comm/comm_sender_main.c:528` |
| `stop` | Stop current experiment | 基础实验 · ieee802154_comm | `Elementary_Experiments/ieee802154_comm/comm_sender_main.c:539` |
| `target` | Set unicast target: target <addr> | 基础实验 · ieee802154_comm | `Elementary_Experiments/ieee802154_comm/comm_sender_main.c:556` |
| `unicast` | Send unicast message: unicast [addr] [msg] | 基础实验 · ieee802154_comm | `Elementary_Experiments/ieee802154_comm/comm_sender_main.c:447` |
| `b` | Send broadcast message: b [msg] | 基础实验 · wsn_02_IEEE802154 | `Elementary_Experiments/wsn_02_IEEE802154/comm_sender_main.c:464` |
| `broadcast` | Send broadcast message: broadcast [msg] | 基础实验 · wsn_02_IEEE802154 | `Elementary_Experiments/wsn_02_IEEE802154/comm_sender_main.c:465` |
| `exp` | Run experiment: exp 1 \| exp 2 \| exp 3 \| exp all | 基础实验 · wsn_02_IEEE802154 | `Elementary_Experiments/wsn_02_IEEE802154/comm_sender_main.c:522` |
| `h` | Show communication commands help | 基础实验 · wsn_02_IEEE802154 | `Elementary_Experiments/wsn_02_IEEE802154/comm_sender_main.c:598` |
| `m` | Send multicast message: m [msg] | 基础实验 · wsn_02_IEEE802154 | `Elementary_Experiments/wsn_02_IEEE802154/comm_sender_main.c:484` |
| `multicast` | Send multicast message: multicast [msg] | 基础实验 · wsn_02_IEEE802154 | `Elementary_Experiments/wsn_02_IEEE802154/comm_sender_main.c:485` |
| `q` | Stop current experiment | 基础实验 · wsn_02_IEEE802154 | `Elementary_Experiments/wsn_02_IEEE802154/comm_sender_main.c:569` |
| `r` | Reset communication statistics | 基础实验 · wsn_02_IEEE802154 | `Elementary_Experiments/wsn_02_IEEE802154/comm_sender_main.c:557` |
| `reset` | Reset communication statistics | 基础实验 · wsn_02_IEEE802154 | `Elementary_Experiments/wsn_02_IEEE802154/comm_sender_main.c:558` |
| `rx_groups` | Show multicast groups | 基础实验 · wsn_02_IEEE802154 | `Elementary_Experiments/wsn_02_IEEE802154/comm_receiver_main.c:331` |
| `rx_help` | Show receiver help | 基础实验 · wsn_02_IEEE802154 | `Elementary_Experiments/wsn_02_IEEE802154/comm_receiver_main.c:356` |
| `rx_info` | Show receiver node information | 基础实验 · wsn_02_IEEE802154 | `Elementary_Experiments/wsn_02_IEEE802154/comm_receiver_main.c:284` |
| `rx_reset` | Reset receiver statistics | 基础实验 · wsn_02_IEEE802154 | `Elementary_Experiments/wsn_02_IEEE802154/comm_receiver_main.c:346` |
| `rx_stats` | Show receiver statistics | 基础实验 · wsn_02_IEEE802154 | `Elementary_Experiments/wsn_02_IEEE802154/comm_receiver_main.c:305` |
| `s` | Show communication statistics | 基础实验 · wsn_02_IEEE802154 | `Elementary_Experiments/wsn_02_IEEE802154/comm_sender_main.c:545` |
| `set_addr` | Set local address: set_addr <hex_addr> | 基础实验 · wsn_02_IEEE802154 | `Elementary_Experiments/wsn_02_IEEE802154/comm_receiver_main.c:374` |
| `stats` | Show communication statistics | 基础实验 · wsn_02_IEEE802154 | `Elementary_Experiments/wsn_02_IEEE802154/comm_sender_main.c:546` |
| `stop` | Stop current experiment | 基础实验 · wsn_02_IEEE802154 | `Elementary_Experiments/wsn_02_IEEE802154/comm_sender_main.c:570` |
| `t` | Set unicast target: t <addr> | 基础实验 · wsn_02_IEEE802154 | `Elementary_Experiments/wsn_02_IEEE802154/comm_sender_main.c:587` |
| `target` | Set unicast target: target <addr> | 基础实验 · wsn_02_IEEE802154 | `Elementary_Experiments/wsn_02_IEEE802154/comm_sender_main.c:588` |
| `u` | Send unicast message: u [addr] [msg] | 基础实验 · wsn_02_IEEE802154 | `Elementary_Experiments/wsn_02_IEEE802154/comm_sender_main.c:444` |
| `unicast` | Send unicast message: unicast [addr] [msg] | 基础实验 · wsn_02_IEEE802154 | `Elementary_Experiments/wsn_02_IEEE802154/comm_sender_main.c:445` |
| `change_minus` | Decrease manual offset 3000us | 基础实验 · wsn_04_TPSN | `Elementary_Experiments/wsn_04_TPSN/TimeSyncRequester_main.c:413` |
| `change_plus` | Increase manual offset 3000us | 基础实验 · wsn_04_TPSN | `Elementary_Experiments/wsn_04_TPSN/TimeSyncRequester_main.c:412` |
| `send` | Send timesync request | 基础实验 · wsn_04_TPSN | `Elementary_Experiments/wsn_04_TPSN/TimeSyncRequester_main.c:411` |
| `status` | Show timesync status | 基础实验 · wsn_04_TPSN | `Elementary_Experiments/wsn_04_TPSN/TimeSyncRequester_main.c:410` |
| `lux` | print light sensor status (ADC/mV/Lux) | 实验二 · 传感器采集 | `IoT_wsn_02/Sensor_main.c:176` |
| `pir` | print PIR motion status | 实验二 · 传感器采集 | `IoT_wsn_02/Sensor_main.c:169` |
| `rpt` | auto report control: rpt <on\|off> [ms] | 实验二 · 传感器采集 | `IoT_wsn_02/Sensor_main.c:242` |
| `sensor` | print all sensors status | 实验二 · 传感器采集 | `IoT_wsn_02/Sensor_main.c:162` |
| `servo` | set servo angle: servo <0-180> | 实验二 · 传感器采集 | `IoT_wsn_02/Sensor_main.c:207` |
<!-- AUTO:END others -->

## 5. 官方与框架命令（ELF 实测）

<!-- AUTO:BEGIN elf -->
**自有命令 0 条**：—

**官方 / 框架命令 25 条**：`adc`、`cat`、`cd`、`clear`、`cp`、`df`、`echo`、`free`、`help`、`list`、`ls`、`mcu_uart_debug_state`、`mkdir`、`mkfs`、`mount`、`mv`、`pin`、`ps`、`pwd`、`pwm`、`rm`、`tail`、`umount`、`version`、`wifi`
<!-- AUTO:END elf -->

常用几条的用法（这些是 RT-Thread 官方实现，源码在 `../../components/`，**不要改**）：

| 命令 | 用法 | 说明 |
|---|---|---|
| `help` | `help` / `help <cmd>` | 列出全部命令 / 看单条说明 |
| `list` | `list thread` / `list device` / `list sem` / `list mutex` / `list mq` / `list timer` / `list fd` | 内核对象枚举，排错第一入口 |
| `ps` | `ps` | 线程状态、优先级、剩余栈、CPU 占用 |
| `free` | `free` | 堆内存用量 |
| `version` | `version` | 内核版本与编译时间 |
| `pin` | `pin mode <pin> output` / `pin read <pin>` / `pin write <pin> high` | 直接操作 GPIO，验证接线 |
| `pwm` | `pwm probe <dev>` / `pwm set <ch> <period> <pulse>` / `pwm enable <ch>` | 直接操作 PWM，注意别和 `drv_servo`/`drv_fan` 抢通道 |
| `adc` | `adc probe <dev>` / `adc enable <ch>` / `adc read <ch>` / `adc voltage <ch>` | 直接读 ADC，可用于光敏标定 |
| `wifi` | `wifi status` / `wifi scan` / `wifi join <ssid> <pwd>` / `wifi ap <ssid> <pwd>` / `wifi disc` / `wifi ap_stop` | 官方 WLAN 命令；**与实验四的 `wmode` 并存，两者会互相干扰，同一时刻只用一套** |
| `mcu_uart_debug_state` | 直接敲 | BSP 作者加的 UART 调试状态打印 |
| 文件系统 | `ls` `cd` `pwd` `cat` `mkdir` `rm` `mv` `cp` `df` `mkfs` `mount` `umount` `tail` `echo` | 已编入，但**是否有可挂载的文件系统取决于分区配置**，别默认能用 |

`list device` 是判断"驱动有没有注册成功"的硬证据，比在 `strings` 里搜设备名可靠。

## 6. 命令命名与冲突规则

1. **命令名 = `MSH_CMD_EXPORT` 的第一个参数**，不是 usage 文案里的写法，也不是函数名之外的任何东西。
2. **不要和官方命令撞名**。已被占用的常见短名：`wifi`、`pin`、`pwm`、`adc`、`ps`、`free`、
   `list`、`help`、`version`、`ls`、`cd`、`rm`、`mv`、`cp`、`df`、`echo`、`clear`、`tail`、`mount`。
   实验四因此用 `wmode`；实验三的 `sensor`/`servo`/`fan`/`relay`/`ir` 与官方不冲突（已用 `help` 核对）。
3. **一个名字只能有一条命令**。同名重复注册不会报错，但链接后只剩一条，属于隐蔽故障。
4. **usage 文案必须和实现一致**：改了参数范围就同时改 `usage:` 字符串，否则手册和实测对不上。
5. **跨实验复用不要复制命令函数**：抽到 `applications/common/`，否则两份命令会不同步。
6. 命令函数里**不要做重活**：控制类只投邮箱，查询类只读快照。
   回调/中断上下文里绝对不能调用含互斥量的 `EXP3_PRINT`。

## 7. 新增或修改 msh 命令后的同步流程

```
改代码 → 编译通过 → 跑生成器 → 补详解 → 再跑 --check → 交付
```

```bash
cd Z:/home/rtt/rt-thread-5.2.1/bsp/A__TDY_C6_master

# 1) 重新生成 AUTO 区块（总览表 / 其它实验表 / ELF 实测清单 / 元信息）
python msh_doc/gen_msh_doc.py

# 2) 按提示补写 #### <命令> · 标题 详解小节，然后只校验
python msh_doc/gen_msh_doc.py --check
```

脚本的判定规则：

- 本固件的每条命令，手册里必须有 `#### <命令> · <标题>` 小节，缺一条 → 退出码 1 并列出清单；
- 手册里有详解但源码里已经没有的命令（改过名/删过）→ 退出码 1，提示删小节；
- 源码属于本固件但 ELF 里没有对应符号 → 警告"可能没重新编译"。

`--check` 只读不写，适合挂在交付验证的最后一步。

## 8. 已知问题

| 现象 | 原因 / 处理 |
|---|---|
| 敲命令报 `command not found` | 该命令属于别的实验分支（总览表里 ❌），当前开关没编它 |
| 控制类命令敲完没反应 | 正常：只投了邮箱，等 `ctrl` 线程执行，1 s 内看日志或 `sensor` |
| `[CMD] mailbox full, try again` | 邮箱 8 格满了，命令被丢弃，隔几十毫秒重发 |
| 继电器 `relay test` 有声音但业务不动作 | 接线/极性没问题，查 `flow` 里的 `lux` 与 `thresholds`，或光敏方向接反 |
| `wmode` 与官方 `wifi` 同时用 | 两者都操作 `wlan0/wlan1`，会互相打断，同一时刻只用一套 |
| `wmode sta` 连的不是宏里写的 SSID | NVS 里有旧凭证，`cfg_store_load()` 优先。先 `wmode clear` 再 `wmode sta` |
| `wmode sta` 一直连不上、扫描也看不到 | ESP32-C6 只支持 2.4 GHz，手机热点只开 5 GHz 时扫不到，改热点频段 |
| `wmode next` / `wmode ap` 切换后断言崩溃 `(obj != object)` | 已修（2026-11-13）：`ap_dhcpd_init()` 每次都会 `rt_thread_init` 同一个静态线程对象；改为只建一次 |
| 模式切来切去后连不上热点、几乎"只能连一次"、偶发 `-3` | 已修（2026-11-13 环境移植，坑 49）：BSP `drv_wlan_ap_stop()` 空实现、断连回调无条件重连、`s_retry_num` 不清零、漏报 DISCONNECT 事件、应用层 5 次同步重试阻塞 62 s。详见 `EXPERIMENT_NOTES.md` 坑 49 |
| 日志交错乱码 | 应用层日志必须走 `EXP3_PRINT`；`drivers/` 里的裸 `rt_kprintf` 无法改（铁律：不动官方文件） |
