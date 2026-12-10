# ThingsCloud 云平台 MQTT 接入实验系统

> **⚠️ 现状提示（2026-11-21）**：本文描述的是**旧参考实现**（DHT11 温湿度 + thingscloud.xyz）。
> 本轮已重构为：走新 `common` 框架 + `wifi_if` 接口、接入点为 `iot-api.com`、
> 上报内容为**光敏 lux 属性 `visible_light` + PIR 事件 `motionDetected`**。
> **当前事实以同目录 `实验五对齐清单.md` 为准**（含 §7 实现说明），本文仅供理解旧的帧级 MQTT 链路机制。

本系统基于 ESP32-C6 的帧级 MQTT 3.1.1 客户端（无 lwIP），接入 **ThingsCloud 物联网平台**（thingscloud.xyz），实现 DHT11 温湿度属性的周期上报、平台属性下发与命令下发（远程 msh 终端）。上行数据与下行命令共用一条 MQTT 长连接。

### 特点

- ✅ 帧级 MQTT 3.1.1 客户端（DHCP→ARP→TCP→MQTT，无 lwIP 依赖）
- ✅ AccessToken / ProjectKey 双凭据鉴权接入 ThingsCloud
- ✅ DHT11 温湿度属性每 5s JSON 上报（`attributes` 主题）
- ✅ 订阅 `attributes/push`（属性下发）与 `command/send/+`（命令下发）
- ✅ 下行命令 → msh 终端远程执行（如 `ps`、`free`、`version`）
- ✅ AP 省电缓存刷新 + 长连接 + 发布重试等鲁棒机制

---

## 系统架构

### 数据通道

| 通道 | 主题 | 方向 | 说明 |
|------|------|------|------|
| 属性上报 | `attributes` | 设备 → 平台 | 每 5s 发布 `{"temperature":27,"humidity":31}`（QoS0） |
| 属性下发 | `attributes/push` | 平台 → 设备 | 平台推送属性值（如告警阈值），串口打印 `[TC-DOWN]` |
| 命令下发 | `command/send/+` | 平台 → 设备 | payload `{"cmd":"ps"}` 提取 cmd 字段作为 msh 命令执行；纯文本 payload 整条执行 |

### 连接参数

| 参数 | 值 | 说明 |
|------|------|------|
| 接入点 | `<endpoint>:1883` | 平台以域名下发（本栈无 DNS，需解析为 IP 填宏） |
| 鉴权 | username=AccessToken<br>password=ProjectKey | MQTT CONNECT flags 0xC2，clientId 任意 |
| 上报 QoS | QoS0 | 平台接入层不支持 QoS1 上报（实测无 PUBACK 且断连） |
| keepalive | 30 s | 每 5s 一次属性上报天然满足保活 |

---

## 文件结构

```
applications/wsn_07_MQTT/
├── mqtt_main.c                # 主程序（WiFi 连接→帧级网络栈→MQTT→上报/下发）
└── README.md                  # 本文档
```

### 程序内部模块（mqtt_main.c）

| 模块 | 功能 |
|------|------|
| WiFi STA 连接 | rt_wlan 连接外部热点 + WIFI_PS_NONE |
| 帧级网络栈 | DHCP（DISCOVER→ACK）、ARP、TCP（重传/FIN）、AP 缓存刷新 |
| MQTT 会话 | CONNECT（认证）→ SUBSCRIBE（双主题）→ PUBLISH（QoS0） |
| DHT11 采集 | GPIO8 单总线，窗口采集+严格校验和（失败 1s 重试） |
| 下行命令解析 | PUBLISH(0x3x) varint/topic/payload 解析 → msh_exec 远程执行 |

---

## 快速开始

### 1. ThingsCloud 平台准备

注册 thingscloud.xyz 并创建项目与设备，取得：

- 设备 MQTT 接入点（域名，形如 `xxx.iot-api.com`，见设备详情【连接】页）；
- 设备 **AccessToken**（Username，"点此复制"）；
- 项目 **ProjectKey**（Password，"点此复制"）；
- 物模型中定义 `temperature` / `humidity` 数值属性。

### 2. 填写配置宏

修改 `mqtt_main.c` 头部（**烧录前必须填写**）：

```c
#define MQTT_SSID            "your_wifi_ssid"     /* 外部热点 */
#define MQTT_PASSWORD        "your_wifi_password" /* 外部热点密码 */
#define MQTT_SERVER_IP       0x00000000u  /* TODO: 接入点域名解析的 IP（0xAABBCCDD） */
#define MQTT_BROKER_USERNAME ""           /* TODO: AccessToken */
#define MQTT_BROKER_PASSWORD ""           /* TODO: ProjectKey */
```

**接入点 IP 获取**：接入点为域名且本工程无 DNS，在电脑上解析后按大端填写：

```bash
nslookup <你的接入点域名>
# 例：106.55.150.237 → 0x6A3796EDu
```

### 3. 传感器接线

DHT11 DATA → **GPIO8**（`DHT11_PIN` 宏可改），外接 10K 上拉到 3.3V。

### 4. 编译烧录

修改 `applications/SConscript`：

```python
##############  实验七  ######################
using_app_WSN07_MQTT=1      # 与ThingsCloud建立mqtt连接
```

```bash
cd bsp/A__TDY_C6_master && scons -j8
```

编译烧录 `rtthread.bin` 到板子（@ 0x10000）。

### 5. 运行实验

```text
[MQTT] TCP connected to 106.55.150.237:1883
[MQTT] MQTT connected (keepalive 30 s)
[MQTT] SUBACK rc: 00 00
[MQTT] subscribed: "attributes/push" + "command/send/+"
[MQTT] sent "attributes" payload={"temperature":27,"humidity":31}
```

- 平台设备页 temperature/humidity 属性 5s 实时更新；
- 平台"命令下发"发送 `{"cmd":"ps"}` → 板子执行并回显线程表（远程终端）。

---

## 注意事项

- 平台接入层**不支持 QoS1 上报**（实测无 PUBACK 且会断连），本应用使用 QoS0；
- 接入点为域名且平台可能切换节点：连接失败时重新 `nslookup` 更新 `MQTT_SERVER_IP`；
- 下行命令 QoS0 一次投递，长度 ≤127 字节；
- payload JSON 曾因 32 字节缓冲截断导致平台解析失败（已修复为 64 字节）——扩展属性时注意缓冲余量。
