# WiFi_Connection_Next：AP 配置向导应用

## 功能流程

```
上电
 ├─ 1. AP 模式启动热点：TDY_C6_WiFi / CHANGE_ME_AP（WPA2-PSK，ch6）
 ├─ 2. DHCP/ARP 服务器（复用 WIFI_Connection/ap_dhcpd.c）：
 │     外部设备连入后获得 10.10.0.100+ 地址，网关/AP = 10.10.0.1
 ├─ 3. 帧级 HTTP 配置服务器（10.10.0.1:80，单连接状态机：
 │     SYN→SYN-ACK→GET 表单页→POST 登记→应答→FIN 清理）
 │     设备浏览器访问 http://10.10.0.1/ 显示配置向导
 ├─ 4. 网页提交后：解析 ssid/password → 主循环检测到登记完成
 └─ 5. 停 AP → 设 STA 模式 → rt_wlan_connect(登记 SSID/密码)
       （内部自动扫描；成功/失败事件回调打印；失败重试 5 次后每 5s 循环重试）
```

## 数据通路

- AP 数据帧：drv_wifi.c `wifi_ap_receive` →
  - `ap_dhcpd_rx`（弱符号）：DHCP/ARP 处理（本应用编译 ap_dhcpd.c 时生效）
  - `ap_http_rx`（弱符号，新增分发）：HTTP/TCP 处理（本文件实现）
- HTTP 服务器响应帧：`esp_wifi_internal_tx(WIFI_IF_AP)` 发送
  （src=10.10.0.1:80 / DA=客户端 MAC / 网关与 DHCP 范围一致）

## 代码文件

| 文件 | 说明 |
|---|---|
| `wifi_connection_next_main.c` | 主流程 + 帧级 HTTP/TCP 服务器（约 9 个函数） |
| `readme.md` | 本文件 |

复用：`WIFI_Connection/ap_dhcpd.c`（不动用原文件，编译时并入）。

## 构建与启用

`applications/SConscript`（遵循一次一个应用的规则）：

```python
using_app_WiFi_Connection_Next=1   # 启用本应用
using_app_mqtt=0                   # 互斥：MQTT/HTTPS 等置 0
```

编译：`cd bsp/A__TDY_C6_master && scons -j8` → `rtthread.bin`。

## 使用步骤（烧录后）

1. 设备上电（串口可见 `[AD] Starting hotspot "TDY_C6_WiFi" ...` 与
   `WiFi config portal ready`）；
2. 手机/电脑扫描并连接热点 **TDY_C6_WiFi**（密码 **CHANGE_ME_AP**）；
3. 浏览器访问 **http://10.10.0.1/**（任意路径均可触发向导页）；
4. 填写外部热点 SSID 与密码 → 点"保存并连接"；
5. 板子自动停 AP → 转 STA → 连接登记的热点（串口打印
   `[STA] CONNECTED to "..."`）；手机先后断开板子热点。

## 预期串口输出

```
Initializing WiFi hardware...
Hello World! WiFi_Connection_Next (AP config portal)
Setting mode AP ...
[AD] Starting hotspot "TDY_C6_WiFi" (ch 6, WPA2-PSK)...
[NEXT] WiFi config portal ready: 连接热点 TDY_C6_WiFi (密码 CHANGE_ME_AP)，浏览器访问 http://10.10.0.1/
[AD] Station connected: xx:xx:xx:xx:xx:xx
[NEXT] credentials saved: ssid="REDMI" password=12***, switching to STA ...
[STA] Connecting to "REDMI" ...
[STA] CONNECTED to "REDMI" !      （或 CONNECT FAILED）
[NEXT] STA connected, done
```

## 注意事项

- 登记信息暂存 RAM，断电不保留（如需持久化可将 ssid/password 写入
  NVS/Flash，本版本未实现）；
- AP DHCP 与 HTTP 服务器均为极简单设备实现：仅支持单活跃 TCP 连接、
  首帧带完整请求的 GET/POST；浏览器附加请求（favicon 等）会得到 200
  但无内容体——不影响登记；
- 本应用与 MQTT/HTTPS 应用互斥启用（都是 main() 入口）。

## 联调问题与诊断版（第二版）

**10:39 实机现象**：AP 热点、手机 WPA2 关联、DHCP（10.10.0.100）、
ARP 应答全部正常；但手机打开 http://10.10.0.1/ 并提交表单后，
**未触发登记流程**（无 `credentials saved`、无模式切换）——HTTP 通路
未确认工作。

**首版论证（已完成）**：`ap_http_rx` 符号已确认绑定至固件
（nm T 位于 42000d6e），drv_wifi.c 分发调用已编译；段链路
（AP 帧 → wifi_ap_receive → ap_http_rx）与 DHCP 共用同一条 RX 通路
（DHCP 正常证明通路可用）。

**本轮：诊断打印版（10:55 编译，0 error）**——在 `wifi_connection_next_main.c`
加打印，用于定位三选一：
1. `[HTTPA] RX ... fl=0x.. len=..` —— 帧是否到达（无此行=上行帧未达）；
2. `[HTTPA] SYN/ DATA first4='....'/ DROP` —— 处理是否进入/被过滤；
3. `[HTTPA] TX fl=.. ret=0x..` —— 响应帧是否发出（ret!=0=固件拒帧）。

**复测步骤**：烧录本版 → 重复 手机连 TDY_C6_WiFi → 打开 http://10.10.0.1/
→ 提交表单 → **把串口从 10:39 相同时刻起的完整日志贴回**（重点是
`[HTTPA]` 行），按下表三选一分诊：

| 现象 | 结论 | 下一步 |
|---|---|---|
| 无任何 `[HTTPA] RX` | 上行 TCP 帧未达（AP 数据通道/浏览器侧） | 检查浏览器访问（换 http://10.10.0.1:80/ 显式端口） |
| 有 `RX` 无 `SYN`/`DATA` | 帧被入口过滤（dport/dst 判定） | 按打印修正过滤条件 |
| 有 `SYN`/`DATA` 但 `TX ret!=0` | 响应帧被固件拒 | 修正 AP 接口发送路径 |
| 有 `TX ret=0` 仍无登记 | 解析或状态机问题 | 按 `DATA first4='....'` 修解析 |

## 联调第二阶段：诊断结果 + 流式请求重组（11:15 编译）

**11:04 诊断日志判定**（重要事实）：
- HTTP 通路基本正常：SYN→SYN-ACK→`GET`→**200 响应（617 字节，ret=0x0）**
  ——配置页可显示；固件发送无拒帧（全部 ret=0x0）；
- **定位到失败点**：两次提交（11:04:59 源端口 59878、11:05:56 57610）均只
  收到**一个** PSH 段 `DATA first4='cept' dlen=115`（= "Accept:…" 截头），
  首段 "POST / HTTP/1.1…"（约 70 字节）**未到达**——浏览器 POST 拆成两段，
  第二段成为孤儿，旧解析器只认首帧完整请求 → 静默丢弃 → 无登记/无切换。

**修复：请求流式缓冲重组**（`http_process_request` 重写）：
1. GET 首帧完整 → 直接应答（原逻辑保留）；
2. 其余所有段（含孤儿段）按到达顺序**追加**进 `s_req_buf[384]`：
   - 浏览器 TCP 对丢失段会**重传**，重传段到达后与孤儿段接续 → 重组自愈；
   - 缓冲溢出自动重置重来；
3. 每次追加后 `req_try_parse()`：**只要缓冲中出现 `ssid=` 即提取登记**
   （不再依赖 Content-Length 与 "POST" 前缀），成功后应答 `{"status":"saved"}`；
4. 每段打印 `[HTTPA] REQ buffered len=.. first='..'`，分辨率到"缺段是否被
   重传补齐"。

**复测预期**：提交后串口出现 `REQ buffered … first='POST /…'`（或 'cept'
后接 `POST` 重传段）→ `[HTTPA] saved ssid="…" pwd_len=…` →
`[NEXT] credentials saved … switching to STA` → `[STA] CONNECTED`。
若仍无 saved：把提交后 30 秒完整串口贴回（含 `REQ buffered` 行）。
