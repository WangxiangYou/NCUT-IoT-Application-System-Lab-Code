# IEEE 802.15.4 多节点通信实验系统
本系统基于 IEEE 802.15.4 无线通信协议，实现多节点之间的基础通信实验。系统通过点对点 MAC 层通信能力，实现**单播**、**广播**、**组播**三种通信模式，并支持双向数据交互。

### 特点

- ✅ 不使用 CTP 等路由协议
- ✅ 仅基于 IEEE 802.15.4 MAC 层通信
- ✅ 支持单播、广播、组播三种方式
- ✅ 支持双向通信（请求-响应）
- ✅ 支持多节点寻址
- ✅ 支持实验模式切换与日志输出

---

## 系统架构

### 节点角色

| 节点类型 | 数量 | 功能 |
|---------|------|------|
| 发送节点（Sender） | 1 | 控制发送、接收回应、统计结果 |
| 接收节点（Receiver） | ≥3 | 接收数据、判断目标、返回响应 |

### 地址分配

| 节点 | 短地址 | 说明 |
|------|--------|------|
| Sender | 0x0001 | 发送节点（协调器） |
| Receiver1 | 0x0002 | 接收节点1 |
| Receiver2 | 0x0003 | 接收节点2 |
| Receiver3 | 0x0004 | 接收节点3 |
| Receiver4 | 0x0005 | 接收节点4（可选） |

### 组播组配置

| 组ID | 成员 | 说明 |
|------|------|------|
| 0x01 | 0x0002, 0x0003 | 组播组1（Receiver1, Receiver2） |
| 0x02 | 0x0003, 0x0004 | 组播组2（Receiver2, Receiver3） |

---

## 文件结构

```
applications/ieee802154_comm/
├── ieee802154_comm_protocol.h   # 协议层头文件（帧格式、API定义）
├── ieee802154_comm_protocol.c   # 协议层实现
├── comm_sender_main.c           # 发送端主程序
├── comm_receiver_main.c         # 接收端主程序
└── README.md                    # 本文档
```

---

## 快速开始

### 1. 编译发送端

修改 `applications/SConscript`：

```python
using_app_comm_sender=1
using_app_comm_receiver=0
```

编译并烧录到发送节点。

### 2. 编译接收端

修改 `applications/SConscript`：

```python
using_app_comm_sender=0
using_app_comm_receiver=1
```

**重要**：修改 `comm_receiver_main.c` 中的 `LOCAL_ADDR` 来区分不同节点：

```c
// 节点1: 0x0002
#define LOCAL_ADDR  COMM_RECEIVER1_ADDR

// 节点2: 0x0003
#define LOCAL_ADDR  COMM_RECEIVER2_ADDR

// 节点3: 0x0004
#define LOCAL_ADDR  COMM_RECEIVER3_ADDR
```

编译并烧录到各个接收节点。

### 3. 运行实验

1. 先启动所有接收节点
2. 启动发送节点
3. 在发送节点终端输入命令进行实验

---

## 发送端命令

### MSH 命令列表

| 命令 | 说明 | 示例 |
|------|------|------|
| `unicast [addr] [msg]` | 发送单播消息 | `unicast 2 Hello` |
| `broadcast [msg]` | 发送广播消息 | `broadcast Hello` |
| `multicast [msg]` | 发送组播消息 | `multicast Hello` |
| `exp <1\|2\|3\|all>` | 运行实验 | `exp all` |
| `target <addr>` | 设置单播目标地址 | `target 3` |
| `stats` | 显示统计信息 | `stats` |
| `stop` | 停止当前实验 | `stop` |
| `comm_help` | 显示帮助信息 | `comm_help` |

### 实验模式

- `exp 1` - 运行单播实验
- `exp 2` - 运行广播实验
- `exp 3` - 运行组播实验
- `exp all` - 运行所有实验

---

## 接收端命令

| 命令 | 说明 |
|------|------|
| `rx_info` | 显示节点信息 |
| `rx_stats` | 显示接收统计 |
| `rx_groups` | 显示组播组信息 |
| `rx_reset` | 重置统计信息 |
| `set_addr <addr>` | 设置本节点地址 |
| `rx_help` | 显示帮助信息 |

---

## 数据帧格式

### 应用层帧结构

| 字段 | 长度 | 说明 |
|------|------|------|
| SrcAddr | 2B | 源地址 |
| DstAddr | 2B | 目标地址（组播时为组ID） |
| MsgID | 2B | 消息序号 |
| Mode | 1B | 通信模式（1=单播，2=广播，3=组播） |
| FrameType | 1B | 帧类型（1=数据，2=响应） |
| Payload | N | 数据内容 |

### 响应帧结构

| 字段 | 长度 | 说明 |
|------|------|------|
| SrcAddr | 2B | 响应源地址 |
| DstAddr | 2B | 响应目标地址 |
| MsgID | 2B | 原始消息编号 |
| Mode | 1B | 通信模式 |
| FrameType | 1B | 帧类型（2=响应） |
| Status | 1B | 状态码（0=成功） |
| RSSI | 1B | 信号强度 |
| Data | N | 响应数据 |

---

## 实验流程

### 实验一：单播实验

**目的**：验证点对点通信能力

**步骤**：
1. Sender 向 Receiver1 (0x0002) 发送数据
2. Receiver1 接收并返回响应
3. Sender 接收响应并记录

**验证点**：
- 地址过滤正确（其他节点不响应）
- 双向通信正常

**命令**：
```
exp 1
# 或
unicast 2 "Hello Node1"
```

### 实验二：广播实验

**目的**：验证广播通信能力

**步骤**：
1. Sender 发送广播消息
2. 所有 Receiver 接收
3. 所有 Receiver 返回响应
4. Sender 收集所有响应

**验证点**：
- 所有节点接收到消息
- 所有节点返回响应

**命令**：
```
exp 2
# 或
broadcast "Hello Everyone"
```

### 实验三：组播实验

**目的**：验证组播通信能力

**步骤**：
1. Sender 向组1发送消息
2. 组1成员（Receiver1, Receiver2）接收
3. 组成员返回响应
4. 非组成员（Receiver3）忽略消息

**验证点**：
- 组内成员正确接收
- 非组成员不响应

**命令**：
```
exp 3
# 或
multicast "Hello Group"
```

---

## API 接口

### 初始化

```c
// 配置通信参数
comm_config_t config = {
    .local_addr = 0x0001,
    .role = COMM_ROLE_SENDER,
    .response_timeout_ms = 500,
    .max_retries = 3,
    .enable_ack = true,
    .enable_auto_response = false,
};

// 初始化协议层
comm_protocol_init(&config);
```

### 发送函数

```c
// 单播
rt_err_t comm_send_unicast(uint16_t dst_addr, const uint8_t *data, uint8_t len);

// 广播
rt_err_t comm_send_broadcast(const uint8_t *data, uint8_t len);

// 组播
rt_err_t comm_send_multicast(comm_multicast_group_t *group, const uint8_t *data, uint8_t len);

// 发送响应
rt_err_t comm_send_response(comm_rx_packet_t *rx_packet, uint8_t status, 
                            const uint8_t *data, uint8_t len);
```

### 回调设置

```c
// 数据接收回调
void comm_set_rx_callback(comm_rx_callback_t callback);

// 响应接收回调
void comm_set_response_callback(comm_response_callback_t callback);
```

### 组播组管理

```c
// 创建组播组
rt_err_t comm_create_multicast_group(uint8_t group_id, uint16_t *members, 
                                      uint8_t member_count, comm_multicast_group_t *group);

// 加入组播组
rt_err_t comm_join_multicast_group(comm_multicast_group_t *group);

// 离开组播组
rt_err_t comm_leave_multicast_group(comm_multicast_group_t *group);
```

### 统计信息

```c
// 获取统计
void comm_get_statistics(comm_statistics_t *stats);

// 重置统计
void comm_reset_statistics(void);

// 打印统计
void comm_print_statistics(void);
```

---

## 日志格式

系统输出以下格式的日志：

```
[TX] Mode=Unicast To=0x0002 MsgID=1       # 发送日志
[RX] From=0x0002 MsgID=1 RSSI=-45         # 接收日志
[RESP] From=0x0002 MsgID=1 Status=0       # 响应日志
[ERR] Timeout waiting for response        # 错误日志
```

---

## 配置参数

在 `ieee802154_comm_protocol.h` 中可配置：

```c
/* 超时配置（毫秒） */
#define COMM_RESPONSE_TIMEOUT_MS    500     // 响应超时时间
#define COMM_MAX_RETRIES            3       // 最大重试次数

/* 帧相关配置 */
#define COMM_MAX_PAYLOAD_LEN        100     // 最大有效载荷长度

/* 组播配置 */
#define COMM_GROUP_MAX_MEMBERS      8       // 组播组最大成员数
```

---

## 注意事项

1. **地址唯一性**：每个节点必须配置唯一的短地址
2. **信道一致**：所有节点必须使用相同的信道（默认信道25）
3. **PAN ID 一致**：所有节点必须使用相同的 PAN ID（默认0x4242）
4. **组播组同步**：发送端和接收端的组播组配置必须一致
5. **响应延迟**：接收端会根据地址自动计算响应延迟，避免冲突

---

## 扩展功能（可选实现）

- [ ] RSSI 信号强度显示
- [ ] 重传机制
- [ ] 动态组管理
- [ ] 参数运行时配置
- [ ] 更详细的错误处理

---

## 故障排除

### ⚠️ 常见问题

#### 1️⃣ "Address mismatch, ignoring" - 无法接收消息

**症状**: 接收端接收到数据但被过滤掉

**原因**: MAC 头长度计算错误（已在 v1.1.0 修复）

**解决方案**:
- ✅ 确保使用最新代码（包含动态 MAC 头解析）
- 检查 `DIAGNOSIS.md` 了解技术细节

#### 2️⃣ 发送成功但接收端无反应

**可能原因**:
1. 信道不一致 → 检查两端 `ESP32C6_CONF_CHANNEL`
2. PAN ID 不同 → 检查 `ESP32C6_CONF_PANID`
3. 节点未启动 → 检查接收端是否在运行
4. 地址配置 → 确认 `LOCAL_ADDR` 设置正确

**排查步骤**:
```bash
# 发送端查看
comm_help

# 接收端查看
rx_info
```

#### 3️⃣ 响应丢失（Timeout）

**可能原因**:
1. 响应延迟太短 → 增加 `RESPONSE_WAIT_MS`
2. 节点距离过远 → RSSI 太低
3. 信道干扰 → 切换信道测试

**调试方法**:
```bash
# 检查 RSSI
exp 1  # 观察 RSSI 值

# 增加等待时间
# 修改 comm_sender_main.c 中的 RESPONSE_WAIT_MS
```

#### 4️⃣ 组播不工作

**检查项**:
1. 接收节点已加入组播组？
   ```bash
   rx_groups  # 查看组播组信息
   ```

2. 组 ID 匹配？
   - 发送端: `comm_sender_main.c` 中的 `COMM_GROUP_ID_1`
   - 接收端: `comm_receiver_main.c` 中的 `COMM_GROUP_ID_1`

3. 成员列表正确？
   ```c
   uint16_t group_members[] = {0x0002, 0x0003};  // 包含本节点
   ```

#### 5️⃣ 编译错误 "unknown type name 'mac_fcs_t'"

**原因**: 缺少必要的头文件

**解决方案**:
```c
#include "802154_proto.h"  // 已在 ieee802154_comm_protocol.c 中添加
```

### 🔍 日志分析

#### 发送端日志

```
✅ 正常:
[TX] Mode=Unicast To=0x0002 MsgID=1
I (18017) SENDER: tx OK, sent 42 bytes, ack=1
========================================
        Response Received
From:    0x0002
...

❌ 问题:
[TX] Mode=Unicast To=0x0002 MsgID=1
I (18017) SENDER: tx failed, error 3     ← 发送失败
[Result] TIMEOUT - No response received   ← 无响应
```

#### 接收端日志

```
✅ 正常:
I (18017) RECEIVER: rx OK, 42 bytes, rssi=-21
[RX] From=0x0001 MsgID=1 RSSI=-21
========================================
        Message Received
Mode:      Unicast
From:      0x0001
...

❌ 问题:
I (18017) RECEIVER: rx OK, 42 bytes, rssi=-21
[802154_COMM][D] Address mismatch, ignoring  ← 地址过滤失败
```

### 🛠️ 调试命令

| 命令 | 说明 |
|------|------|
| `comm_help` | 发送端帮助 |
| `rx_help` | 接收端帮助 |
| `stats` | 查看统计 |
| `exp 1` | 单播实验 |
| `set_addr 0x0005` | 动态修改地址 |

---

## 版本历史

- **v1.1.0** (2026-01-21)
  - ✅ 修复 MAC 头长度计算
  - ✅ 支持动态地址模式解析
  - ✅ 添加诊断文档

- **v1.0.0** - 初始版本
  - 支持单播、广播、组播
  - 支持双向通信
  - 支持 MSH 命令控制
  - 支持统计信息

---

---

## 深入技术细节

### MAC 帧头长度计算（已修复 v1.1.0）

#### 问题诊断

接收端会出现 "Address mismatch, ignoring" 错误，原因是 MAC 头长度计算错误。

**错误的实现**：
- 固定 MAC 头长度为 11 字节
- 实际 MAC 头长度因地址模式而异（可能是 11、17、23 字节）

#### 真实帧结构分析

```
原始帧数据 (十六进制示例):
21 c8 00 42 42 02 00 42 42 84 97 0a fe ff bd f5 f0 | 01 00 02 00 01 00 01 01...
└─────────────────────────────────────────────────┘   └──────────────────────
         MAC 头 (17 字节)                          应用层数据

MAC 头详细分解:
- FC (2B): 21 c8
- SeqNum (1B): 00
- DstPAN (2B): 42 42
- DstAddr Short (2B): 02 00 = 0x0002
- SrcPAN (2B): 42 42
- SrcAddr Long (8B): 84 97 0a fe ff bd f5 f0
─────────────────────────────────────────────────
总计: 17 字节 ✓
```

#### 地址模式编码表 (IEEE 802.15.4)

| 值 | 模式 | 长度 |
|----|------|------|
| 0 | 无地址 | 0B |
| 1 | 保留 | - |
| 2 | 短地址 | 2B |
| 3 | 扩展地址 | 8B |

#### 常见 MAC 头长度组合

| 场景 | 组成 | 长度 |
|------|------|------|
| 短-短 | FC(2)+SeqN(1)+DstPAN(2)+Dst(2)+SrcPAN(2)+Src(2) | 11B |
| 短-长 | FC(2)+SeqN(1)+DstPAN(2)+Dst(2)+SrcPAN(2)+Src(8) | 17B |
| 长-短 | FC(2)+SeqN(1)+DstPAN(2)+Dst(8)+SrcPAN(2)+Src(2) | 17B |
| 长-长 | FC(2)+SeqN(1)+DstPAN(2)+Dst(8)+SrcPAN(2)+Src(8) | 23B |

#### 修复方案

在 `ieee802154_comm_protocol.c` 中实现**动态 MAC 头解析**：

```c
/* 解析帧控制字段获取地址模式 */
mac_fcs_t *fcs = (mac_fcs_t *)&raw_frame[pos];
uint8_t src_addr_mode = fcs->srcAddrType;
uint8_t dst_addr_mode = fcs->destAddrType;

/* 根据地址模式动态计算 MAC 头长度 */
// FC(2) + SeqNum(1) + [DstPAN(2) + DstAddr(0/2/8B)] 
//       + [SrcPAN(0/2B) + SrcAddr(0/2/8B)]
```

**改进**：
- ✅ 支持所有地址模式组合
- ✅ 支持 PAN 压缩字段
- ✅ 准确定位应用层数据

---

## 修复前后对比

### ❌ 修复前

```
[802154_COMM][D] Address mismatch, ignoring

接收端使用错误的 MAC 头长度 (11B) 导致:
- SrcAddr 被读取为: 0x4242 (错误)
- DstAddr 被读取为: 0x97 84 (错误)
- 地址过滤失败，消息被丢弃
```

### ✅ 修复后

```
[RX] From=0x0001 MsgID=1 RSSI=-21

使用动态 MAC 头解析 (正确的 17B):
- SrcAddr 正确提取为: 0x0001 ✓
- DstAddr 正确提取为: 0x0002 ✓
- 地址过滤通过，消息正常处理
```

---

## 接收节点扩展

### 当前支持

系统预定义了 4 个接收节点地址：
- `0x0002` - Receiver1
- `0x0003` - Receiver2
- `0x0004` - Receiver3
- `0x0005` - Receiver4

### 如何添加更多节点

1. **修改协议头文件**：
   ```c
   // ieee802154_comm_protocol.h
   #define COMM_RECEIVER5_ADDR         0x0006
   #define COMM_RECEIVER6_ADDR         0x0007
   ```

2. **编译接收端**：
   ```bash
   # 修改 comm_receiver_main.c
   #define LOCAL_ADDR COMM_RECEIVER5_ADDR  // 0x0006
   
   # 编译
   scons --pyc=auto
   idf.py -p COM_PORT flash monitor
   ```

### 理论上限

- **地址空间**：IEEE 802.15.4 支持 65536 个地址（0x0000-0xFFFF）
- **响应收集**：使用 `uint32_t` 计数器，支持 42 亿+条响应
- **组播成员**：单个组播组最多 8 个成员

**结论**：实际上可以支持数十个甚至更多接收节点，没有硬性限制。

---

## 组播组配置详解

### 当前配置

```c
// Group 1: 包含 Receiver1(0x0002) 和 Receiver2(0x0003)
uint16_t group1_members[] = {0x0002, 0x0003};

// Group 2: 包含 Receiver2(0x0003) 和 Receiver3(0x0004)  
uint16_t group2_members[] = {0x0003, 0x0004};
```

### 预期行为

运行 `exp 3` 时：
- ✅ Receiver1(0x0002) - 在Group1中 → 响应
- ✅ Receiver2(0x0003) - 在Group1中 → 响应
- ❌ Receiver3(0x0004) - 不在Group1中 → 忽略

**预期结果**：`Received 2/2 response(s)`

### 组播组修改方法

修改 `comm_sender_main.c` 中的组成员列表：

```c
uint16_t group1_members[] = {0x0002, 0x0003, 0x0005};  // 添加 0x0005

// 然后重新编译并烧录发送端
// 接收端需要同步更新其加入的组播组
```

---

## 常见问题排查

### Q1: 组播只收到 1 个响应（应该 2 个）

**原因**：某个接收节点未运行或未加入组播组

**解决方案**：
```bash
# 接收端查看
rx_groups   # 确认已加入 Group 1
rx_info     # 确认节点地址正确
```

### Q2: 响应超时 (TIMEOUT)

**原因**：
1. 节点距离过远（RSSI < -80 dBm）
2. 信道干扰
3. 响应延迟设置太短

**排查步骤**：
```bash
# 检查 RSSI 值
exp 1           # 观察信号强度

# 如需调整超时时间，修改 comm_sender_main.c
#define RESPONSE_WAIT_MS 1000  // 增加等待时间
```

### Q3: 发送成功但接收端无反应

**检查清单**：
1. 信道一致？ → `ESP32C6_CONF_CHANNEL = 25`
2. PAN ID 一致？ → `ESP32C6_CONF_PANID = 0x4242`
3. 节点启动？ → 确认接收端在运行
4. 地址设置？ → `LOCAL_ADDR` 值正确

### Q4: 编译错误 "unknown type name 'mac_fcs_t'"

**解决方案**：
```c
#include "802154_proto.h"  // 确保此行存在
```

### Q5: 如何增加更多接收节点

详见上方 **接收节点扩展** 小节

---

## 版本更新记录

### v1.1.0 (2026-01-21)
- ✅ 修复 MAC 头长度计算（动态解析）
- ✅ 支持混合地址模式（短+长）
- ✅ 补充诊断文档
- ✅ 更新故障排除指南

### v1.0.0 (初始版本)
- 支持单播、广播、组播
- 支持双向通信
- 支持 MSH 命令控制
- 支持统计信息
