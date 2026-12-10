# 实验四 · WiFi 踩坑全集

> **⚠️ 现状提示（2026-11-20）**：本文是历史踩坑记录。2026-11-20 已按其中的 IPC 诊断
> 完成框架强化（`s_wifi_mb`→独立命令邮箱 + 事件位图、去 500 ms 阻塞、模式变化通知
> 触发 ADC 重配、`wifi_if_status()` 实时查模式），详见 `kb/decisions/DECISIONS.md` D-024
> 与 `docs/IPC与线程框架检查报告.md` §8。**当前事实以 kb 为准**。
>
> **这份文档是什么**：把本次 WiFi 实验（含环境移植、三模式切换、编程练习三条）踩过的
> 所有坑，从 `EXPERIMENT_NOTES.md` 的**编年体**重排成**主题体**，按"你看到什么现象 → 根因在哪一层 → 怎么修 → 通用规律"组织。
>
> **和另外两份文档的分工**：
> | 文档 | 体裁 | 什么时候看 |
> |---|---|---|
> | `EXPERIMENT_NOTES.md` §G | 编年体，坑 33–53 原始记录 | 要看某次现场的完整日志与推理链 |
> | **本文档** | 主题体，按层归类 + 速查索引 | 出问题了先来这里查 |
> | `kb/pitfalls/PITFALLS.md` | 英文检索层，一行一坑 | 快速 grep 症状 |
>
> **权威顺序**：现场实测 ≥ 代码/ELF > 本文档 > 设计文档 > 历史注释。
> 本文档所有结论都有现场日志或源码行号支撑，标注了出处。
>
> 最后更新：2026-11-16（对应固件 `rtthread.bin 973056 B` / `dram0_0_seg 99.98%`）

---

## 0. 速查索引（按现象查）

| 你看到的现象 | 最可能的根因 | 条目 |
|---|---|---|
| 敲 `wifi ap` 进了官方命令，切不了模式 | msh 命令名 = `MSH_CMD_EXPORT` 第一参数，不是 usage 文案 | [1.1](#11-msh-命令名--usage-文案) |
| `wmode next` → `AP STARTED` → `(obj != object) assertion failed at rt_object_init:383` | 静态对象被 `rt_thread_init` 了两次 | [3.1](#31-静态内核对象只能-init-一次) |
| 只能连一次；切回 AP 再切 STA 就连不上；偶发 `wmode error -3` | BSP `ops` 里多个函数是空的 | [3.2](#32-bsp-ops-空实现只能连一次) |
| 断连后反向又发起连接；累计 5 次断连后彻底不重连 | BSP 断连回调无条件 `esp_wifi_connect()` + `s_retry_num` 不清零 | [3.2](#32-bsp-ops-空实现只能连一次) |
| 所有 WiFi 事件打印两遍 | 两个 wlan 设备共用 ops，`drv_wlan_init()` 跑了两遍 | [4.1](#41-所有-wifi-事件--2) |
| 上电连不上热点后再也不重连 | 首次失败走 `STA_FAIL` 分支没启动退避 | [4.2](#42-首次连接失败不重连) |
| 退避永远卡在 `#1/5` | `rt_wlan_connect()` 扫描阶段同步失败**不发事件** | [4.3](#43-扫描阶段同步失败不发事件状态机静默卡死) |
| RGB 恒为白色（或恒一色），红绿蓝都出不来 | 裸 GPIO `nop` 位翻转在 RT-Thread 下时序不成立 | [5.1](#51-rgb-恒白裸-nop-时序在-rt-thread-下不成立) |
| 加 RMT 后链接报 DRAM 溢出 1424 B | `led_strip` 静态对象吃 DRAM，本工程只剩 ~880 B | [5.2](#52-加-rmt-后-dram-溢出) |
| 热点明明开着，板子扫不到 / 连不上 | ESP32-C6 没有 5 GHz | [7.1](#71-esp32-c6-没有-5-ghz) |
| 退避理论 31 s，实测 41.8 s；回 AP 卡 10.5 s | 扫描同步阻塞 + disconnect 等不到事件 | [6.2](#62-退避的实时性损耗) |
| `list_thread` 里 `wifi_mg` 96%，以为扩栈会溢出 | 96% 是历史峰值；**但扩栈不占静态 DRAM**，已实测纠正 | [6.1](#61-栈水位怎么读) |
| 把结构体挪出栈，峰值只降 1% | DRAM 已满时搬 100 B 级结构无意义 | [6.3](#63-栈优化尝试与回退) |
| 切到 AP 后灯**直接灭**（应红灯），之后连/断设备显示又正常 | 迟到的异步断连事件把新模式的灯灭了 | [4.4](#44-切到-ap-后灯灭迟到的异步断连事件2026-11-17) |
| 官方 `wifi status` 的 `RSSI` 永远是 0；`rt_wlan_set_powersave()` 调了不生效 | BSP `ops` 里 13 个空壳（返回值假装成功） | [3.2.1](#321-ops-22-项里的-13-个空壳2026-11-17-全表) |
| `rt_wlan_get_mac()` 返回成功但 MAC 是乱码 | `drv_wlan_get_mac` 空壳**不填缓冲** | [3.2.1](#321-ops-22-项里的-13-个空壳2026-11-17-全表) |
| 加个 RSSI 显示就链接溢出 | 查询结构体必须放栈上（静态只剩 112 B） | [6.4](#64-扩展功能-4三能力的代价账2026-11-17) |
| Windows 侧改不了工程文件 | `Z:` 是 WSL 根，Windows 侧无写权限 | [8.1](#81-windows-侧没有写权限) |
| `bash: syntax error near unexpected token '('` | 宿主 PATH 含 `Program Files (x86)` | [8.2](#82-path-里的括号) |

---

## 1. 接口与命名层

### 1.1 msh 命令名 ≠ usage 文案

**现象**：敲 `wifi ap` 没反应，切不了模式。

**根因**：`MSH_CMD_EXPORT(func, desc)` 的**第一个参数就是命令名**，第二个才是说明文字。
本工程 `wifi_app.c` 里写的是 `MSH_CMD_EXPORT(wifi_cmd, ...)`，所以真实命令名是 `wifi_cmd`；
而官方 `dev_wlan_cmd.c:824` 已经用 `MSH_CMD_EXPORT_ALIAS(wifi_msh, wifi, ...)` 占用了 `wifi`。
代码里的 usage 文案写着 `usage: wifi <ap|sta|...>`，**文案是假的**。

**修复**：命令改名 `wmode`，官方 `wifi` 留作原生调试。

**通用规律**：
- 定义命令后必须核对真实名字：`nm rtthread.elf | grep __fsym_<名字>`，或 msh 里敲 `help`。
- **不要信代码里的 usage 字符串**，它不会注册成命令名。
- 要别名用 `MSH_CMD_EXPORT_ALIAS(func, alias, desc)`。
- 重名命令在链接期会静默合并，不报错——这是最坑的地方。

> 出处：坑 33 · 决策 D-010

### 1.2 官方接口只是"转发"，实现在 BSP

**原理（必须理解，否则后面所有坑都看不懂）**：

```
应用  rt_wlan_connect()
  ↓
组件  components/drivers/wlan/dev_wlan_mgnt.c    ← 官方，扫描/状态机/事件分发
  ↓  rt_device_control(RT_WLAN_CMD_...)
组件  components/drivers/wlan/dev_wlan.c:207     ← 官方，只做转发
  ↓  wlan->ops->wlan_connect(...)
BSP   drivers/drv_wifi.c                          ← ★ 真正的实现，函数指针表
  ↓
IDF   esp_wifi_connect()
```

`struct rt_wlan_dev_ops`（`dev_wlan.h:494`）是一张**函数指针表**，由 BSP 填。
所以"官方接口"本身是写好的，但它调到的**落地实现**在 `drivers/drv_wifi.c` 里，
那些函数是可以为空、可以只写 `return RT_EOK` 的——**这就是本次"只能连一次"的病根**。

**排查口诀**：官方接口报错/假成功时，先 `grep` 对应 `ops` 成员在 BSP 里有没有真实现。

> 出处：坑 49 · 决策 D-014

### 1.3 帧级 TX 是必要破例

**现象**：`rt_wlan_dev_send_raw_frame()` 返回 `-RT_ERROR`。

**根因**：`dev_wlan.c:706` 要求 `ops->wlan_send_raw_frame` 非空，缺失时直接 `return -RT_ERROR`（`:717`）；
而本 BSP 的 22 项 ops 里**没有这一项**（grep 计数 0），只有 `.wlan_send`。

**修复**：`ap_dhcpd.c` / `net_httpd.c` 直调 ESP-IDF 私有 `esp_wifi_internal_tx()`。
这是被适配层逼出来的必要破例，手册也明确要求无 lwIP 帧级实现。
RX 侧用的是官方 `rt_wlan_dev_report_data()`，没问题。

**注意**：不要为了"接口纯净"去补 `drivers/` 的 ops——那违反"不改官方文件"铁律。

> 出处：坑 39 · 决策 D-011

### 1.4 `rtconfig.h` 里被注释的 4 组 WiFi 宏是刻意的

| 宏 | 打开会怎样 |
|---|---|
| `RT_WLAN_AUTO_CONNECT_ENABLE` | `dev_wlan_mgnt.c` 引用 `rt_work_submit`，但 `RT_USING_SYSTEM_WORKQUEUE` 未开 → 链接失败 |
| `RT_WLAN_WORK_THREAD_ENABLE` | 同上 |
| `RT_WLAN_PROT_LWIP_ENABLE` | lwIP 配置不完整 → `ipaddr_ntoa` 等链接失败 |
| `RT_USING_LWIP` | 同上 |

代价：无 socket、无框架自动重连（重试必须应用层自己做）。

**两个易误判**：
- `libraries/SConscript` 里的 `esp_netif/lwip/*` 是 ESP-IDF 适配层，**不等于** RT-Thread 协议栈启用。
- `sdkconfig` 的 `SOC_*` 是芯片能力位，**不是功能开关**。

> 出处：坑 40 · 决策 D-011

### 1.5 手册路径与开关不一致

手册步骤 1 说进 `applications/IoT_wsn_04`，步骤 4 却让把 `using_app_WSN06_WiFi_AP` 置 1——
而该开关指向 `Elementary_Experiments/wsn_06_WiFi`（另一套基础例程）。**按字面操作会编出另一套代码。**

另外实验四正文在 P16–P19，P19–P20 是独立的【编程练习】，接任务前先确认范围。

> 出处：坑 41

### 1.6 一个固件只能有一个 `main()`

复用别的实验骨架必须先剥离 main。本次做法：抽 `applications/common/exp3_core.c/.h`（不含 main），
把 5 个线程函数、6 个 IPC 对象、`ipc_init()`、`drivers_init()` **原样搬过去**，
原 `exp3_main.c` 瘦身为 `int main(void){ return exp3_core_start(); }`。

**禁止复制一份改函数名**——会形成两份不同步的代码。

> 出处：坑 37 · 决策 D-005

### 1.7 BSP 是单模式二选一，没有 APSTA

`drv_wlan_mode()`（`drv_wifi.c:292`）只有 `wifi_init_sta()` / `wifi_init_softap()` 两个分支，
底层 `esp_wifi_set_mode(WIFI_MODE_STA)` 或 `(WIFI_MODE_AP)`。
框架虽然注册了 `wlan0`/`wlan1` 两个设备，**射频同一时刻只能一种模式**。

**推论**：三种模式只能做成**一条线程的状态切换**（`mode_stop → mdelay(500) → mode_start`），
**不能做成三条并发线程**。这也是决策 D-008 的由来。

> 出处：坑 36 · 决策 D-008

---

## 2. 回调上下文与 IPC

### 2.1 事件回调既不是 ISR，也不是用户线程

**调用链**：

```
ESP-IDF wifi_event_task
  → wifi_event_handler            [drivers/drv_wifi.c:72]
  → rt_wlan_dev_indicate_event_handle  [dev_wlan.c:411]
  → on_* 回调                      [wifi_drv.c:139 起]
```

`dev_wlan.c:428` 只在**拷贝 handler 表**时短暂关中断，回调本身在开中断后执行，
所以它跑在 **ESP-IDF 系统任务上下文**。

**禁止**：在里面调含互斥量的打印宏（`EXP3_PRINT` 内含 `rt_mutex_take(FOREVER)`）。
让 IDF 系统任务去等应用锁，会拖慢 WiFi 事件处理并带来优先级反转。
**也禁止**写 NVS 这类慢操作。

**正确姿势**：回调只 `rt_mb_send()`（非阻塞、ISR 也安全），由用户线程取出后打印并执行动作。
与实验二 `hcsr501_isr → rt_sem_release → pir_evt` 完全同构。

**五条收益**：打印串行；实时性不降反升（投递 + 高优先级唤醒只一次调度，
而 `rt_kprintf` 一行约 5 ms）；邮箱排队不丢事件；可统计时延；避免同一事件重复打印。

> 出处：坑 34 · 决策 D-007

### 2.2 官方文件里的裸打印改不掉

`drivers/drv_wifi.c:76` 等处已有 `rt_kprintf("[AP-EVT] ...")`，按铁律不能改，
所以它与用户线程的日志交错**无法 100% 消除**。

**写报告要如实标注这个残留**，不要声称"所有打印已统一串行"。

> 出处：坑 35

### 2.3 两个消费者不能共用一个邮箱

邮箱"取走即消费"、事件集 `CLEAR` 会清位，两个线程阻塞在同一个对象上会互相抢消息。

所以 `ctrl` 的 `s_mb`（实验三命令）与 `wifi_mgr` 的 `s_wifi_mb`（WiFi 事件）**必须分开**。
这是"一个消费者一个阻塞点"的推论，**新增的是实例不是 IPC 种类**。

> 出处：坑 38 · 决策 D-009

### 2.4 邮箱满要计数，不能静默丢

`rt_mb_send()` 满时返回 `-RT_EFULL`（即 `-3`）。
原实现直接丢，表现为"敲了 `wmode` 却毫无反应"的静默故障。

**修复**：`wifi_mgr.c` 新增 `s_mb_drop_cnt`，回调上下文只自增（不打印、不取锁），
由 `wifi_mgr` 线程周期性汇总后用 `EXP3_PRINT` 输出。

> 出处：坑 49 附注

### 2.5 排线程优先级前先查系统已占的档位

`rtconfig.h` 已知：`RT_MAIN_THREAD_PRIORITY=10`、`FINSH_THREAD_PRIORITY=20`、
`RT_THREAD_PRIORITY_MAX=32`（0 最高、31 留给 idle）、`RT_TICK_PER_SECOND=1000`。

本次 `wifi_mgr` 定 **prio 14**：低于 main、高于 tshell 与所有慢采样线程，
远高于 `display`(25)，保证 WiFi 日志先出；又不抢 `pir_evt`(8) 的硬实时路径。

**当前 6 条线程**：

| 线程 | 优先级 | 栈 |
|---|---|---|
| `pir_evt` | 8 | 1024 |
| `ctrl` | 12 | 2048 |
| **`wifi_mgr`** | **14** | **2048** |
| `relay_evt` | 20 | 2048 |
| `env_smp` | 22 | 2048 |
| `display` | 25 | 3072 |

> 出处：坑 44 · `exp3_cfg.h:50-60` · `wifi_mgr.h:23`

---

## 3. 静态对象与模式切换（最高价值）

### 3.1 静态内核对象只能 `init` 一次

**现象**：

```
wmode next
[AP-EVT] AP STARTED
(obj != object) assertion failed at function:rt_object_init, line number:383
```

**根因**：`ap_dhcpd_init()` 每次都无条件 `rt_thread_init(&s_dhcpd_tx_thread, ...)`，
而 `s_dhcpd_tx_thread` 是 `static struct rt_thread`。上电默认 AP 已经 init 过一次，
`wmode next` 的 `mode_start(NEXT)` 又调一次 → `rt_object_init()` 在 `object_list`
里发现同一指针 → `RT_ASSERT(obj != object)`（`src/object.c:383`）。

**触发面**：`wmode ap` ↔ `wmode next` 任意方向切换必崩；`wmode sta` 不崩（不调该函数）。

**不要当成"断言太严"**：关掉断言后第二次 `rt_thread_startup()` 会把运行中的线程
重新入队、重置栈指针，变成更难查的内存破坏。

**修复**：加 `static rt_bool_t s_tx_inited`，线程只建一次，后续只刷新 MAC/租约表
（`dhcp_tx` 是 `mdelay(5)` 常驻轮询线程，与 AP 状态无关，常驻无副作用）。

**通用规律**：
> **凡是"进模式就调一次"的 init 函数，里面不能有静态对象的 `rt_*_init`。**
> 要么幂等化（加 guard），要么在 `mode_stop` 里 `detach/delete` 并确认线程已退出。

> 出处：坑 45 · 决策 D-013

### 3.2 BSP `ops` 空实现（"只能连一次"）

**现象**：上电 AP → `wmode next` 电脑能连 → 切回 AP → 切 STA 连不上手机热点；
反向先切 STA 能连、切 NEXT 配网后再连就不行；几乎"只能连一次"；偶发 `wmode error -3`。

**根因全在 BSP 层**，不是应用架构、更不是官方框架：

| 缺口 | 后果 |
|---|---|
| `drv_wlan_ap_stop()` 只有 `return RT_EOK;` | `rt_wlan_dev_ap_stop()` 假成功，AP 从未停止，状态残留 |
| `wifi_init_sta()` / `wifi_init_softap()` 是 `{}` | `rt_wlan_set_mode()` 空转，硬件模式没切 |
| `drv_wlan_mode()` 把 `RT_WLAN_NONE` 归进 else(AP) | 官方 `rt_wlan_set_mode()` 冲突时会下发 NONE（`dev_wlan_mgnt.c:718-727`） |
| 断连回调无条件 `esp_wifi_connect()` | 主动断开/切 AP 后反向发起 STA 连接 |
| `s_retry_num` 只 `++` 从不清零 | 累计 5 次断连后不再重连 |
| 漏报 `RT_WLAN_DEV_EVT_DISCONNECT` | `rt_wlan_disconnect()` 每次白等 10 s 超时 |
| `ESP_ERROR_CHECK(esp_wifi_disconnect())` | 未连接/未启动时 abort 复位 |
| 应用层 `wifi_drv_sta_connect()` 5 次同步重试 | 每次最多 10 s，最坏阻塞 `wifi_mgr` 62 s，邮箱满丢命令 |

**修复（路线 A，2026-11-13 用户明确授权破例改 `drivers/`）**：

1. `drv_wlan_ap_stop()` 补 `esp_wifi_stop()`；`WIFI_EVENT_AP_STOP` 由 IDF 产生，
   事件处理器已上报 `RT_WLAN_DEV_EVT_AP_STOP`，**不要重复上报**。
2. `wifi_init_sta/softap()` 补 `esp_wifi_set_mode(STA/AP)`（只设模式不 start）；
   `drv_wlan_mode()` 三态分开，NONE → `WIFI_MODE_NULL`。
3. 删除 BSP 自动重连与 `s_retry_num`；断连回调改为如实上报 DISCONNECT，
   若是一次未出结果的 join 再补报 CONNECT_FAIL，让 `rt_wlan_connect()` 立即返回。
   新增 `s_expecting_connect` 标志区分"连接尝试中"与"已连接后掉线"。
4. `drv_wlan_softap()` 在 `set_mode/start` 前先 `esp_wifi_stop()`
   （start 幂等不重发 AP_START，从 STA 切回 AP 必须 stop 后重启）。
5. `drv_wlan_disconnect()` 去掉 `ESP_ERROR_CHECK`，容错 NOT_INIT/NOT_STARTED，
   并在无 IDF 事件时补报 DISCONNECT。
6. 应用层：`wifi_drv_sta_connect()` 删 5 次同步重试改单次；
   `wifi_mgr.c` 新增 `s_mb_drop_cnt`。

**官方文档依据（当时逐条查过，不是凭记忆）**：
- RT-Thread `programming-manual/device/wlan/wlan.md`：`rt_wlan_connect()` 是阻塞式；
  `rt_wlan_ap_stop()` 停止前须先查询是否已启动；事件表含 `RT_WLAN_EVT_AP_STOP`；
  框架分 DEV 驱动接口层 / Manage 管理层 / Protocol 层，**DEV 层由 BSP 实现**。
- ESP-IDF `esp_wifi.h:357-368` `esp_wifi_stop()` 在 AP 模式下停 soft-AP 并释放控制块；
  `:312-326` `esp_wifi_set_mode()` 只设模式；`:340-355` `esp_wifi_start()` 按模式创建控制块；
  `:406-415` `esp_wifi_disconnect()` 未 init/未 start 时返回对应错误码。
- ESP-IDF Wi-Fi Driver 编程指南：`set_mode → start → connect`，
  卸载顺序 `disconnect → stop → deinit`；`WIFI_EVENT_STA_START` 只在
  `esp_wifi_start()` 返回 ESP_OK 时产生（**start 幂等不会再发**）。

> 出处：坑 49 · 决策 D-014

#### 3.2.1 `ops` 22 项里的 13 个空壳（2026-11-17 全表）

`ops` 共 22 项：**9 项真实现**（`init / mode / scan / scan_stop / join / softap / disconnect / ap_stop / send`），
**13 项是空壳**——返回值假装成功，实际什么都没做。按"必须补 / 可绕过"分两类：

| 类别 | 函数 | 现状 | 谁会调到 | 后果 |
|---|---|---|---|---|
| **状态迁移类（必须补）** | `ap_stop` `mode` `join` `softap` `disconnect` | 坑 49 已补齐 | 框架 `rt_wlan_*` | 不补则功能**直接不可用** |
| 叶子查询/设置 | `get_rssi` | `return 0` | **官方 `wifi status`**（`dev_wlan_cmd.c:116`） | 永远打印 `RSSI: 0` |
| | `get_mac` | `return RT_EOK` **但不填缓冲** | `rt_wlan_get_mac()`（`mgnt:1168`） | **最危险**：调用者拿到未初始化数据还以为成功 |
| | `set_mac` | `return RT_EOK` | `rt_wlan_set_mac()` | MAC 没改，返回成功 |
| | `set_powersave` / `get_powersave` | `RT_EOK` / `0` | `rt_wlan_set_powersave()` | 假成功，等级没下发 |
| | `set_channel` / `get_channel` | `RT_EOK` / `0` | `rt_wlan_set_channel()` | 信道没切 |
| | `set_country` / `get_country` | `RT_EOK` / `0` | `rt_wlan_set_country()` | 国家码没设（影响信道表/功率合规） |
| | `ap_deauth` | `return RT_EOK` | `rt_wlan_ap_deauth()`（`mgnt:1503`） | 踢客户端无效 |
| | `cfg_promisc` | `return RT_EOK` | `rt_wlan_cfg_promisc()` | 混杂模式没开 |
| | `cfg_filter` | `-RT_EINVAL` | 同上 | **诚实**：明确"不支持"，不算骗 |
| | `recv` | `return RT_EOK` | 协议层接收 | 本设计走 rxcb 不用它；返回成功也不合适 |

**为什么 `connect` 绕不开、而 RSSI / 省电能绕**：

| 维度 | `join`（连接） | `get_rssi` / `set_powersave` |
|---|---|---|
| 性质 | 状态迁移，框架要记账 | 读一个值 / 拧一个旋钮 |
| 框架是否跟踪 | 是（状态机 + 事件 + `rt_wlan_get_info()`） | 否 |
| 绕开后果 | 两套状态机不一致，**功能直接坏** | 只有 `wifi status` 显示 0 |
| 谁依赖 | 框架 mgnt、事件、全部业务 | 只有一行打印 |
| 替代路径 | 无 | 有：`esp_wifi_*` 直接读，零副作用 |

`rt_wlan_connect()` 内部做了 6 件事：`set_mode` → **同步扫描**（`dev_wlan_mgnt.c:927`）
→ 填 `struct rt_sta_info` → `ops->wlan_join` 构造 `wifi_config_t` → 维护
`RT_WLAN_STATE_CONNECT` → 发 `RT_WLAN_DEV_EVT_CONNECT` 事件。
**我们的 `wifi_drv_sta_is_connected()` 就是靠这个事件置位的**，绕开则永远返回 false。

**本次的处理（选了 B，待授权）**：

- **A 全补 13 个**（~80 行）：还要做 `rt_country_code_t` ↔ `"CN"` 映射、`ap_deauth` 先查 aid，收益低坑多。
- **B 补 4 个有风险的**（`get_rssi` / `get_mac` / `set_powersave` / `get_powersave`，~20 行）← 推荐。
- **C 应用层绕过（现状）**：`wifi_drv.c` 直调 `esp_wifi_sta_get_rssi()` / `esp_wifi_set_ps()` /
  `esp_wifi_get_mac()`。代价是**两条路径并存**：官方 `wifi status` 的 RSSI 永远是 0，
  而 `wmode status` 是准的；`rt_wlan_get_mac()` 仍是定时炸弹。

> 出处：坑 49 / 54 · 2026-11-17 全表核查

### 3.3 切模式的顺序陷阱

`mode_stop` 里有两处必须做对：

- 离开 STA 时先置 `s_intentional = RT_TRUE`，否则这次主动断开会被断连回调当成"掉线"，
  反过来又发起重连（坑 49 的原始病根）。
- 离开 AP/NEXT 时要 `rgb_off()` 并清零 `s_ap_clients`，否则下次进 AP 灯还是上一次的档位。

`wifi_app_request_mode()` 里也做了同样的封锁：

```c
if (mode != WIFI_MODE_STA)
{
    s_retry_active = RT_FALSE;
    s_intentional  = RT_TRUE;   /* 避免 mode_stop 尚未执行时残留断连事件反向重连 */
}
```

> 出处：`wifi_app.c:397-405`

---

## 4. 事件与状态机

### 4.1 所有 WiFi 事件 ×2

**现象**：`[AP-EVT] AP STARTED`、`[STA] CONNECTED`、`wifi connect success` 全部成对出现。
连带使 `s_ap_clients++` 翻倍、RGB 档位跳错（0 个客户端显示成绿色）。

**根因**：`drv_wifi.c` 的 `rt_hw_wifi_init()` 注册了 `wlan0`/`wlan1` 两个独立
`rt_wlan_device`，**共用同一份 `ops`**，各自首次 `rt_device_init` 都会调 `drv_wlan_init()`
→ `esp_event_handler_instance_register` 把同一个 handler 注册两遍 → 每个 IDF 事件回调执行两次。

**修复**：`drv_wlan_init()` 加一次性 guard。

```c
static rt_bool_t s_wifi_hw_inited = RT_FALSE;

static rt_err_t drv_wlan_init(struct rt_wlan_device *wlan)
{
    if (s_wifi_hw_inited) return RT_EOK;   /* 硬件只初始化一次 */
    ...
    s_wifi_hw_inited = RT_TRUE;
    return RT_EOK;
}
```

**通用规律**：
> 一个 `ops` 表被多个设备实例共享时，`init` 里的**硬件级**初始化（中断注册、事件注册、
> 外设初始化）必须只做一次；**设备级**初始化（句柄、状态）才按实例做。
> 判断方法：看这个资源是"每设备一份"还是"每外设一份"。

> 出处：坑 50

### 4.2 首次连接失败不重连

**现象**：上电 NVS 有凭证直接进 STA，手机热点没开：`rt_wlan_connect` 报 `not find ap`，
应用打印 `connect failed, keep retrying in background`，但 `wmode probe` 显示
`active=0 cnt=0/5 due_in=-1`——**退避根本没启动**，那句"keep retrying"是空话。

**根因**：退避只由 `WIFI_EVT_STA_LOST`（曾连上后掉线）触发，
首次失败走 `WIFI_EVT_STA_FAIL` 分支，原实现只打印不调 `retry_on_lost()`。

**修复**：`WIFI_EVT_STA_FAIL` 分支补调 `retry_on_lost()`
（它内含模式/主动断开/上限判定，可安全复用）。

> 出处：坑 52

### 4.3 扫描阶段同步失败不发事件（状态机静默卡死）

**这是本次最隐蔽的一个坑，单独成节。**

**现象**：退避永远停在 `reconnect #1/5`，之后再无 `#2`~`#5`。

**根因**：`rt_wlan_connect()` 内部会先做一次**同步扫描**找目标 SSID：

```
dev_wlan_mgnt.c:927   rt_wlan_scan_with_info()   ← 同步等 SCAN_DONE
dev_wlan_mgnt.c:936   return -RT_ERROR;          ← not find ap，直接返回
```

**这条路失败时，框架不发任何事件**——没有 `CONNECT_FAIL`，也没有 `DISCONNECT`。
而退避状态机是事件驱动的：`retry_on_lost()` 登记 `s_retry_active` 和 deadline，
`wifi_app_poll()` 到点执行一次 `reconnect`，执行完把 `s_retry_active` 清掉，
等下一次事件来推进。**没有事件 = 没人推进 = 永久卡在当前档位。**

**修复**：凡 `wifi_drv_sta_connect()` 同步返回非 `RT_EOK`，调用点自己调 `retry_on_lost()`
推进下一档；只有返回 `RT_EOK` 才交给事件判定。涉及两处：

```c
/* ① mode_start(STA) 首次失败 */
ret = wifi_drv_sta_connect(s_sta_ssid, s_sta_pwd);
if (ret != RT_EOK) retry_on_lost();            /* wifi_app.c:261-267 */

/* ② wifi_app_poll() 里的 reconnect 失败 */
cret = wifi_drv_sta_connect(s_sta_ssid, s_sta_pwd);
if (cret != RT_EOK) retry_on_lost();           /* wifi_app.c:381-384 */
```

**通用规律（重要，可迁移到任何 RT-Thread 异步 API）**：
> `rt_wlan_connect()` 的失败分**两类**：
> - **同步返回**（扫描找不到 AP、参数非法）→ **不发事件**，调用者必须自己处理；
> - **异步事件**（join 后握手失败、连上后掉线）→ 走 `CONNECT_FAIL` / `DISCONNECT`。
>
> **依赖事件驱动的状态机，必须同时处理"同步失败"这条腿**，否则在"目标不存在"
> 这种最常见场景下静默卡死。判断方法：看 API 返回值 + 看源码里 `return` 和
> `indicate_event` 的位置关系。

**现场完整退避序列（功能验收通过）**：

```
backoff #1 1000ms  → reconnect #1 → not find ap
backoff #2 2000ms  → reconnect #2 → not find ap
backoff #3 4000ms  → reconnect #3 → not find ap
backoff #4 8000ms  → reconnect #4 → not find ap
backoff #5 16000ms → reconnect #5 → not find ap
retry limit reached (5), stop and fall back to AP
```

各档 tick 间隔实测 **1005 / 2002 / 4002 / 8002 / 16002 ms**（误差 ≤5 ms），
指数退避 1/2/4/8/16 s + 次数打印 + 到顶回 AP 全部达标。

> 出处：坑 52 · 决策 D-017

### 4.4 切到 AP 后灯灭：迟到的异步断连事件（2026-11-17）

**现象**：STA 已连接（绿灯）→ `wmode ap` → 灯**直接熄灭**而不是红灯；
之后有设备连上变绿、断开变红，全部正常。**只有切换那一下不对**。

**根因**：IDF 断连事件是**异步投递**的，两条时间线错位：

```
T1  wmode ap → poll → mode_stop(STA) → wifi_drv_sta_disconnect()
                                    └─ IDF 只是把 DISCONNECT 放进事件队列
T2  同一轮 poll 继续：mdelay(500) → mode_start(AP)
                                    └─ rgb_show_client_count(0) → 红灯点亮 ✔
T3  本轮结束，wifi_mgr 才从邮箱取出那条迟到的 WIFI_EVT_STA_LOST
T4  事件处理里无条件 rgb_off() → 把 AP 的红灯灭掉 ✘
```

后续 `AP_STA_JOIN/LEAVE` 都晚于这次 `rgb_off()`，所以连接/断开显示正常，
**恰好掩盖了问题**。

**修复**（两处，都在应用层）：

1. `WIFI_EVT_STA_LOST/FAIL` 里的 `rgb_off()` 加模式守卫：
   `if (s_cur_mode == WIFI_MODE_STA) rgb_off();` —— 离开 STA 引发的断连不该碰 AP 的灯。
2. 两套显示缓存互斥：`rgb_show_rssi()` 写入后置 `s_last_shown = -1`；
   `rgb_show_client_count()` 写入后置 `s_last_rssi = -1`。否则缓存说"档位没变"，
   实际灯上是另一种内容 → 该亮不亮。

**通用规律**：
- **任何跨模式的事件处理都必须按"当前模式"守卫**。事件从产生到被消费之间，
  模式可能已经换了。本工程 `AP_STA_JOIN/LEAVE` 早就这样守卫，只有新加的
  `STA_LOST/FAIL` 漏了。
- 排查"**切换瞬间不对、稳态正常**"的问题，先画**事件产生时刻 vs 处理时刻**两条时间线。
- 缓存 + 早退（"值没变就不刷新"）是性能优化，但**多套显示语义共用一个 LED 时，
  缓存必须互斥失效**，否则优化变成 bug。

> 出处：坑 55

---

## 5. RGB / WS2812B

### 5.1 RGB 恒白：裸 nop 时序在 RT-Thread 下不成立

**现象**：AP 模式灯恒一个颜色（用户确认是**白色**）、红蓝绿都出不来、切 STA 不灭灯；
亮度也偏大（不是设定的 30）。

**第一步推理**：白色 = WS2812B 把 24 bit **全解成 1**。代码里从未发过 R=G=B 的帧，
所以是"帧从未正确锁存"，不是颜色映射写错、也不是客户端计数错。

**第二步：双实现对照探针**（关键方法论）
做一个单文件探针固件 `applications/rgb_probe/`，在**实验一纯净环境**（无 WiFi、无事件、
无 6 线程）下同时编进两套实现：

| 版本 | 实现 |
|---|---|
| A = RAW | **逐字照抄** `01_blink_LED/blink.TXT` 的裸 GPIO `nop` 位翻转 |
| B = CUR | 直接调 `drv_rgb.c` 的实现 |

结果：**两套都恒亮一色**。差异极大的两套实现表现相同 →
排除了 pull_down / 关中断 / RES 长度 / 参数差异，问题在**协议时序层**。

**根因**：WS2812B 单线协议靠脉宽区分 0/1，需要 **±150 ns** 精度。
RT-Thread 调度 + `gpio_set_level()` 的函数调用开销（`jalr`）+ Flash 等待周期叠加，
使软件波形严重偏移。`blink.TXT` 裸机当年能过，是因为**没有 OS 调度层**。

**修复**：改用 ESP-IDF `led_strip`（RMT 硬件产生波形）。

```c
led_strip_config_t strip_config = {
    .strip_gpio_num = RGB_LED_PIN,          /* GPIO8 */
    .max_leds       = 1,
};
led_strip_rmt_config_t rmt_config = {
    .resolution_hz = 10 * 1000 * 1000,      /* 10 MHz → 100 ns 分辨率 */
    .flags.with_dma = false,
};
led_strip_new_rmt_device(&strip_config, &rmt_config, &s_strip);
led_strip_set_pixel(s_strip, 0, r, g, b);
led_strip_refresh(s_strip);                 /* 内部 rmt_tx_wait_all_done(-1) 阻塞 */
```

与社区 `h4fide/ESP32-C6-RGB-LED-Control`（Adafruit_NeoPixel、GPIO8、NEO_GRB+KHZ800）
及工程内 `wsn_04_TPSN`/`13_RGB_LED` 同源。对外 API 不变，`drv_rgb.h` 未改。

**通用规律（铁律级）**：
> **ns 级单线协议（WS2812B、DHT11 单总线、红外载波）在有 OS 调度的固件里
> 必须用硬件外设（RMT / SPI / 定时器+DMA）产生波形，禁止裸 `nop` 位翻转。**
> 裸机例程能跑不代表 RTOS 下能跑，两者的时间确定性差一个数量级。

**探针方法论（可复用）**：
> 当"两套完全不同的实现表现相同"时，问题一定在**它们共同的底层约束**上，
> 而不是任何一套的具体代码。这时不要再改代码，去查协议/硬件/时序。

> 出处：坑 51

### 5.2 加 RMT 后 DRAM 溢出

**现象**：`dram0_0_seg` 溢出 **1424 B**，链接失败。

**走过的弯路**：先怀疑栈不够，把 `EXP4_WIFI_STACK` 从 2048 改 4096、再改 2560，
**溢出量始终是 1424 B**——溢出量与栈无关，说明是**新增的静态对象**（`led_strip` 的
RMT 驱动静态数据），不是运行时栈。

**修复**：把 `ap_dhcpd.c` 的 `s_dhcpd_tx_stack` 从 3072 砍到 **1536**
（该线程只做 `memcpy` + `internal_tx`，无深调用链），省出 1536 B。

结果：`dram0_0_seg 452000/452112 = 99.98%`，**仅剩 112 B**。

**通用规律**：
> 链接期溢出 = 静态对象问题，**改栈大小不会有任何变化**。
> 诊断方法：看溢出量是否随栈改变而改变；不变就是静态对象。

> 出处：坑 51

---

## 6. 内存与实时性

### 6.1 栈水位怎么读

`list_thread` 的 "max used" 是扫线程栈内 `#` 填充算出的**历史最深水位**
（`components/finsh/cmd.c:248`），**不会回落**。

所以 `wifi_mg 96%`（2048 B 仅剩约 82 B）是**真实发生过的峰值**，不是瞬时值。
退避实测跑满 5 次也没溢出，2048 B 当时够用，但只剩约 100 B 属于随时可能踩穿。

**旧结论（已作废）**：曾记过「扩到 4096 会溢出 1424 B，所以不能扩栈，DRAM 没有 2 KB 余量」。
**这条是错的**。2026-11-18 单独把 `EXP4_WIFI_STACK` 从 2048 改到 **3072**，`dram0_0_seg`
变化 **0 B**（整轮 -256 B 全部来自 `ap_dhcpd.c` 的静态数组 `s_dhcpd_tx_stack` 1536→1280）。
原因很简单：`wifi_mgr.c:163` 用的是 `rt_thread_create()`，栈在**运行时从 `.heap` 分配**，
不是编译期 bss。当时那次「扩栈溢出」是同批改动里别的静态对象造成的，账记错了地方。

**判读要点**：
- 该值只增不减，看到 96% 不要以为"现在只剩 4%"。
- 要判断"够不够"，得在**最深调用链**（本例：退避重连跑满）时再看一次。
- 栈是 `rt_thread_create()` 从 `.heap` 分配的，**改栈大小宏不改 bss、不占静态 DRAM**（2026-11-18 实测反证）。
  只有 `rt_thread_init()` + 静态数组（如 `s_dhcpd_tx_stack`）才吃静态 DRAM。

> 出处：坑 53

### 6.2 退避的实时性损耗

从 tick 精算发现两段同步阻塞（`RT_TICK_PER_SECOND=1000`）：

**① 每次 reconnect 失败后固定多 2686 ms**

`rt_wlan_connect()` 在 `dev_wlan_mgnt.c:927` 调 `rt_wlan_scan_with_info()` 扫描全信道找 SSID，
同步等 `SCAN_DONE`（超时上限 `RT_WLAN_CONNECT_WAIT_MS=10s`），扫完没找到才在 `:936`
返回 `-RT_ERROR`。理论退避总时长 31 s，实测到 #5 是 **41.8 s**，
多出 ~10.7 s = 4 × 2686 ms。

这段在 `wifi_mgr` 线程内阻塞，期间敲 `wmode` 不会立即处理。

**② 到顶回 AP 卡 10.5 s**

`rt_wlan_disconnect()`（`dev_wlan_mgnt.c:1101`）在等 `DISCONNECT` 事件，
但 STA 5 次全在扫描阶段失败、从未连上，该事件永不产生，干等
`RT_WLAN_CONNECT_WAIT_MS=10s` 超时。`mode_stop()` 不检查返回值继续切 AP，
功能完成但慢 10.5 s。日志证据：两个 IDF 时间戳 `W(52970)` → `W(63470)`。

**结论**：用户复测后判定现场可接受（WiFi 扫描本就需要时间，演示中不构成问题），
**仅记录不修改**。

若要优化：扫描阻塞改异步（先排退避、扫描放后台 task）；disconnect 在"STA 从未连接"时
按状态跳过——但会动调用结构，非必要不做。

> 出处：坑 53

### 6.3 栈优化尝试与回退

**尝试内容**：把 `drv_wlan_join` / `drv_wlan_softap` 的局部 `wifi_config_t`
（union ~110 B，32 B SSID + 64 B 密码）改成共用 `static s_wifi_config`，
把缓冲挪出 `wifi_mgr` 最深调用链的栈帧。预期峰值 96% → 约 91%。

**实测代价远高于收益**：

| 项 | 结果 |
|---|---|
| bss | 净增 **112 B** |
| `dram0_0_seg` | 达到 **100.00%（452112/452112，零余量）** |
| 额外代价 | 为腾这 112 B，`s_dhcpd_tx_stack` 还得从 1536 再砍到 1472 |
| **实际收益** | `wifi_mg` 峰值**只降约 1%**（96% → 约 95%） |

**为什么只有 1%**：96% 主要来自框架**更深的调用帧**
（`rt_wlan_connect` → 扫描/join 链路），而不是这个结构体。

**已回退**（`git revert` → 提交 `6dfdcf9`），代码恢复为局部 `wifi_config_t`、
`s_dhcpd_tx_stack[1536]`、`dram0_0_seg 99.98%`、`rtthread.bin 973056 B`。

**通用结论**：
> 在 DRAM 已到顶的工程里，**挪 100 B 级结构出栈几乎无收益**。
> 真要降栈峰值，得从框架调用链本身（更深的帧）入手，或换更省栈的调用方式，
> 而不是搬局部结构。
> 另外：**零余量的代价是后续任何静态改动都链接失败**，这个代价远大于 1% 的收益。

> 出处：坑 53 · 提交 `6dfdcf9`

### 6.4 扩展功能 (4)：三能力的代价账（2026-11-17）

编程练习 (4) 最终落地三项，全部在应用层，**没动 `drivers/`**：

| 能力 | 接口 | 关键实现点 |
|---|---|---|
| AP 设备列表 | `esp_wifi_ap_get_sta_list()`（经 `wifi_drv_ap_get_clients()`） | 打印 MAC + RSSI；与事件计数交叉校验 `events=N, sta_list.num=M`，不等则 `MISMATCH (event lost?)` |
| STA RSSI | `esp_wifi_sta_get_rssi()`（经 `wifi_drv_sta_get_rssi()`） | `wifi_app_poll()` 每 2 s 采样；RGB **绿色亮度**：≥-50 满亮(30)、-50~-90 线性、≤-90 下限(3)、断开熄灭；差 <2 级不刷新 |
| 低功耗 | `esp_wifi_set_ps()` / `esp_wifi_get_ps()` | `wmode ps [none\|min\|max]`；等级与 `wifi_ps_type_t` **1:1**（0/1/2）；打印 `request/ret/readback`；**仅 STA 生效** |

**内存账（这是重点）**：

| 项 | 大小 | 放哪 |
|---|---|---|
| `s_ps_level` / `s_last_rssi` / `s_rssi_tick` | 12 B | 静态（**DRAM 只新增这 12 B**） |
| `wifi_sta_list_t` | ~124 B | **栈上**（`wifi_drv_ap_get_clients()` 局部） |
| `wifi_client_t[4]` | 32 B | **栈上**（`wifi_app_status()` 局部） |
| `wifi_ap_record_t`（STA 查询用） | ~120 B | 栈上（若用 `get_ap_info`） |

静态只剩 112 B（现已升到 2656 B），所以**任何 WiFi 查询结构体都必须放栈上**；本工程 `wifi_mgr`
线程栈已扩到 3072 B，`status` 路径的峰值远低于连接路径（96% 是连接链产生的），
实测无溢出。

**两个必须知道的坑**：

1. **`esp_wifi_set_ps()` 只对 STA 生效**，AP 模式调了不报错也没效果 → 命令层直接拒绝，
   否则演示时"切到 AP 测电流没变化"会被误判为失败。
2. **上电时序 0x3001**：`wifi_drv_init()` 里 esp_wifi 常未就绪，`esp_wifi_set_ps` 返回
   `ESP_ERR_WIFI_NOT_INIT`。做法是**先记住等级、`STA_CONNECTED` 事件后补发**，
   并且打印 `esp_wifi_get_ps()` 的 readback 作为"真的生效了"的证据。

> 出处：`EXPERIMENT_NOTES.md` 第九节 · 2026-11-17

---

## 7. 硬件能力边界

### 7.1 ESP32-C6 没有 5 GHz

**现象**：原 STA 目标 `word_pc` 是电脑热点，只开了 5 G，表现为"热点明明开着、板子扫不到/连不上"。

**证据链**（已查证，勿重复调研）：
- 官方规格 C6 = 2.4 G Wi-Fi 6 + BLE5 + 802.15.4。
- `libraries/soc/esp32c6/include/soc/soc_caps.h` 只有 `SOC_WIFI_SUPPORTED`、
  `SOC_WIFI_HE_SUPPORT`，**没有任何 5G / band 能力位**。
- `wifi_cfg.h` 的 `WIFI_AP_CHANNEL 1~13` 就是 2.4 G 的 13 个信道。
- `esp_wifi_set_channel()` 只收信道号，C6 的 esp_wifi 里没有 `WIFI_BAND` 这类枚举。

**ESP32 家族**：ESP32/S2/S3/C3/C6/H2 全 2.4 G only，**只有 ESP32-C5 是双频**，
ESP32-P4 无 Wi-Fi。要真 5 G 只能换 C5，BSP / `soc_caps` / `drv_wifi.c` 全要重做。

**排查口诀**：
> **"能搜到热点但连不上"先确认热点是不是 2.4 G，再怀疑代码。**

> 出处：坑 46

---

## 8. 工具链与环境

### 8.1 Windows 侧没有写权限

Git Bash 的 `touch`、PowerShell 的 `New-Item`、Python 的 `open(w)` 全部 `Permission denied`
（即使关掉沙箱也一样），只有 WorkBuddy 的文件工具能写。

而 `Z:` **就是 WSL 根**，同一份文件。`wsl -d Ubuntu-RTT-C6 -- bash -lc "..."` 里以 root 写
`/home/rtt/...` 完全正常，且改动立刻出现在 `Z:\home\rtt\...`。

**所以**：需要写文件的脚本、`scons -j8` 构建，一律走 WSL：

```bash
wsl.exe -d Ubuntu-RTT-C6 -- bash -lc 'cd /home/rtt/rt-thread-5.2.1/bsp/A__TDY_C6_master && scons -j8'
```

WSL 内 Python 3.10.12，`python3` 可用；工具链在 `/home/rtt/riscv32-esp-elf/bin/`。

**另注**：`wsl.exe` 每次会打印 `Failed to translate 'z:\...'` 警告，是 Windows 侧
当前目录转换失败，**不影响命令执行，可忽略**。

> 出处：坑 47

### 8.2 PATH 里的括号

`export PATH=/home/rtt/riscv32-esp-elf/bin:$PATH` 会因宿主 PATH 含
`Program Files (x86)` 的括号导致：

```
bash: syntax error near unexpected token `('
```

**解法**：
- Python 脚本里把编译器换成绝对路径，并用
  `subprocess.run(..., env={'PATH': '/home/rtt/riscv32-esp-elf/bin:/usr/bin:/bin'})`；
- 或者在 WSL 里**不覆盖 PATH**，直接 `scons`（rtconfig 已能找到工具链）。

> 出处：坑 43①

### 8.3 Git Bash 只转换命令行参数里的路径

`python msh_doc/gen_msh_doc.py --doc /tmp/t.md` 能跑（参数被转成 `C:\...\Temp\t.md`），
但 `python - <<'EOF'` 里写 `open('/tmp/t.md')` 会 `FileNotFoundError`
（Windows Python 把 `/tmp` 当相对路径）。

**混用时**要么全程用 bash 工具改临时文件，要么在脚本里用 `os.environ['TEMP']` 取路径。

> 出处：坑 48

### 8.4 `--gc-sections` 让 `nm` 看不到符号

`-Wl,--gc-sections` 会移除当前固件未引用的符号（如 `rt_wlan_scan_sync`），
**源码里有定义就不算接口缺失**。

同理，`-fsyntax-only` 取样例命令时，命令里会残留样例自身的源文件路径，
必须 `cmd.replace(sample['file'], ' ')`，否则每次都在编 `blink_main.c`、
报 `wsn_drivers.h: No such file or directory` 假失败。

> 出处：坑 43②③

---

## 9. 排查决策树

```
WiFi 不工作
├─ 是"连不上/只能连一次/切模式异常"？
│   └─ 先查 BSP ops 有没有空实现 .................. [3.2]
│       └─ 再看是否重复 init 静态对象 .............. [3.1]
│
├─ 是"事件打印两遍 / RGB 档位跳错"？
│   └─ 查 drv_wlan_init 是否跑了两次 ............... [4.1]
│
├─ 是"不重连 / 退避卡住"？
│   ├─ 退避根本没启动 → 首次失败分支没调 retry ..... [4.2]
│   └─ 卡在 #1 → 扫描同步失败不发事件 .............. [4.3]
│
├─ 是"扫不到热点"？
│   ├─ 热点是 5 G 吗 ............................... [7.1]
│   └─ 信道对吗（1~13）............................ [7.1]
│
├─ 是"RGB 颜色不对"？
│   ├─ 恒白/恒一色 → 时序问题，换 RMT .............. [5.1]
│   └─ 档位跳错 → 先查事件 ×2 ...................... [4.1]
│
├─ 是"链接溢出"？
│   └─ 改栈没用就是静态对象 ........................ [5.2]
│
├─ 是"卡顿/慢"？
│   └─ 扫描同步阻塞 2686 ms / disconnect 超时 10.5 s  [6.2]
│
└─ 是"命令敲了没反应"？
    ├─ 命令名不对 .................................. [1.1]
    └─ 邮箱满 -3 ................................... [2.4]
```

---

## 10. 一页速查（答辩用）

| # | 结论 |
|---|---|
| 1 | 官方 `rt_wlan_*` 只是转发，**实现在 BSP `ops`**；报错先查 `drv_wifi.c` |
| 2 | msh 命令名 = `MSH_CMD_EXPORT` **第一参数**，usage 文案是假的 |
| 3 | 事件回调跑在 **IDF 系统任务**，只能投邮箱，不能打印/取锁/写 NVS |
| 4 | 一个消费者一个阻塞点：`s_wifi_mb` 必须独立于 `s_mb` |
| 5 | 静态对象 `rt_*_init` **只能一次**，否则 `(obj != object)` 断言 |
| 6 | 共享 `ops` 的多个设备，`init` 里硬件级初始化**只能做一次** |
| 7 | `rt_wlan_connect()` 失败分**同步返回**（无事件）和**异步事件**两类，状态机都要处理 |
| 8 | 单线 ns 级协议（WS2812B）**必须用 RMT**，裸 `nop` 在 RTOS 下不成立 |
| 9 | 链接溢出改栈没用 = 静态对象问题 |
| 10 | `list_thread` 的 max used 是**历史峰值，不回落** |
| 11 | ESP32-C6 **没有 5 GHz**，"搜到连不上"先查热点频段 |
| 12 | DRAM 已到顶（剩 112 B），挪 100 B 结构出栈只值 1%，**不值得** |
| 13 | BSP `ops` 22 项里 **13 个是空壳**；`get_mac` 返回成功却不填缓冲最危险 |
| 14 | **连接绕不开框架**（要记账+发事件），RSSI/省电可绕（只是读值/拧旋钮） |
| 15 | 跨模式事件处理**必须按当前模式守卫**，否则切换瞬间被旧事件打回 |
| 16 | 多套显示语义共用一个 LED 时，**缓存必须互斥失效**，否则早退变 bug |
| 17 | `esp_wifi_set_ps()` 仅 STA 生效；上电 0x3001 要"先记住、连接后补发 + readback" |

---

## 附：本文档覆盖的坑编号

| 坑号 | 主题 | 本文档位置 |
|---|---|---|
| 33 | msh 命令名 | 1.1 |
| 34 | 回调上下文 | 2.1 |
| 35 | 官方裸打印 | 2.2 |
| 36 | 单模式无 APSTA | 1.7 |
| 37 | 一个 main | 1.6 |
| 38 | 两个消费者 | 2.3 |
| 39 | 帧级 TX 破例 | 1.3 |
| 40 | 四组宏裁剪 | 1.4 |
| 41 | 手册路径不一致 | 1.5 |
| 42 | 配网页在浏览器渲染 | —（属正文，见 `WiFi接口环境检查.md`） |
| 43 | WSL 工具坑 | 8.2 / 8.4 |
| 44 | 线程优先级 | 2.5 |
| 45 | 静态对象重复 init | 3.1 |
| 46 | 无 5 GHz | 7.1 |
| 47 | Windows 无写权限 | 8.1 |
| 48 | Git Bash 路径 | 8.3 |
| 49 | BSP ops 空实现 | 3.2 / 2.4 |
| 50 | 事件 ×2 | 4.1 |
| 51 | RGB 恒白 + DRAM 腾挪 | 5.1 / 5.2 |
| 52 | 首次失败不重连 + 扫描同步失败 | 4.2 / 4.3 |
| 53 | 实时性损耗 + 栈水位 + 栈优化回退 | 6.1 / 6.2 / 6.3 |
| 54 | HP SRAM 99.98% 解剖 + mesh 判定 | 6.3（数据）· `EXPERIMENT_NOTES` 坑 54 |
| 55 | 迟到的异步断连事件灭掉新模式的灯 | 4.4 |
