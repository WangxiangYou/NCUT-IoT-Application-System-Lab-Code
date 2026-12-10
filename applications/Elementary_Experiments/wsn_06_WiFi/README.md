# WiFi 多模式应用实验系统（AP / STA / 快捷配网）
本系统基于 ESP32-C6 的 rt_wlan 框架与帧级网络协议栈（DHCP / ARP / HTTP），实现三种独立的 WiFi 应用固件：**热点节点（AP）**、**连接节点（STA）** 与 **快捷配网节点（Next）**。三个应用共处一个文件夹但**互斥编译**（均为 `main()` 入口），通过 SConscript 开关一键切换。

### 特点

- ✅ AP 模式内置极简 DHCP/ARP 服务器，外部设备连入即自动获取 IP
- ✅ STA 模式自动扫描连接外部热点，关闭省电保证下行实时
- ✅ 快捷配网：网页登记外部热点 SSID/密码，自动 AP→STA 切换
- ✅ 帧级 HTTP/TCP 配置服务器（10.10.0.1:80，单连接状态机）
- ✅ 三种模式共用 drv_wifi 驱动层，弱符号按需分发（无冗余代码）

---

## 系统架构

### 节点角色

| 应用 | 模式 | 功能 |
|------|------|------|
| 热点节点（wifi_ap_main.c） | AP | 板子自身开热点；外部设备连入后自动分配 10.10.0.x 地址 |
| 连接节点（wifi_sta_main.c） | STA | 连接外部热点（自动扫描），连接成功后保持在线 |
| 配网节点（wifi_next_main.c） | AP→STA | 先开热点等外部设备网页登记外部热点，登记后自动转 STA 连接 |

### 网络配置

| 参数 | 值 | 说明 |
|------|------|------|
| AP 网段 | 10.10.0.x | 网关/AP = 10.10.0.1，客户端从 10.10.0.100 起分配 |
| AP 信道 | 6 | 信道 1-13 可选 |
| AP 加密 | WPA2-PSK | 密码 ≥8 位自动启用；置空为开放热点 |
| 配网页面 | http://10.10.0.1/ | 外部设备连入配网热点后浏览器访问 |
| 省电模式 | WIFI_PS_NONE | STA 模式关闭省电，保证下行帧实时可达 |

---

## 文件结构

```
applications/wsn_06_WiFi/
├── wifi_ap_main.c             # 热点节点主程序（AP + DHCP/ARP 服务器）
├── wifi_sta_main.c            # 连接节点主程序（STA 连接与保活）
├── wifi_next_main.c           # 配网节点主程序（网页配网 + AP→STA 切换）
└── README.md                  # 本文档

复用（编译时并入，不修改）：
applications/WIFI_Connection/
└── ap_dhcpd.c                 # 极简 DHCP/ARP 服务器（AP/Next 模式使用）
```

---

## 快速开始

### 1. 填写热点参数

各文件头部宏（**烧录前必须填写**）：

```c
/* wifi_ap_main.c / wifi_next_main.c：配网/热点名称与密码 */
#define AP_SSID            "your_ap_ssid"      /* 热点名称 */
#define AP_PASSWORD        "your_ap_password"  /* 密码（>=8 位启用 WPA2） */

/* wifi_sta_main.c：要连接的外部热点 */
#define WIFI_SSID          "your_wifi_ssid"
#define WIFI_PASSWORD      "your_wifi_password"
```

### 2. 选择应用并编译

修改 `applications/SConscript`（**一次只能启用一个**，均为 `main()` 入口）：

```python
##############  实验六  ######################
using_app_WSN06_WiFi_AP=1    # 配置为热点节点（AP模式）
using_app_WSN06_WiFi_STA=0   # 配置为连接节点（STA模式）
using_app_WSN06_WiFi_Next=0  # 配置为快捷配网
```

```bash
cd bsp/A__TDY_C6_master && scons -j8
```

编译烧录 `rtthread.bin` 到板子（@ 0x10000）。

### 3. 运行实验

**热点节点**：串口出现 `[AP] Hotspot started` 后，手机连接该热点 → 串口打印 `[AP] Station connected` 与 DHCP 分配信息（客户端获得 10.10.0.x）。

**连接节点**：串口出现 `[WIFI] STA CONNECTED to "..."` 即连接成功并保持在线。

**配网节点**：串口出现 `[NEXT] WiFi config portal ready` → 手机连接配网热点 → 浏览器访问 `http://10.10.0.1/` → 填写外部热点 SSID/密码并提交 → 串口打印 `[NEXT] credentials saved` 与 `[STA] CONNECTED`，完成配网。

---

## 注意事项

- 配网登记信息保存在 RAM 中，断电不保留（如需持久化可扩展 NVS 存储）；
- Next 模式的 HTTP 配置服务器为单连接实现，浏览器附带的图标等附加请求返回空页面，不影响登记；
- AP 模式数据帧收发依赖 `drv_wifi.c` 的 `wifi_ap_receive` 弱符号分发（`ap_dhcpd_rx` / `ap_http_rx`），与其他 STA 应用互不影响。
