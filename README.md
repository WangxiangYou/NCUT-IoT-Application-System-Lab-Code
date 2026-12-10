# 南昌航空大学物联网应用系统设计实验代码

基于 ESP32-C6 与 RT-Thread 5.2.1 的物联网应用系统课程实验代码，覆盖 GPIO、传感器、Wi-Fi、MQTT 接入、组件化重构、四线程架构与 ThingsPanel 平台协同等实验内容。

项目说明见 [README_ZH.md](README_ZH.md)，实验过程与问题记录见 [EXPERIMENT_NOTES.md](EXPERIMENT_NOTES.md)，最终设计说明见 [最终设计文档.md](最终设计文档.md)。

## 目录概览

- `applications/Elementary_Experiments/`：各次基础实验（点灯、Wi-Fi、MQTT、配网等）
- `applications/IoT_wsn_*/`：综合实验各阶段固件
- `applications/common/`：三族接口与公共组件（`iface/`、`components/`、`config/`、`driver/`）
- `kb/`：工程事实、实验记录、设计决策与踩坑记录
- `libraries/`、`drivers/`：芯片支持包与第三方组件

## 编译

在 WSL 中进入本目录后执行：

```bash
scons -j8
```

应用通过 `applications/` 下的开关选择，同一时刻只启用一个应用入口。

## 凭据填写说明（重要）

本仓库已对公开版本做脱敏处理，以下宏均为占位符，**烧录前请按自己的环境填写**：

| 位置 | 宏 | 含义 |
| --- | --- | --- |
| `Elementary_Experiments/mqtt/mqtt_main*.c` | `MQTT_PASSWORD` | Wi-Fi 热点密码 |
| 同上 | `MQTT_BROKER_PASSWORD` | MQTT broker 认证密码 |
| `mqtt_main_thingscloud.c` | `MQTT_BROKER_USERNAME` / `MQTT_BROKER_PASSWORD` | ThingsCloud AccessToken / ProjectKey |
| `WIFI_Connection*` | `AP_PASSWORD` | 自建热点密码 |

占位符统一为 `CHANGE_ME`、`CHANGE_ME_AP`、`CHANGE_ME_BROKER`、`CHANGE_ME_TOKEN`、`CHANGE_ME_KEY`。
请勿把真实凭据提交到公开仓库。

## 说明

代码与文档仅用于课程学习与交流。公开仓库不包含个人工作日志、报告生成脚本及未脱敏的凭据。
