# IoT_wsn_06 —— 云平台数据处理和控制（ThingsCloud 实验指导）

> 承接关系：**IoT_wsn_05** 打通了"设备→云"的 MQTT 连接（属性上报 + 命令下发远程终端）；
> 本项目在其上完成**云侧**的数据处理与控制：云端数据存储、可视化与告警（目标 1）、
> 远程控制与设备反向控制闭环（目标 2），并对数据采集做**合规与隐私保护评估**（目标 3）。
>
> 设备侧固件 `mqtt_ctrl_main.c` 以 IoT_wsn_05 的实测代码为基线，补齐了 05 中遗留的
> "JSON 属性下发仅打印、由业务层处理"（见 05 代码注释）的反向控制业务层。

## 1. 实验目标与实现总览

| 项目目标 | 平台侧（ThingsCloud 控制台） | 设备侧（mqtt_ctrl_main.c） | 验收现象 |
|---|---|---|---|
| 1. 云端数据存储、可视化与告警 | 属性时序存储、仪表板组件、告警规则 + 通知渠道 | 周期上报 `{"temperature":x,"humidity":y,"led":z,"privacy":w}` | 图表实时刷新；超阈值/掉线时收到告警通知 |
| 2. 远程控制与设备反向控制 | 命令下发 / 属性下发（控制台手动、开关组件、定时任务、自动化联动） | 解析 `command/send/+`（msh 远程终端）与 `attributes/push`（LED/上报周期/隐私模式 执行 + 立即回执） | 仪表板拨开关 → 板载 LED 动作 → 开关回显 |
| 3. 合规与隐私保护评估 | 成员权限、数据导出/删除、审计记录 | `privacy_mode` 三档演示：正常 / 脱敏降频（数据最小化）/ 停止上报（撤回同意） | 合规自评表 + 三档模式的现象验证 |

---

## 2. 实验准备

### 2.1 平台侧：注册、项目与设备（三件套）

1. 注册/登录 [ThingsCloud](https://www.thingscloud.xyz) → 进入控制台 → 创建项目；
2. 项目内创建**直连设备**（MQTT 接入方式）；
3. 设备详情【连接】页取得接入三件套（与 IoT_wsn_05 相同，详见其 README）：
   - **接入点域名**（形如 `xxx.iot-api.com`）——本固件无 DNS，需在电脑上 `nslookup` 解析成 IP；
   - **AccessToken**（MQTT 用户名，"点此复制"）；
   - **ProjectKey**（MQTT 密码，"点此复制"）。
4. 在设备**物模型**中定义属性（标识符必须与固件 JSON 字段**逐字一致**，否则不入库）：

| 标识符 | 类型建议 | 方向 | 说明 |
|---|---|---|---|
| `temperature` | number | 上行 | 温度 ℃ |
| `humidity` | number | 上行 | 湿度 %RH |
| `led` | integer/boolean | 上行（回执） | LED 执行器状态，反向控制回显 |
| `privacy` | integer | 上行（回执） | 当前隐私模式 0/1/2 |
| `report_period` | integer | 下行 | 上报周期（秒，固件限幅 1~60） |
| `privacy_mode` | integer | 下行 | 隐私模式 0/1/2 |

### 2.2 设备侧：接线与固件烧录

**接线（二选一，默认开箱即用）：**

- **默认**：不接 DHT11；LED 长脚 → **GPIO8**、短脚 → GND（与 IoT_wsn_01 完全相同的接线）。固件发布仿真数据 `30,50`，LED 作为反向控制执行器；
- **真实采集**：DHT11 DATA → GPIO8（外接 10K 上拉），**LED 必须换到其它空闲脚**（两器件共用 GPIO8 会冲突）并修改 `CTRL_LED_PIN` 宏，同时把 `MQTT_DHT11_ENABLED` 改为 `1`。

**配置宏（`mqtt_ctrl_main.c` 头部，烧录前必填）：**

```c
#define MQTT_SSID            "your_wifi_ssid"     /* 外部热点 */
#define MQTT_PASSWORD        "your_wifi_password" /* 热点密码 */
#define MQTT_SERVER_IP       0x00000000u          /* TODO: nslookup 接入点域名, 0xAABBCCDD */
#define MQTT_BROKER_USERNAME ""                    /* TODO: AccessToken */
#define MQTT_BROKER_PASSWORD ""                    /* TODO: ProjectKey */
```

**编译开关（`applications/SConscript`，一次只能启用一个应用）：**

```python
using_app_IoT_wsn_03_Thread_IPC=0        # 其它已启用的应用一律置 0
##############  IoT_wsn_06  ######################
using_app_IoT_wsn_06_Cloud=1
```

```bash
cd bsp/A__TDY_C6_master && scons -j8
# 烧录 rtthread.bin（@ 0x10000）
```

**上电自检**（串口）：

```text
[MQTT] subscribed: "attributes/push" + "command/send/+"
[MQTT] sent "attributes" payload={"temperature":30,"humidity":50,"led":0,"privacy":0}
```

平台设备页 `temperature/humidity` 每 5 秒更新 → 准备完成。

---

## 3. 目标 1：云端数据存储、可视化与告警

### 3.1 数据存储（数据入湖）

设备发布到 `attributes` 主题的 JSON 由平台按物模型解析后分两路存储：

- **属性最新值**（设备详情页实时显示）；
- **时序历史数据**（设备详情的历史数据/曲线页可查，可缩放时间轴）。

进阶工具（控制台设备页，以平台当前界面为准）：

| 工具 | 用途 | 参考 |
|---|---|---|
| 历史数据曲线 | 观察 temperature/humidity 随时间变化 | — |
| [数据导出](https://www.thingscloud.xyz/blog/feature-device-data-export/) | 导出 CSV 留档/离线分析（合规审计用，见第 5 节） | 官方功能公告 |
| [SQL 查询](https://www.thingscloud.xyz/blog/feature-device-query-sql/) | 对历史数据做聚合统计（如日均温） | 官方功能公告 |
| [历史数据分析](https://www.thingscloud.xyz/blog/device-history-data-analysis-advanced/) | 对比/报表 | 官方博客 |

**实验任务**：让设备运行 ≥10 分钟 → 查看历史曲线是否有完整数据 → 导出一份 CSV（第 5 节合规检查还会用到）。

### 3.2 可视化（仪表板）

控制台 → **可视化**（仪表板）→ 新建仪表板 → 添加组件，逐个绑定本设备的属性：

| 组件 | 绑定属性 | 建议配置 |
|---|---|---|
| 仪表盘 | `temperature` | 量程 0~50，单位 ℃ |
| 仪表盘 | `humidity` | 量程 0~100，单位 %RH |
| 折线图 | `temperature`/`humidity` | 时间窗 30min，自动刷新 5s |
| 状态/文本组件 | `led` | 显示开/关（回执状态，目标 2 用） |
| **开关组件** | `led`（可下发） | **反向控制入口**，见第 4 节 |

组件刷新方式与当前平台版本有关，一般支持自动刷新间隔设置；`led` 一类的多状态/开关组件见[多状态开关组件](https://www.thingscloud.xyz/blog/feature-view-multi-switch-mode/)公告。

**实验任务**：完成 ≥4 个组件的仪表板 → 确认数据 5s 级刷新 → 截图存档。

### 3.3 告警（规则 + 通知 + 联动）

平台告警能力（[告警通知体系](https://www.thingscloud.xyz/blog/how-to-build-perfect-iot-alarm-notification/)）：

1. **属性阈值告警**：告警规则 → 选设备/属性 → 条件（如 `temperature > 28`，支持[动态阈值](https://www.thingscloud.xyz/blog/feature-alarm-conds-dynamic-threshold/)与[有效时段](https://www.thingscloud.xyz/blog/feature-alarm-rule-valid-time-spans/)）→ 告警级别 → 通知渠道；
2. **离线告警**：设备[不活跃通知](https://www.thingscloud.xyz/blog/feature-device-inactive-alarm-notify/)——设备掉线/停止上报时触发；
3. **通知渠道**：邮件、钉钉、企业微信、飞书、微信服务号、语音、WEBHOOK（按账号可用性选择，实验用邮件最简单）；
4. **告警管理**：告警历史、[恢复通知](https://www.thingscloud.xyz/blog/device-alarm-recovery-mechanism/)与[手动清除](https://www.thingscloud.xyz/blog/feature-device-alarm-clear-manually/)；
5. **告警→自动化联动**：见 4.3 第 5 步（[告警自动响应闭环](https://www.thingscloud.xyz/blog/alarm-to-automated-response-closed-loop/)）。

**实验任务**：

- 建一条 `temperature > 28` 的告警 → 触发方法二选一：对 DHT11 哈气（真实采集模式）/ 临时把阈值降到 25℃（仿真模式数据 30 恒触发）；
- 触发后检查：告警历史出现记录 + 收到通知（邮件/钉钉等）；
- **拔掉设备电源** → 等待离线告警通知（此现象在第 5 节"撤回同意"演示中还会出现）；
- 记录：从数据越限到收到通知的延时（可用历史数据时间戳 vs 邮件到达时间估算）。

### 3.4 目标 1 验收清单

- [ ] 属性最新值 5s 更新
- [ ] 历史曲线/导出可用
- [ ] 仪表板 ≥4 组件且自动刷新
- [ ] 阈值告警触发 + 通知到达
- [ ] 离线告警触发
- [ ] 告警可清除/有恢复记录

---

## 4. 目标 2：远程控制与设备反向控制逻辑

### 4.1 两条下行通路

| 通路 | MQTT 主题 | 固件行为 | 典型来源 |
|---|---|---|---|
| **命令下发** | `command/send/+` | payload 含 `"cmd":"..."` 字段或纯文本 → 提取后交 msh 执行 | 控制台命令下发（远程终端） |
| **属性下发** | `attributes/push` | 解析 `led`/`report_period`/`privacy_mode` → **执行 + 立即回执** | 控制台属性下发、仪表板开关组件、定时任务、自动化规则 |

### 4.2 反向控制闭环（本目标的核心）

"反向控制"包含两层含义，本实验都做了：

**① 下行控制 + 设备回执闭环**（设备把执行结果"反向"告诉云）：

```
 仪表板开关        ThingsCloud                 设备 (mqtt_ctrl_main.c)
     │ 拨到 ON         │                              │
     ├─────────────────► 属性下发 attributes/push {"led":1}
     │                 ├─────────────────────────────► 解析 JSON
     │                 │                              ├─ rt_pin_write(LED亮)
     │                 │                              └─ 立即回执 attributes
     │                 ◄─────────────────────────────┤ {"led":1,...}
     ◄─ 开关组件随回执属性翻转回显 ON                  │
```

**② 上行数据驱动的反向联动**（设备数据"反过来"触发云端控制）：

```
 温度超过阈值 ──► 告警规则触发 ──► 自动化规则 ──► 自动下发 {"led":1} ──► 设备执行
```

两个环扣在一起，就是"采集→告警→决策→控制→回执"的完整物联网控制闭环（对应平台
[告警到自动化响应闭环](https://www.thingscloud.xyz/blog/alarm-to-automated-response-closed-loop/)的设计思想）。

### 4.3 操作步骤（每步都在串口观察对应日志）

1. **控制台属性下发**：设备详情 → 属性下发（消息测试）→ 发送 `{"led":1}`：
   ```text
   [TC-DOWN] topic="attributes/push" payload="{"led":1}"
   [CTRL] led -> 1 (GPIO8)
   [MQTT] sent "attributes" payload={"temperature":30,...,"led":1,...}   ← 回执
   ```
   板载 LED 点亮；再发 `{"led":0}` 熄灭。
2. **仪表板开关组件闭环**：开关组件绑定 `led` 属性（可下发）→ 拨动开关 → 现象同上，且开关在回执后自动回显（若未回显说明回执丢了——见 4.4）。
3. **远程终端（命令通路）**：命令下发 `{"cmd":"ps"}`（或纯文本 `ps`）→ 串口回线程表；`free` 查内存——**远程运维**能力。
4. **在线调周期**：属性下发 `{"report_period":10}` → 串口 `[CTRL] report period -> 10s`，仪表板刷新节奏随之变慢——**云端调度设备采集频率**。
5. **自动化联动**：新建自动化规则"当 temperature 告警时 → 属性下发 `{"led":1}`" → 触发告警（3.3 方法）→ LED 亮。**告警即控制**。
6. **定时任务**：平台[定时任务](https://www.thingscloud.xyz/blog/feature-task-daily-timer-attribute/)在指定时间下发属性（如每晚 22:00 下发 `{"privacy_mode":1}` 进入脱敏模式——与目标 3 联动）。

### 4.4 可靠性与设计讨论（实验报告素材）

| 问题 | 现象/机制 | 对策 |
|---|---|---|
| **QoS0 一次投递** | 平台接入层不支持 QoS1 上行（IoT_wsn_05 实测）；下行同样可能丢 | 回执机制天然是**丢包探测器**：开关没回翻 = 命令丢了 → 再拨一次；关键命令设计"回执 + 超时重发" |
| **幂等性** | `{"led":1}` 重复执行结果一致 | 控制命令按幂等设计，重发无副作用 |
| **命令长度** | 下行 payload ≤127 字节（05 实测） | 控制字段保持精简；扩展属性注意 64 字节上报缓冲（05 曾因 32 字节截断踩坑） |
| **设备离线** | 下发不可达 | 下发前查在线状态；观察平台对离线下发是否有补发（记录实测行为） |
| **字段一致性** | 物模型标识符与 JSON 字段大小写敏感 | 双端统一命名表（见 2.1） |

### 4.5 目标 2 验收清单

- [ ] 控制台属性下发控制 LED 亮/灭
- [ ] 开关组件双向闭环回显
- [ ] `{"cmd":"ps"}` 远程终端执行
- [ ] `report_period` 在线生效
- [ ] 告警 → 自动控制的联动演示
- [ ] 记录一次"丢命令→重拨成功"的 QoS0 实测

---

## 5. 目标 3：数据采集使用的合规与隐私保护评估

> 本节是**评估报告**性质：结合法规原则给本系统做一次数据合规体检，并用设备固件
> 的 `privacy_mode` 做可执行的隐私演示。条款号仅供检索定位，写报告请以法条原文为准。

### 5.1 法规原则映射

| 原则 | 《个人信息保护法》(PIPL) | 《数据安全法》 | GDPR（出海参考） | 本系统落地情况 |
|---|---|---|---|---|
| 知情同意/告知 | 第 13、14 条 | — | Art.6/7 | ⚠ 需在产品页/实验报告附《隐私声明》（采集什么、为何、存哪、谁可看） |
| 最小必要 | 第 6 条 | 分类分级思想 | Art.5(1)(c) | ✅ 仅温湿度 + 设备状态，不采集位置/身份；`privacy_mode=1` 可降频 |
| 目的限定 | 第 6 条 | — | Art.5(1)(b) | ✅ 仅用于环境监控与告警 |
| 传输安全 | 第 51 条 | 数据安全保护义务 | Art.32 | ❌ 当前 1883 明文 MQTT（改进项，见 5.3） |
| 存储期限 | 第 47 条 | — | Art.5(1)(e) | ⚠ 需设定留存期限并到期删除（导出后清理） |
| 访问控制 | 第 51 条 | — | Art.32 | ⚠ 平台成员角色最小权限；看板分享用只读 |
| 删除/撤回 | 第 15、47 条 | — | Art.17 | ✅ `privacy_mode=2` 停止采集（可执行撤回演示）+ 平台删除设备 |
| 审计记录 | — | 安全义务相关条款 | Art.30 | ⚠ 定期导出操作记录/实验留痕 |

### 5.2 本系统数据盘点（画数据流是合规评估第一步）

```
DHT11/仿真 → 固件(JSON, 无个人标识) --MQTT 1883 明文--> ThingsCloud(存储/可视化/告警)
                                                        └→ 通知渠道(邮件/钉钉…含温度数值)
                                                        └→ 成员账号查看/导出
```

**关键判断**：纯环境温湿度一般**不构成个人信息**；但温度曲线 + 房间/设备归属可以
**推断住户作息与在家规律**——一旦与可识别个体关联即落入个人信息范畴，居住环境类
数据宜按个人信息谨慎处理（课堂讨论点：数据分类分级不是看单条数据，而是看**结合场景的可识别性**）。

| 采集项 | 个人信息？ | 风险 | 对策 |
|---|---|---|---|
| temperature/humidity | 视场景 | 推断作息/在家状态 | 脱敏、降频、限定留存 |
| 设备 ID/AccessToken | 间接标识 | 凭据泄露→冒充设备 | 一机一密、不入库不入仓库 |
| 告警通知内容 | 含数据快照 | 转发扩散 | 通知内容最小化 |
| 历史数据导出件 | 同上 | 离开平台后失控 | 导出件加密保存、用后删除 |

### 5.3 风险 → 对策 → 可演示性

| 风险 | 对策 | 本实验可演示 |
|---|---|---|
| 明文传输（1883） | 使用平台 TLS 接入端口（设备【连接】页查看是否提供 TLS 端口）；本工程帧级网络栈未实现 TLS（mbedtls 握手对 RAM/时延的代价见思考题 5） | ❌ 记为改进项 |
| 过度采集/高频率 | 数据最小化：`privacy_mode=1` → 上报降为至少 30s 一条 | ✅ 属性下发 `{"privacy_mode":1}`，看刷新变慢 |
| 无法撤回同意 | `privacy_mode=2` → 停止采集上报；随后设备被平台判离线（**恰好联动 3.3 的离线告警**——撤回是有成本的，这个现象本身值得写进报告） | ✅ |
| 凭据硬编码 | WiFi 密码/AccessToken/ProjectKey 填在宏里——**提交代码前清空**；凭据不进聊天记录/文档 | ✅ 检查 git 提交内容 |
| 越权访问 | 平台成员角色最小权限（管理员/运维/只读）；公开分享看板用只读链接 | ✅ 控制台配置 |
| 无限留存 | 导出后删除设备历史数据/重建设备 | ✅ 手动执行并记录 |
| 审计缺失 | 导出操作记录、实验报告留痕 | 部分 |

**隐私三档操作演示**（属性下发或仪表板组件均可）：

```text
{"privacy_mode":1}   # 脱敏：上报间隔强制 ≥30s（数据最小化）
{"privacy_mode":0}   # 恢复正常 5s
{"privacy_mode":2}   # 撤回：停止采集上报 → 约 1 分钟后平台判离线 → 离线告警
```

> 说明：本固件未实现 MQTT PINGREQ 保活（05 的设计取舍：用周期 PUBLISH 满足
> keepalive），所以 privacy=2 停发后连接会被 broker 判超时下线。这正好演示了
> "撤回同意后服务降级"的真实代价；若要"停数据不断控制"，见思考题 2。

### 5.4 合规自评检查表（10 项，逐项打 是/否/改进）

1. 是否公示采集内容、目的、方式（隐私声明）？
2. 采集项是否最小必要（无位置/身份等冗余字段）？
3. 传输链路是否加密（TLS）？
4. 是否设定存储留存期限并到期删除？
5. 平台访问是否最小权限、账号不共用？
6. 是否支持删除数据/撤回同意（privacy_mode=2 + 平台删除）？
7. 凭据（WiFi/AccessToken/ProjectKey）是否妥善保管、不入仓库？
8. 告警通知内容是否最小化（不含多余数据）？
9. 数据存储在境内还是境外（SaaS vs 自建）？是否涉及出境评估？
10. 是否保留操作/处理记录可供审计？

### 5.5 报告结论模板

> 本系统采集「温湿度 + 设备状态」数据，经评估属于「一般业务数据/视场景构成个人信息」；
> 已落实「最小化采集、撤回演示、权限控制」等措施；遗留风险为「明文传输、留存策略、
> 审计留痕」，改进路线为「TLS 接入 → 留存策略 → 导出加密 → 审计常态化」。

---

## 6. 设备固件说明（mqtt_ctrl_main.c）

以 `IoT_wsn_05/mqtt_main.c`（1479 行，实测可用）为基线，**仅增量修改**以下 8 处，其余逐行保留：

| # | 位置 | 改动 |
|---|---|---|
| 1 | 文件头注释 | 项目标题与目标说明 |
| 2 | 配置区 | 新增 `CTRL_LED_PIN`；`MQTT_DHT11_ENABLED` 默认 0（仿真数据 + LED 独占 GPIO8） |
| 3 | 静态变量区 | `s_pub_period_ms`/`s_led_state`/`s_privacy_mode`/`s_force_pub` |
| 4 | 新增函数 | `json_find_int()`：教学级 JSON 数值提取（支持空格与 true/false） |
| 5 | `main()` | LED 执行器初始化（低电平点亮） |
| 6 | 发布门控 | 周期运行时可调；privacy=2 停止采集（保留最后一条回执） |
| 7 | 上报 payload | 追加 `"led"`、`"privacy"` 字段（总长 < 64 字节缓冲限制） |
| 8 | 下行处理 | `attributes/push` 的 JSON 属性 → 解析/执行/置回执（05 的"业务层处理"空缺） |

**下发命令速查：**

| 下发 payload | 通路 | 设备动作 | 回执/现象 |
|---|---|---|---|
| `{"led":1}` / `{"led":0}` | attributes/push | LED 亮/灭 | 立即回执 `led` 字段，开关组件回显 |
| `{"report_period":10}` | attributes/push | 上报周期改 10s（1~60 限幅） | `[CTRL] report period -> 10s` |
| `{"privacy_mode":0/1/2}` | attributes/push | 正常/脱敏(≥30s)/停止上报 | `[CTRL] privacy mode -> x` |
| `{"cmd":"ps"}` | command/send/+ | msh 执行 | 串口回线程表 |
| `ps`（纯文本） | command/send/+ | msh 执行 | 同上 |

**串口日志样例（完整闭环一次）：**

```text
[TC-DOWN] topic="attributes/push" payload="{"led":1}"
[CTRL] led -> 1 (GPIO8)
[MQTT] sent "attributes" payload={"temperature":30,"humidity":50,"led":1,"privacy":0}
[TC-DOWN] topic="command/send/..." payload="{"cmd":"free"}"
[TC-DOWN] exec cmd: "free"
```

---

## 7. 常见问题排查

| 现象 | 原因与处理 |
|---|---|
| 平台属性不更新 | ① 物模型标识符与 JSON 字段不一致（大小写敏感）；② QoS0 丢包——看串口有无 `sent`；③ 接入点 IP 变了——重新 `nslookup` 更新 `MQTT_SERVER_IP` |
| 开关拨了没反应 | ① 设备离线（下发不可达）；② QoS0 丢命令——再拨一次（这本身就是实验现象）；③ 串口无 `[TC-DOWN]` → 订阅/连接问题，看 `subscribed` 日志 |
| `[CTRL]` 打印了但 LED 不动 | ① GPIO8 与 DHT11 冲突（见 2.2 接线二选一）；② 接线极性（低电平点亮）；③ 改了 `CTRL_LED_PIN` 但脚位不通用 |
| JSON 解析不生效 | 固件解析器只认 `"key":数值`（或 true/false），不支持嵌套/字符串值；字段名前后不能多字母 |
| privacy=2 后设备反复上下线 | 预期行为：停发后 broker 按 keepalive 判超时，固件自动重连——离线告警随之触发（见 5.3） |
| 连不上平台 | 热点密码/接入点 IP/AccessToken/ProjectKey 四要素逐一核对；`nslookup` 域名；见 IoT_wsn_05 README 的完整排查 |

---

## 8. 思考题与扩展实验

1. **可靠下发**：基于现有"回执"机制，设计"命令携带 id + 设备回执携带 id + 平台超时重发"的可靠控制协议（画时序图）；
2. **撤回但不断控**：privacy=2 目前会掉线——要"停数据、不断控制"，应加 MQTT PINGREQ 保活（固件）还是改用平台命令轮询（协议）？评估两种方案；
3. **告警-控制闭环应用**：把 4.3 第 5 步扩展成"温度高→开风扇(led 换继电器)、温度回 normal→自动关"的双向自动调节；
4. **数据分类**：若本系统部署在学生宿舍并按房间归属，数据类别如何变化？需要增加哪些保护措施（对照 5.4 表）？
5. **TLS 代价评估**：在帧级栈上加 TLS（mbedtls）需要多少 RAM/握手时间？对 5s 上报周期和能耗（对照 IoT_wsn_03 的占空比方法）有何影响？
6. **规模化凭据管理**：100 台设备用"一机一密"（AccessToken 各自独立）还是统一 ProjectKey？被泄露一台时两种方案的爆炸半径分别多大？

---

## 9. 已知限制

- 继承 IoT_wsn_05：帧级网络栈无 DNS/TLS，接入点 IP 变化需手动 `nslookup` 更新；上行 QoS0（平台接入层不支持 QoS1，实测）；
- `json_find_int` 为教学级解析（无嵌套/字符串/科学计数支持）；
- privacy=2 期间连接会被 broker 按 keepalive 下线（固件未实现 PINGREQ）——已转化为离线告警演示的一部分；
- 平台控制台界面持续演进，本文的操作路径以[平台官网](https://www.thingscloud.xyz)当前版本为准；
- 默认配置为仿真数据（30/50）；真实采集需按 2.2 换脚 + 置位 `MQTT_DHT11_ENABLED`。

---

## 参考链接

- ThingsCloud 官网与控制台：<https://www.thingscloud.xyz>
- [全方位设备告警通知体系](https://www.thingscloud.xyz/blog/how-to-build-perfect-iot-alarm-notification/)
- [动态阈值告警](https://www.thingscloud.xyz/blog/feature-alarm-conds-dynamic-threshold/) · [离线告警通知](https://www.thingscloud.xyz/blog/feature-device-inactive-alarm-notify/) · [告警恢复机制](https://www.thingscloud.xyz/blog/device-alarm-recovery-mechanism/)
- [多状态开关组件（可视化控制）](https://www.thingscloud.xyz/blog/feature-view-multi-switch-mode/)
- [理解设备属性](https://www.thingscloud.xyz/blog/feature-understanding-device-attributes/)
- [数据导出](https://www.thingscloud.xyz/blog/feature-device-data-export/) · [SQL 查询](https://www.thingscloud.xyz/blog/feature-device-query-sql/)
- [告警到自动化响应闭环](https://www.thingscloud.xyz/blog/alarm-to-automated-response-closed-loop/) · [自动化场景](https://www.thingscloud.xyz/blog/automation-scene-feature-released/) · [定时任务](https://www.thingscloud.xyz/blog/feature-task-daily-timer-attribute/)
- 设备侧基线：`applications/IoT_wsn_05/mqtt_main.c` 及其 README（实测接入参数）
