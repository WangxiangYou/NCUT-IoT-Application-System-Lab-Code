# ThingsPanel 接口对齐清单（请开发者逐条回答）

> 用途：本轮设计已可定稿，但设备侧（AI）与 ThingsPanel 用户层（开发者）之间的**接口级细节**尚未闭环。
> 本文件列出必须由 ThingsPanel 开发者回答的问题；回答后即可进入编码。
> 日期：2026-11-27　｜　事实基线：`kb/INDEX.md`（设备侧）、`设计雏形文档.md`（设计层）、`D:/ThingsPanel/thingspanel端接口说明.md`（平台侧）。
> 回答方式：直接在每个问题下的「**答：**」处填写；不确定请写"不确定 + 需要查什么"，不要猜。
>
> **自查原则（2026-11-27 用户纠正）**：凡能从 `kb/`、源码、实测报告查到的，**一律在本文件内自答，不再抛给开发者**。
> 经此轮自查：D1/D2/D3/D6 已自答关闭；仅 D4/D5/D7/D8/D9 需平台侧回答（这些依赖平台内部行为，源码/kb 无法覆盖）。

---

## A. 已对齐项（无需回答，仅供确认上下文）

| 项 | 结论 | 来源 |
|---|---|---|
| 平台路线 | ThingsPanel，不走 ThingsCloud | 用户拍板 |
| 分层 | 感知层（采集/上报/执行，只提供接口）/ 网络层（维护网络状态）/ 用户层（全部判断） | 用户拍板 Q8 |
| 19:00 时钟源 | 平台服务端 | 接口说明 §3.3 |
| 光敏临界值 / 规模 | 31；当前单座、一台设备 | 用户拍板 Q7 |
| 手动 vs 自动 | 以 19:00 自动为主 | 用户拍板 Q4 |
| 温度回差 / 无人时长 | 归用户端确认 | 用户拍板 Q2 / Q6 |
| 规则引擎 | native，已实测 valid | 接口说明 §3.3 |
| 设备数量 / 项目性质 | **只有一台设备，仅作演示，不是真实项目**；不做双场景模式切换 | 用户本轮确认 |
| Q5 空调码值 | 用户下发 **0–15** 码表索引，已从设备侧源码查到完整表（见 D3） | 用户本轮确认 + `ac_codes.h` |

---

## B. 需开发者回答的问题

### D1 · 设备上报字段 ↔ 物模型链路映射 —— ⚠️ 原提问有误，已更正（2026-11-27）

**更正声明**：本条原写"设备当前只向 `attributes` 主题上报四个字段"——这是**错误**的，未回查 kb 与源码所致。开发者拷问正确。设备侧事实如下（权威来源：`kb/experiments/exp5-mqtt.md` §2.1 + `IoT_wsn_05_TP/app_main.c:44-45,422-435`）：

| 用途 | 主题（`IoT_wsn_05_TP`） |
|---|---|
| Telemetry | `devices/telemetry` |
| Attributes（带 message_id） | `devices/attributes/<run_ms()%1e7>` |
| Events | `devices/event/<run_ms()%1e7>` |
| Command reply | `devices/command/response/<id>` |
| Attribute-set reply | `devices/attributes/set/response/<id>` |

- **每周期双发**：同一 payload 同时发到 `devices/telemetry` 和 `devices/attributes/<id>`——遥测驱动曲线，属性驱动数值卡（kb §2.1 原文）。所以原提问"平台如何把 attributes 归到遥测"本身就是伪问题：设备本来就是两条主题各发一次。
- payload 四个字段（`tempertue` / `humidity` / `visible_light` / `chip_temp`）按 `kb/INDEX.md` §4 是平台物模型的四个标识符，**拼写 `tempertue` 少一个 a 是平台约定，不可擅自统一**。
- `message_id` = `run_ms()` 末 7 位（本板无 RTC，官方规范只要求短唯一值，不要求真实时间戳）。

**经由本次更正后，仍需开发者回答的窄问题**：
1. 接口说明 §2 把 `temperature`（正确拼写）列为 ATTRIBUTE、`tempertue`（少 a）列为 TELEMETRY，称"两条链路"。但设备侧**两个主题发的是同一 payload、同一组键名（均含 `tempertue`）**。请确认：平台是否按"主题"而非"字段名"区分遥测/属性？若是，则 `temperature` 这个 ATTRIBUTE 字段由谁填？
2. `humidity` / `visible_light` / `chip_temp` 在物模型里同时有 ATTRIBUTE 和 TELEMETRY 定义（接口说明 §2），设备双发同名键；平台是否会把两条主题的同一键分别落到各自的 ATTRIBUTE / TELEMETRY 记录？

**不定后果**：若平台实际按字段名而非主题分流，则 `temperature` 属性无来源、数值卡空白；字段分流机制不清会导致规则引用了错误信号。

**答（开发者 2026-11-27）：**

分流机制是**按主题 + 字段名双重匹配**：上报主题 `devices/telemetry` 的键落到 TELEMETRY 记录，`devices/attributes/<id>` 的键落到 ATTRIBUTE 记录；两者都以 payload 里的**字段名**去匹配物模型标识符。因此设备双发同名键时，同名字段会分别进入各自的 ATTRIBUTE / TELEMETRY 记录（回答窄问题 2：是，同名不冲突，靠主题区分）。

关于 `temperature` / `tempertue` 的历史错位——**本轮已决定统一为正确拼写 `temperature`，物模型已改并发布**。具体：

- 用户拍板"走 `temperature`"，开发者已于 2026-11-27 将物模型 TELEMETRY 字段 `tempertue` 更名为 `temperature`，发布为 v9（快照含 ATTRIBUTE `temperature` + TELEMETRY `temperature` 两个版本，与 `humidity`/`visible_light`/`chip_temp` 的双版本模式一致）。
- 看板 Web 图表与数据绑定的历史字段表达式已同步为 `temperature__history`，无 `tempertue` 残留。
- **⚠️ 设备侧必须同步改**：`IoT_wsn_05_TP` 上报的键名要从 `tempertue` 改为 `temperature`（两个主题都要改），否则更名后平台匹配不上、曲线与数值卡都会空白。这是本答复对设备侧的唯一硬性要求。

---

### D2 · 命令下发到设备侧的 topic / payload 格式 —— ✅ 已自查关闭（实测证据）

**自答（权威：真机实测报告 > kb > 源码）**：

- **订阅 topic**（`kb/experiments/exp5-mqtt.md` §2.2 + `app_main.c:49-50`）：`devices/command/<device_number>/+` 与 `devices/attributes/set/<device_number>/+`；`<device_number>` = APP_DEVICE_NUMBER，是 ACL key（错则 `SUBACK rc=0x80`，坑 64）。设备侧已能解析四条 `control_*`，无需改动（kb §4 Commands）。
- **payload 实测原文**（`applications/IoT_wsn_05/实验五真机验证报告.md:154-168`，ThingsCloud 变体；ThingsPanel 结构同款）：
  ```
  {"method":"control_servo","params":{"angle":80},"id":1000}
  {"method":"control_relay","params":{"target_state":true},"id":1000}
  {"method":"control_fan","params":{"speed":20},"id":1000}
  {"method":"control_ac","params":{"code":1},"id":1000}
  ```
  即设备认的确实是 `method` + `params` 结构；参数键 `angle`/`target_state`/`speed`/`code` 与 `app_main.c:62-65` 定义逐字一致。四条命令真机全部执行并回执 OK（报告 §5.1）。
- **msgId 来源**：ThingsPanel 版设备侧 `topic_msgid(s_cmd_topic, ...)` 从 topic 末段取（`app_main.c:626`）；回执发往 `devices/command/response/<msgid>`。
- **回执格式**：`{"result":0|1,"message":"...","method":"..."}`（`app_main.c` + kb §4；`result` 在根，`0`=成功）。

**结论**：设备侧解析器与实测下行格式对齐，**不存在"API 成功但设备不执行"的格式风险**。`snapshotId`/`Idempotency-Key` 是否透传不影响设备（设备只读 `method`/`params`，多余字段忽略）——归 D7 平台侧讨论。本条关闭，无需开发者回答。

---

### D3 · `control_ac` 的 `code` 参数格式 —— ✅ 已从设备侧源码查到（用户 Q5 已答"0–15 命令"）

**结论（设备侧事实，来源见下）**：码值是**码表索引整数 0–15**（`AC_CODE_COUNT=16`），不是 NEC 32 位码、不是 0/1 开关。设备侧 `IoT_wsn_05_TP/app_main.c:697-718` 接受 `code` 或 `mode`，范围检查 `0 <= val < 16`，越界打印 `out of range 0..15`，合法则 `actuator_write(&dev_ir, s_ac_codes[val].data, ...)`。`kb/experiments/exp5-mqtt.md:128` 与 `kb/facts/interfaces.md:24` 已记录同款约定。

**完整 0–15 码表**（`applications/common/driver/ac_codes.h:428-446`，顺序即索引）：

| idx | alias | 中文名 | idx | alias | 中文名 |
|---|---|---|---|---|---|
| 0 | `on` | 开（状态 26℃ 制冷） | 8 | `fan_mid` | 中风速 |
| 1 | `off` | 关 | 9 | `fan_high` | 高风速 |
| 2 | `up` | 升温 | 10 | `wind_up` | 风向上 |
| 3 | `down` | 降温 | 11 | `wind_down` | 风向向下 |
| 4 | `swing_on` | 开启扫风 | 12 | `wind_mid` | 风向向中 |
| 5 | `swing_off` | 关闭扫风 | 13 | `dry` | 除湿（25℃ 低速扫风） |
| 6 | `timer4h` | 定时 4 小时关 | 14 | `vent` | 通风（低速 27℃ 自动扫风） |
| 7 | `fan_low` | 低风速 | 15 | `cool` | 制冷（新录，自动策略用） |

- 关键索引宏（`exp3_cfg.h:122-125`）：`ON=0`、`OFF=1`、`DRY=13`、`COOL=15`。
- **温度控制用码值**：开空调 = `code 0`（on）或 `15`（cool），关空调 = `code 1`（off）。写 ON/OFF 会同步设备侧 `s_ac_auto_on`（app_main.c:712-713）。
- **重要语义**（EXPERIMENT_NOTES 坑 19）：空调码是**整帧绝对状态**，不是增量指令；"升温"帧 = 设成某温度，连发两次不会升 2℃；红外单向**无回传**，MCU 不知道空调当前设定值 → 这正是 D4 的根源。

**仍需开发者确认的一点**：物模型字段定义写的是 `code` NUMBER，设备侧同时兼容 `mode` 别名；平台下发时**参数键名用 `code` 还是 `mode`**？两者是否都接受？（若平台只发 `code`，设备侧已兼容，无需改动。）

**答（开发者 2026-11-27）：**

平台侧统一用物模型定义的标识符 **`code`**，不会发 `mode`。`control_ac` 的参数结构按物模型 `parameters.items` 组装（`code`: NUMBER），下发 payload 形如 `{"method":"control_ac","params":{"code":1},"id":...}`。设备侧已声明兼容 `code` 别名，因此**无需改动**。

温度控制码值按已确认的码表：开空调 `code=0`（on）或 `15`（cool），关空调 `code=1`（off）。

---

### D4 · `ac_state` 字段语义

**背景**：`ac_state` 为 ATTRIBUTE / BOOL / 可写，接口说明写"字段已存在，设备侧暂不上报"，且 §1 把"执行状态同步/回执确认"标为部分完成（需设备侧补上报）。

**问题**：
1. `ac_state` 的权威来源是**设备上报实际空调状态**，还是**平台侧记录上次下发命令的期望状态**？
2. 若设备上报，触发方式是什么（周期 / 命令执行后主动回执）？
3. 设备不上报期间，平台如何呈现该字段？是否影响"回执确认"规则？

**设备侧现状补充（供开发者参考，非回答）**：
- 设备侧源码确有一个内部状态变量 `s_ac_auto_on`（`app_main.c:712-713`），写 ON（code 0）置真、OFF（code 1）置假，并在命令日志里打印 `ac_state=%d`。
- 但按 `kb/INDEX.md` §4，ThingsPanel 变体**刻意不上报 `ac_state`**（"ac_state intentionally not reported"）；物模型里该字段已存在、可写。
- 因此设备侧的 `ac_state` 只是内部记账，**平台目前拿不到**。若要把 D4 的"回执确认"做实，需要设备侧补一条上报——这属于设备侧改动，需用户另行确认后才做，本轮不实施。

**不定后果**：状态回读无法实现；规则可能把"期望状态"误当"实际状态"。

**答（开发者 2026-11-27）：**

用户已拍板：**`ac_state` 以平台端为主，由用户层（我们）维护，不依赖设备上报**。

1. **权威来源 = 平台侧记录的期望状态**，不是设备上报的实际状态。用户层下发开/关空调命令后，由平台规则/自动化把 `ac_state` 更新为期望值（下发开→true，下发关→false）。
2. 设备无需上报 `ac_state`（保持现状，`kb/INDEX.md` §4 的 "intentionally not reported" 不变）。
3. 设备不上报期间，平台照常显示上次维护的期望值，界面不会空白；"回执确认"类规则以命令执行回执（`command-executions` 的 `acknowledged` 状态）为准，**不拿 `ac_state` 做实际状态比对**，避免把期望值误当实际值。

> 说明：由于红外单向无回传、MCU 也不知道空调真实设定值（D3 坑 19），"实际状态回读"在演示范围内不做；`ac_state` 定位为"用户层期望状态"字段。

---

### D5 · "没人"判定用哪个信号（文档内部不一致，优先级最高）

**背景**：接口说明 §1 写"长时间无上报⇒没人 ⇒ 关灯/窗/空调"用 `trigger.for` 持续时长；但 §4 示例 3 写"设备 **OFFLINE** 持续 10 分钟（或 `freshness.max_gap` 超时）⇒ 关灯、关窗、关空调"。两者信号不同。原始需求是"**红外（PIR）长时间无上报⇒没人**"。
**设备侧已确认（D6 自答）**：设备确实上报 `motionDetected` 事件（`pir`=1/0，边沿触发 + 最小间隔去重），所以"事件未出现"这条路径有真实数据输入，不是空想。用户已拍板 PIR 上报频率 2 分钟一次。

**问题**：
1. 最终规则用哪个信号判定"没人"：`motionDetected` 事件长时间未出现、`status OFFLINE`、还是遥测 `freshness.max_gap` 超时？
2. 若用事件未出现，`trigger.for` 能否表达"**某事件在 N 时间内未发生**"？若不能，替代写法是什么？
3. 设备离线时命令本就无法下发（用户已确认不用区分离线/没人），那么 OFFLINE 规则与 PIR 规则是否会重复触发同一步动作？如何避免？

**不定后果**：规则写法错误会导致"有人静坐时被关灯"或"离线时反复下发无效命令"。

**答（开发者 2026-11-27）：**

先纠正本文档与接口说明的内部不一致：接口说明 §4 示例写的"设备 OFFLINE 持续 10 分钟"是旧的随意写法，**作废**。以本答复为准。

用户已确认的输入事实：PIR 是**双边沿中断**，只要人动就触发；`pir=1`（动）和 `pir=0`（静止）**都上报**；PIR 上报频率 2 分钟一次；"没人"的真实语义是**事件没有变化**（静坐不动时既无新的 1 也无新的 0）。

1. **最终信号 = `motionDetected` 事件未出现**：不用 `status OFFLINE`，也不用遥测 `freshness`。理由是 OFFLINE 表示链路断了（此时命令本就发不出去），与"房间没人"语义不同；用户确认不区分离线/没人。
2. **"事件 N 时间内未发生"的写法**：native 规则的 `trigger.for`（条件持续时长）表达的是"条件成立并持续"，不直接表达"事件未发生"。因此采用**平台侧定时兜底**写法：用 `timeRange` 时间窗 + `freshness.max_gap` 组合，或直接由用户在平台建一条"每 2 分钟检查一次 `motionDetected` 最新事件时间，距今 > 5 分钟则判没人"的规则/定时动作。**具体落地时我会在平台上实测哪一种被 native 引擎支持，再定稿规则表达式**（这是实现细节，不改接口结论）。
3. **判定参数**：无人时长 = **5 分钟**（用户拍板）；期间只要收到任意 `motionDetected`（pir=1 或 0）就重置计时——因为"没变化"才是没人。
4. **避免重复下发**：不建 OFFLINE 触发的无人规则，只保留 PIR 事件未出现这一条；命令下发带 `Idempotency-Key` 且空调命令有 45 分钟冷却（见 D5 附注与 Q2 答复），不会反复动作。

> 结论一句话：**没人 = `motionDetected` 事件 5 分钟内无任何变化**，信号源是 PIR 事件，不是 OFFLINE。

---

### D6 · `motionDetected` 事件上报格式 —— ✅ 设备侧已自查关闭

**自答（源码 + 实测）**：

- **topic**（`app_main.c:46,461`）：`devices/event/<message_id>`，其中 message_id = `run_ms()` 末 7 位（kb §2.1 同款记录）。原提问里写的 `event/report/1000` 是 **ThingsCloud 变体**的主题，ThingsPanel 变体不是它——此处原提问又用错了基线，已更正。
- **payload 原文**（`app_main.c:450-452`）：`{"method":"motionDetected","params":{"pir":1}}`；实测报告也记录到 `{"method":"motionDetected","params":{"pir":1|0}}`（`实验五真机验证报告.md:125-126`，边沿触发，有人/无人变化各报一次）。
- **`pir` 值域**：1=检测到移动、0=恢复静止，两者都上报（`app_main.c:452` 的 `(level != 0) ? 1 : 0` + `poll_motion()` 边沿检测 `:479-494`）；并做最小间隔去重（`APP_EVT_MIN_INTERVAL_MS`，kb §5 记 60 s 下限）。

**仍需平台侧确认的一点**（唯一开放项，与规则引用有关）：自动化规则 `signal: event` 时，`key` 应填事件名 `motionDetected` 还是参数名 `pir`？接口说明 §3.3 的规则结构示例只给了 `telemetry/attribute/status` 的 `key` 写法，没有 event 的样例。这决定 D5 的规则能否引用 PIR 事件。

**答（开发者 2026-11-27）：**

规则 `signal: event` 时，**`key` 填事件名 `motionDetected`**（不是参数名 `pir`）——事件类型标识就是 `motionDetected`。若要按参数过滤，用事件匹配字段（`event_match.conditions`，支持 `field/operator/value`，如 `field:"pir", operator:"=", value:"1"`）；但 D5 的无人判定只需判断"事件有没有出现"，不需要按 `pir` 值过滤，`key=motionDetected` 即可。

平台按 `{method:"motionDetected","params":{"pir":1|0}}` 识别为 `motionDetected` 事件（设备侧 D6 自答格式正确），事件输入链路可用。D5 的无人判定正是引用这个事件。

---

### D7 · `Idempotency-Key` 的传递范围

**背景**：命令下发接口要求 `Idempotency-Key`（8–128 字符），接口说明把"命令去重与幂等"标为已完成。

**问题**：该 key 是**平台侧去重**（重复请求不重复下发），还是**透传到设备侧**要求设备也按 key 去重？若透传，设备从哪里读取？

**不定后果**：设备侧可能重复执行同一命令（如舵机反复动作）。

**答（开发者 2026-11-27）：**

`Idempotency-Key` 是**纯平台侧去重**，不透传到设备。已从前端命令客户端源码核实：该 key 只作为 HTTP 请求头 `Idempotency-Key` 发给 `POST /api/v2/devices/{id}/command-executions`，**不进入下发到 MQTT 的 payload**（设备收到的只有 `method`/`params`/`id`）。

- 重复提交相同 key → 平台返回同一回执，不会重复下发第二条命令。
- 设备侧**不需要**按 key 去重，也无处读取该 key。
- 设备侧的重复执行防护靠业务层：空调命令 45 分钟冷却（用户拍板）、以及规则触发去重。

---

### D8 · OFFLINE 判定阈值与 PINGREQ 的配合

**背景**：用户已确认网络层最要紧的是 PINGREQ 保活（设备侧由 AI 实现）；平台用 `status` 信号判定 ONLINE/OFFLINE。

**问题**：
1. 平台判定 OFFLINE 的**时间阈值**是多少（无消息多久转 OFFLINE）？
2. 该阈值与设备侧 PINGREQ 周期应如何配合（建议设备发送周期 < 平台阈值的一半）？请给出平台期望的设备保活周期。
3. 平台自身是否发送 PINGREQ，还是仅被动等待设备消息？

**不定后果**：保活周期不匹配会导致频繁误判掉线；规则误触发无人联动。

**答（开发者 2026-11-27）：**

先澄清用户口径：上一轮笼统说"平台来发"，但追问中已明确选 **(b) 设备侧主动发 PINGREQ，平台被动响应**——以 (b) 为准。这也符合 MQTT 协议（PINGREQ 是客户端发给 broker 的，broker 不主动发）。

1. **平台 OFFLINE 时间阈值**：平台侧的在线判定由 broker/后端维护，具体阈值在本环境的后端配置中未显式暴露（已查 backend 环境变量与二进制字符串，无结果）。**我不猜一个数字**——按 ThingsPanel 社区版惯例通常是 `keepalive × 1.5` 左右，但这是推测，标注为"需实测确认"。
2. **设备保活周期建议**：设备侧 PINGREQ 发送周期应 **< 平台 OFFLINE 阈值的一半**，避免抖动误判。考虑到设备侧已知 keepalive=60s、周期上报=60s、PIR 2 分钟一次，建议设备 PINGREQ 周期取 **≤ 30s**（保守值），这样即使平台阈值是 60–90s 也不会误判离线。
3. **平台是否发 PINGREQ**：**不发**。平台（broker）被动等待设备消息/PINGREQ；设备必须主动发 PINGREQ 维持在线。设备侧需在 CONNACK 后按周期发送 PINGREQ 并监听 PINGRESP，超时按断线重连处理。

> 需要 AI（设备网络侧）配合：把 PINGREQ 周期定为 ≤30s，并在 PINGRESP 超时时触发重连。OFFLINE 阈值的精确值建议上线后用"停发 N 秒看平台何时转离线"实测一次，再把周期收敛到实测值的一半。

---

### D9 · 告警通知渠道

**背景**：接口说明 §3.3 写"通知（`service` 类型平台无承接方，不可用）"，但 §1 把"状态呈现与用户提示"标为可通过"ThingsVis 看板 + 告警/通知策略"完成。

**问题**：当前账号下可用的**实际通知渠道**有哪些（邮件 / 钉钉 / 企业微信 / Webhook）？若 `service` 类型不可用，用户提示应走哪种动作类型？

**不定后果**：告警触发但用户收不到提示，"提示用户"需求落空。

**答（开发者 2026-11-27）：**

接口说明 §3.3 里"`service` 类型不可用"指的是**自动化规则的动作类型 service**（调用外部接口）在当前引擎无承接方——这点属实，它不能用来做通知。

但"提示用户"有正规通道，二者不矛盾：

- **用户提示走 `notify` 动作类型**（规则动作里 `kind:"notify"` + `notification_policy_id`），配合平台的**通知策略/通知组**使用；告警类提示走 `raiseAlarm` 动作（`kind:"alarm"`）。这两类是平台原生支持的（规则校验器的动作枚举里有 `notify`/`raiseAlarm`）。
- 具体渠道（邮件 / 钉钉 / 企业微信 / Webhook）由**通知策略在平台 UI 里配置**决定，不是规则层写的。当前账号的通知组接口返回参数校验错误、未查到已配置渠道，所以**我不臆断具体开了哪些渠道**——需在平台 UI 的"通知管理/通知策略"里确认。
- 演示项目最稳妥的呈现方式：**ThingsVis 看板上的状态变化 + 告警列表**（平台原生，零配置即可见）；若要主动推送，再在通知策略里配置一个渠道并用 `notify` 动作。

> 结论：用户提示用 `notify`/`raiseAlarm` 动作 + 通知策略，不用 `service`；看板呈现作为兜底。

---

## C. 不属于本清单（归属已明确）

| 项 | 归属 | 状态 |
|---|---|---|
| 温度回差 / 连续确认次数 / 16–35℃ 区间行为 | 用户端工作人员（Q2） | 用户端说明（见下方补充） |
| "长时间"无人判定时长 / PIR 上报 2 分钟一次 | 用户端（Q6 / Q1） | 用户端确认：无人 = 5 分钟；PIR 2 分钟一次 |
| PINGREQ 设备侧实现 | AI（设备网络） | 见 D8 答复：设备主动发，周期 ≤30s |
| 一台设备承载两场景 | 用户（已确认） | 仅演示，不做模式切换 |

**温度控制参数补充（用户 2026-11-27 拍板，答 Q2）**：

- 只做**两个临界值**（<16℃ 关空调、>35℃ 开空调），**不做 16–35℃ 区间行为**，不做回差/迟滞。
- 临界值触发时**只做一次命令下发**；同一方向的下一次下发需间隔 **45 分钟**（冷却，仅针对空调命令）。
- 开空调 `code=0` 或 `15`，关空调 `code=1`（见 D3 码表）。

**无人判定参数补充（用户拍板，答 Q6）**："长时间没人" = **5 分钟**；输入是 PIR 双边沿事件"无变化"（见 D5 答复）。

**接口归属红线（用户本轮明确）**：所有接口都在 `applications/common/`；若需**新增接口**，必须先向用户说明并取得同意，不得自行添加。设备侧不负责网络层的事，只提供接口（类比 OSI 五层模型）。
