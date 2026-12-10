# 实验四 · WiFi 接口环境检查报告

> **检查目的**：在做实验四正文（AP / STA / 快捷配网三模式）之前，确认 STA 与 AP
> **两种模式都有完整的 RT-Thread 官方接口**，并盘清构建环境、依赖与风险。
>
> **范围界定**：仅覆盖《实验手册·详细版》**实验四 WiFi 配网设计**正文（P16–P19）。
> 手册末尾的 **【编程练习 —— WiFi 通信扩展实验】**（P19–P20：断线自动重连、
> RGB 客户端数指示、NVS 持久化、RSSI 上报等）**不在本次检查范围**。
>
> **检查方式**：全程只读 + `-fsyntax-only` 语法验证。
> **未改任何 `.c/.h`、`rtconfig.h`、`applications/SConscript`，未切换构建开关，未覆盖 `rtthread.bin`。**
> 接口语义已对照 RT-Thread 官方文档
> `programming-manual/device/wlan/wlan.md`（41 KB）核对。
>
> 检查日期：2026-11-12

---

## 0. 结论速览

| 检查项 | 结论 |
|---|---|
| **STA 模式官方接口** | ✅ **完整**。模式设置、扫描、连接、断开、状态查询、事件回调、省电控制全套可用 |
| **AP 模式官方接口** | ✅ **完整**。模式设置、热点启停、状态/接入数查询、事件回调全套可用 |
| 官方 WLAN 框架 | ✅ `components/drivers/wlan/` 13 个文件齐全，`RT_USING_WIFI` 已开，参与编译 |
| 双设备注册 | ✅ BSP 注册 `wlan0`(STA) / `wlan1`(AP)，ops 共 22 项 |
| msh `wifi` 命令 | ✅ `dev_wlan_cmd.c` 已编译，`MSH_CMD_EXPORT_ALIAS(wifi_msh, wifi, ...)` |
| 固件符号 | ✅ 当前 `rtthread.elf` 中 **98 个** `rt_wlan_*` 符号，STA/AP 关键 API 全部在列 |
| 三种模式源码 | ✅ `applications/IoT_wsn_04/` 下 **11 个 `.c` 全部通过 `-fsyntax-only`**（0 error / 0 warning） |
| **lwIP / socket** | ❌ **不可用（且是刻意设计）**。手册明确要求"无 lwIP，帧级实现 DHCP/ARP/HTTP" |
| **自动重连 / 工作队列** | ❌ 被裁掉。因 `RT_USING_SYSTEM_WORKQUEUE` 未开，启用会链接失败 |
| **帧级 TX 接口** | ⚠️ **官方接口在本 BSP 不可用**，应用必须用 ESP-IDF 私有 `esp_wifi_internal_tx()`（详见 §6） |

**一句话**：STA / AP 的**控制面与管理面**官方接口完全够用；唯一的破例在**数据面 TX**，
而且是被 BSP 的 ops 实现逼出来的，不是随意绕过官方框架。

---

## 1. 范围界定：两个容易混淆的地方

### 1.1 手册正文 vs 编程练习

手册实验四正文在 P16–P19，要求实现 AP / STA / 快捷配网三种固件；
P19–P20 另有独立的【编程练习 —— WiFi 通信扩展实验】，要求自主扩展
（断线自动重连、RGB 指示客户端数、NVS 持久化、RSSI 上报等）。
**本次只检查正文所需环境，不覆盖编程练习。**

> 顺带一提：`applications/IoT_wsn_04/cfg_store.c` 其实**已经实现了 NVS 凭证持久化**，
> 属于编程练习第 (3) 条的内容。也就是说当前这套代码是"正文 + 部分扩展"的增强版，
> 不影响正文环境检查，但答辩时要说清楚哪些是正文、哪些是扩展。

### 1.2 手册路径与开关不一致（重要风险）

手册【实验步骤】第 1 步写"进入 `\applications\IoT_wsn_04`"，
但第 4 步却要求把 **`using_app_WSN06_WiFi_AP`** 置 1。
查 `applications/SConscript` 发现，**这两者指向两套不同代码**：

| 目录 | 开关前缀 | 文件构成 |
|---|---|---|
| `applications/IoT_wsn_04/`（手册指定路径） | `using_app_IoT_wsn_04_WiFi_{AP,STA,Next}` | 重构版：`wifi_app.c` / `wifi_drv.c` / `cfg_store.c` / `net_httpd.c` / `ap_dhcpd.c` + 3 个 `app_*_main.c`，另含 3 个旧版 `wifi_*_main.c` |
| `applications/Elementary_Experiments/wsn_06_WiFi/` | `using_app_WSN06_WiFi_{AP,STA,Next}` | 基础例程：`wifi_ap_main.c` / `wifi_sta_main.c` / `wifi_next_main.c` / `ap_dhcpd.c` / `README.md` |

**按手册字面操作会编出另一套代码**。本报告以手册明确指定的
`applications/IoT_wsn_04/` 为准，对应开关 `using_app_IoT_wsn_04_WiFi_*`。
这个矛盾建议现场向老师确认。

---

## 2. 官方 WLAN 框架清单

`components/drivers/wlan/` 共 13 个文件，全部存在：

```
dev_wlan.c / dev_wlan.h              设备层（rt_wlan_dev_*）
dev_wlan_mgnt.c / .h                管理层（rt_wlan_* 应用 API）
dev_wlan_cfg.c / .h                 配置缓存
dev_wlan_prot.c / .h                协议适配层
dev_wlan_cmd.c                      msh wifi 命令
dev_wlan_lwip.c                     lwIP 协议适配（本次未编译）
dev_wlan_workqueue.c / .h           工作队列（本次未编译）
Kconfig / SConscript
```

`SConscript` 的编译条件（与 `rtconfig.h` 一一对应）：

| 源文件 | 依赖宏 | 本工程状态 |
|---|---|---|
| `dev_wlan.c` | `RT_USING_WIFI` | ✅ 编译 |
| `dev_wlan_mgnt.c` | `RT_WLAN_MANAGE_ENABLE` | ✅ 编译 |
| `dev_wlan_cmd.c` | `RT_WLAN_MSH_CMD_ENABLE` | ✅ 编译 |
| `dev_wlan_prot.c` | `RT_WLAN_PROT_ENABLE` | ✅ 编译 |
| `dev_wlan_cfg.c` | `RT_WLAN_CFG_ENABLE` | ✅ 编译 |
| `dev_wlan_lwip.c` | `RT_WLAN_PROT_LWIP_ENABLE` | ❌ 未编译（刻意） |
| `dev_wlan_workqueue.c` | `RT_WLAN_WORK_THREAD_ENABLE` | ❌ 未编译（刻意） |

官方文档 `wlan.md` 给出的应用层 API 共 30 余个，本地 `dev_wlan_mgnt.h`
的声明与之逐项对应，无缺失。

---

## 3. `rtconfig.h` 配置审计

### 3.1 已启用（L154–175）

```c
#define RT_USING_WIFI
#define RT_WLAN_DEVICE_STA_NAME "wlan0"
#define RT_WLAN_DEVICE_AP_NAME  "wlan1"
#define RT_WLAN_MANAGE_ENABLE
#define RT_WLAN_SCAN_WAIT_MS      10000
#define RT_WLAN_CONNECT_WAIT_MS   10000
#define RT_WLAN_SCAN_SORT
#define RT_WLAN_MSH_CMD_ENABLE
#define RT_WLAN_JOIN_SCAN_BY_MGNT
#define RT_WLAN_CFG_ENABLE
#define RT_WLAN_CFG_INFO_MAX      3
#define RT_WLAN_PROT_ENABLE
#define RT_WLAN_PROT_MAX          2
#define RT_WLAN_DEFAULT_PROT      "lwip"
```

### 3.2 被注释掉的四组，以及为什么

| 宏 | 注释里的原因（`rtconfig.h:166/176/181`） | 对实验四的影响 |
|---|---|---|
| `RT_WLAN_AUTO_CONNECT_ENABLE` | 使 `dev_wlan_mgnt.c` 引用 `rt_work_submit`，而 `RT_USING_SYSTEM_WORKQUEUE` 未开 → 链接失败 | **框架自动重连不可用**；断线重连须应用自己做（正好是编程练习第 1 条） |
| `RT_WLAN_WORK_THREAD_ENABLE` | 同上，`rt_work_submit` 无实现 | 管理层的异步任务不走工作队列，同步路径仍可用 |
| `RT_WLAN_PROT_LWIP_ENABLE` | `dev_wlan_lwip.c` 引用 `ipaddr_ntoa` 等，menuconfig 后 lwIP 配置不完整 → 链接失败 | **无 lwIP 协议适配层** |
| `RT_USING_LWIP` 整段（L227–270） | menuconfig 回退 | **无标准 TCP/IP 栈、无 socket** |

**这四组不是环境缺陷，是与手册一致的刻意裁剪**：手册【实验目的】第 4 条和
【实验原理】第 4 节明确写"本实验的板级支持包未启用 lwIP 协议栈，WiFi 数据帧
通过 `esp_wifi_internal_tx()` 发送、由 RX 回调接收，因此 DHCP 与 ARP 需要由应用自行实现"。

`libraries/SConscript` 里虽有 `esp_netif/lwip/*` 源文件与 lwIP 头文件路径，
但那是 ESP-IDF 适配层的编译项，不等于 RT-Thread 的 `RT_USING_LWIP` 协议栈已启用，
不要据此误判"有 lwIP 可用"。

### 3.3 当前构建开关

```
using_app_IoT_wsn_03_Thread_IPC = 1     ← 当前是实验三
using_app_IoT_wsn_04_WiFi_AP   = 0
using_app_IoT_wsn_04_WiFi_STA  = 0
using_app_IoT_wsn_04_WiFi_Next = 0
```

切到实验四时**一次只能开一个**（三个入口各带 `main()`）。本次检查未改动。

---

## 4. STA 模式：完整官方接口

| 环节 | 官方 API | 声明位置 | 固件符号 |
|---|---|---|---|
| 设模式 | `rt_wlan_set_mode(RT_WLAN_DEVICE_STA_NAME, RT_WLAN_STATION)` | `dev_wlan_mgnt.h:87` | ✅ |
| 查模式 | `rt_wlan_get_mode()` | `:88` | ✅ |
| 扫描 | `rt_wlan_scan()` / `rt_wlan_scan_sync()` / `rt_wlan_scan_with_info()` | `:120–122` | ✅（sync 见注） |
| 连接 | `rt_wlan_connect()` / `rt_wlan_connect_adv()` | `:93–94` | ✅ |
| 断开 | `rt_wlan_disconnect()` | `:95` | ✅ |
| 状态 | `rt_wlan_is_connected()` / `rt_wlan_is_ready()` / `rt_wlan_get_info()` / `rt_wlan_get_rssi()` | `:96–101` | ✅ |
| 省电 | `rt_wlan_set_powersave()` / `rt_wlan_get_powersave()` | `:134–135` | ✅ |
| 事件 | `rt_wlan_register_event_handler()`，事件 `RT_WLAN_EVT_STA_CONNECTED` / `_CONNECTED_FAIL` / `_DISCONNECTED` | `:140` | ✅ |
| 初始化 | `rt_wlan_init()` | `:86` | ✅ |
| 自动重连 | `rt_wlan_config_autoreconnect()` | `:128` | ⚠️ 函数存在但功能宏未开，`AUTO_CONNECT` 分支不生效 |

> **注**：`rt_wlan_scan_sync`、`rt_wlan_unregister_event_handler` 等在当前 `rtthread.elf`
> 的 `nm` 结果里查不到，原因是链接用了 `-Wl,--gc-sections`，当前实验三固件没引用它们
> 就被删了。**源码里确有定义**（`dev_wlan_mgnt.c` / `dev_wlan_cmd.c`），
> 实验四一旦引用就会保留。这个坑在片内温度驱动那次已经踩过，不要误判成"接口缺失"。

**实验四 STA 调用链**（`applications/IoT_wsn_04/wifi_drv.c`）：

```
wifi_drv_sta_connect(ssid, pwd)
  → rt_device_find("wlan0")
  → rt_wlan_set_mode(dev->parent.name, RT_WLAN_STATION)
  → rt_wlan_connect(ssid, pwd)
  → 事件回调 RT_WLAN_EVT_STA_* → 归并成 WIFI_EVT_STA_* 上报应用层
wifi_drv_sta_disconnect() → rt_wlan_disconnect()
```

---

## 5. AP 模式：完整官方接口

| 环节 | 官方 API | 声明位置 | 固件符号 |
|---|---|---|---|
| 设模式 | `rt_wlan_set_mode(RT_WLAN_DEVICE_AP_NAME, RT_WLAN_AP)` | `dev_wlan_mgnt.h:87` | ✅ |
| 启动热点 | `rt_wlan_start_ap()` / `rt_wlan_start_ap_adv()`（管理层）<br>`rt_wlan_dev_ap_start()`（设备层） | `:106–107`<br>`dev_wlan.h:543` | ✅ 两者都在 |
| 停止热点 | `rt_wlan_ap_stop()` / `rt_wlan_dev_ap_stop()` | `:109` / `dev_wlan.h:544` | ✅ |
| 状态 | `rt_wlan_ap_is_active()` / `rt_wlan_ap_get_info()` / `rt_wlan_ap_get_sta_num()` / `rt_wlan_ap_get_sta_info()` | `:108–112` | ✅ |
| 踢客户端 | `rt_wlan_ap_deauth_sta()` / `rt_wlan_dev_ap_deauth()` | `:113` / `dev_wlan.h:545` | ✅ |
| 国家码 | `rt_wlan_ap_set_country()` | `:114` | ✅ |
| 事件 | `RT_WLAN_EVT_AP_START` / `_ASSOCIATED` / `_DISASSOCIATED` | `wlan.md` | ✅ |

**实验四 AP 调用链**（`wifi_drv.c:161–194`）：

```
wifi_drv_ap_start(ssid, pwd, channel)
  → rt_device_find("wlan1")
  → rt_wlan_set_mode(dev->parent.name, RT_WLAN_AP)
  → rt_wlan_dev_ap_start((struct rt_wlan_device *)dev, &info, ...)
wifi_drv_ap_stop() → rt_wlan_dev_ap_stop(...)
```

代码选的是**设备层** `rt_wlan_dev_ap_start()` 而非管理层 `rt_wlan_start_ap()`，
因为要直接传 `struct rt_wlan_info`（含信道、加密方式、最大连接数）——
手册【实验原理】第 3 节与实验步骤第 3 步正是这么要求的。两套 API 都齐全，任选其一。

---

## 6. 数据面：唯一的破例，且说明为什么

### 6.1 RX（接收）——官方接口 ✅

`drivers/drv_wifi.c` 注册 ESP-IDF 底层 RX 回调，收到帧后交给官方框架：

```c
wifi_sta_receive() / wifi_ap_receive()
  → rt_wlan_dev_report_data(wlan, buffer, len);     /* 官方 API */
```

RX 回调还负责把帧分发给弱符号 `ap_dhcpd_rx()` / `ap_http_rx()`，
供应用层实现帧级 DHCP / ARP / HTTP。

### 6.2 TX（发送）——ESP-IDF 私有 API ⚠️

`ap_dhcpd.c`、`net_httpd.c`、`wifi_next_main.c` 直接调用：

```c
esp_wifi_internal_tx(WIFI_IF_AP, frame, len);       /* esp_private/wifi.h */
```

**为什么不用官方接口**（本次检查的新发现）：

- RT-Thread 官方确实有 `rt_wlan_dev_send_raw_frame()`（`dev_wlan.c:706`），
  但它的实现要求 `device->ops->wlan_send_raw_frame` 非空；
- BSP 的 `drivers/drv_wifi.c` 的 `ops` 表共 22 项，**没有 `.wlan_send_raw_frame`**，
  只有 `.wlan_send`（`drv_wlan_send()`，内部同样是 `esp_wifi_internal_tx()`）；
- 因此官方 raw-frame 接口在本 BSP 上必然走到
  `return -RT_ERROR;`（`dev_wlan.c:717`），**帧级 TX 只能走私有 API**。

**这属于手册明确规定的必要破例**（无 lwIP 环境），且 BSP 已把私有调用
封装进 `ops.wlan_send` 供框架使用；应用层直调是因为要自己组 802.11 帧、
绕开不存在的协议栈。**不是绕过官方框架去偷懒。**

按工作区铁律，这类破例应只留在 `.c` 内、对外头文件不暴露 ESP-IDF 头——
`wifi_drv.h` 做到了（只有 `rtthread.h` + 自有类型），但 `ap_dhcpd.c` 等
直接 include 了 `esp_private/wifi.h`，属于**已知的接口纯净度欠账**，
本次只记录、不修改。

---

## 7. BSP 双设备注册

`drivers/drv_wifi.c:588–600`：

```c
rt_wlan_dev_register(&wlan,  RT_WLAN_DEVICE_STA_NAME, &ops, 0, &wifi_sta);  /* wlan0 */
rt_wlan_dev_register(&wlan2, RT_WLAN_DEVICE_AP_NAME,  &ops, 0, &wifi_ap);  /* wlan1 */
INIT_DEVICE_EXPORT(rt_hw_wifi_init);
```

两个实例共用同一份 `ops`，`drv_wlan_mode()` 依据 `RT_WLAN_STATION` / `RT_WLAN_AP`
分别调 `esp_wifi_set_mode(WIFI_MODE_STA)` / `(WIFI_MODE_AP)`。
22 项 ops 覆盖 init / mode / scan / join / softap / disconnect / ap_stop /
ap_deauth / rssi / powersave / promisc / filter / channel / country / mac / recv / send，
**STA 与 AP 所需操作全部有实现**。

`libraries/SConscript:523–532` 已编入 `esp_wifi` / `esp_coex` / `wpa_supplicant`
及 `libcore.a`、`libnet80211.a`、`libpp.a`、`libsmartconfig.a` 等 WiFi 库，
底层依赖齐全。

---

## 8. 三种模式的构建配置

`applications/SConscript:154–174`，公共模块 5 个文件 + 1 个入口，互斥编译：

```python
_wsn04_common = [
    'IoT_wsn_04/wifi_app.c',      # 模式调度 + msh 命令
    'IoT_wsn_04/wifi_drv.c',      # rt_wlan / esp_wifi 封装
    'IoT_wsn_04/cfg_store.c',     # NVS 凭证存储
    'IoT_wsn_04/net_httpd.c',     # 帧级 HTTP 配网服务器
    'IoT_wsn_04/ap_dhcpd.c',      # 帧级 DHCP/ARP 服务器
]

# 三选一：
using_app_IoT_wsn_04_WiFi_AP   = 1 → + app_ap_main.c
using_app_IoT_wsn_04_WiFi_STA  = 1 → + app_sta_main.c
using_app_IoT_wsn_04_WiFi_Next = 1 → + app_next_main.c
```

`CPPPATH` 会加 `cwd + '/IoT_wsn_04'`。三个入口都只调
`wifi_app_run(WIFI_MODE_XXX)`，业务差异在 `wifi_app.c` 里按模式分派。

运行时还有 `wifi ap | wifi sta | wifi next | wifi status | wifi clear`
（`wifi_app.c` 注释），可在**同一份固件**里切模式，不必每次重编译。

> 目录里另外 3 个 `wifi_ap_main.c` / `wifi_sta_main.c` / `wifi_next_main.c`
> 是旧版独立入口，**不在当前三个分支的 `src` 里**，属于历史文件，
> 切实验时不要误用。

---

## 9. 编译验证（本次实际执行）

**方法**：从 `build/compile_commands.json` 取实验三的真实编译参数
（含全部 `-I` / `-D`），去掉 `-c` 换成 `-fsyntax-only`，追加
`-I applications/IoT_wsn_04`，对实验四目录下 **11 个 `.c`** 逐个检查。
**未改 SConscript、未切换开关、未覆盖 `rtthread.bin`。**

```
wifi_app.c        PASS      wifi_ap_main.c     PASS
wifi_drv.c        PASS      wifi_sta_main.c    PASS
cfg_store.c       PASS      wifi_next_main.c   PASS
net_httpd.c       PASS      app_ap_main.c      PASS
ap_dhcpd.c        PASS      app_sta_main.c     PASS
                            app_next_main.c    PASS
RESULT: 11/11 passed        （0 error / 0 warning）
```

补充证据：当前 `rtthread.elf` 中 `nm` 可查到 **98 个** `rt_wlan_*` 符号，
其中 STA/AP 关键 API（`rt_wlan_set_mode`、`rt_wlan_connect`、
`rt_wlan_start_ap`、`rt_wlan_ap_stop`、`rt_wlan_register_event_handler`、
`rt_wlan_scan`、`rt_wlan_set_powersave` 等）全部在列。
WLAN 组件依赖 `RT_USING_WIFI` 而非 `using_app_*`，所以**与当前是实验三固件无关，
切到实验四时这些符号依然在**。

> 语法检查只证明"接口声明与头文件路径可用"，**不等于完整链接通过**。
> 真正切开关跑 `scons -j8` 是下一步（本次未授权改配置，故未执行）。

---

## 10. 风险与待办清单

| # | 风险 | 建议 |
|---|---|---|
| 1 | **手册路径与开关不一致**（§1.2）：按手册字面会编到 `Elementary_Experiments/wsn_06_WiFi` | 现场向老师确认用哪套；本报告按手册指定路径 `IoT_wsn_04` |
| 2 | 尚未做**切换开关后的完整 `scons -j8`** | 真正开工前，分别开 AP / STA / Next 三个开关各编译一次，确认 0 warning / 0 error 且链接无缺符号 |
| 3 | 帧级 TX 用 ESP-IDF 私有 API（§6.2） | 属手册规定的必要破例；若追求接口纯净，可评估给 BSP 的 `ops` 补 `.wlan_send_raw_frame`——但那要改 `drivers/`，违反铁律 4，**不建议** |
| 4 | 目录内 3 个旧版 `wifi_*_main.c` 不参与编译 | 容易误读为当前入口；写代码前认准 `app_*_main.c` |
| 5 | `RT_WLAN_AUTO_CONNECT_ENABLE` 未开 | 正文不要求自动重连；若做编程练习，须在应用层用 `RT_WLAN_EVT_STA_DISCONNECTED` 自行实现 |
| 6 | 无 lwIP / socket | 正文要求帧级实现 DHCP/ARP/HTTP，现状符合；若后续实验五要 MQTT，需重新评估协议栈（那属于另一个实验，不在本次范围） |
| 7 | README.md 里写的是"实验六 / `applications/wsn_06_WiFi`" | 与当前目录不符，属过时文档，读代码时以 `SConscript` 为准 |

---

## 10.1 射频频段：只支持 2.4 GHz（2026-11-13 补充）

**ESP32-C6 没有 5 GHz 射频，任何软件配置都切不过去**，这是硅片级限制。
现场若出现"热点明明开着，板子扫不到 / 连不上"，先查这一条，再查代码。

| 层 | 证据 |
|---|---|
| 官方规格 | C6 = 2.4 GHz Wi-Fi 6 (802.11ax) + BLE 5 + 802.15.4 |
| `libraries/soc/esp32c6/include/soc/soc_caps.h` | 只有 `SOC_WIFI_SUPPORTED`、`SOC_WIFI_HE_SUPPORT`，**无任何 5G / band 能力位** |
| `wifi_cfg.h` | `WIFI_AP_CHANNEL 1~13`（2.4 G 的 13 个信道），无 36/149 等 5 G 信道 |
| SDK | `esp_wifi_set_channel()` 只收信道号，C6 的 esp_wifi 里没有 `WIFI_BAND` 枚举 |

ESP32 家族：ESP32 / S2 / S3 / C3 / C6 / H2 全为 2.4 G only，**只有 ESP32-C5 是双频**，
ESP32-P4 无 Wi-Fi。要真 5 G 只能换 C5 模组（BSP、`soc_caps`、`drv_wifi.c` 全要重做）。

**现场处置**：iPhone 打开"最大兼容性"、安卓在热点设置里选 2.4 GHz、路由器单独开 2.4 G SSID。
本工程 STA 目标已于 2026-11-13 由只跑 5 G 的 `word_pc` 换成手机热点 `word_phone`
（`wifi_cfg.h`），且 `sta` 优先用 NVS 旧凭证，改宏后需先 `wmode clear`。

---

## 11. 一句话交付

**实验四正文所需的 STA / AP 官方接口是完整的**：模式切换、扫描/连接、
热点启停、状态查询、事件回调、省电控制全都有 RT-Thread 官方 `rt_wlan_*`
可调用，BSP 也注册好了 `wlan0` / `wlan1` 两个设备；11 个源文件语法验证全通过。
需要注意的只有三点：**无 lwIP（手册要求）、无框架自动重连（被裁）、
帧级 TX 必须用 ESP-IDF 私有 API（官方 ops 在本 BSP 缺一项）**——
前两点与手册一致，第三点是必要破例，均不构成阻塞。

真正开工前，建议把 §10 的第 1、2 条先做掉。

---

*检查基准：`rtconfig.h`、`applications/SConscript`、`components/drivers/wlan/`、`drivers/drv_wifi.c`、`applications/IoT_wsn_04/`、`build/compile_commands.json`、`rtthread.elf`。*
