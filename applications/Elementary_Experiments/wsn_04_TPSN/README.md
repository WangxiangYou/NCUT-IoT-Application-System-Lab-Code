# TPSN 无线传感器网络时间同步系统
本系统基于 TPSN (Timing-sync Protocol for Sensor Networks) 算法，实现无线传感器网络中多节点的高精度时间同步。系统通过 IEEE 802.15.4 无线通信协议，实现主节点与多个从节点之间的时间校准。

## 特点

- ✅ 基于 TPSN 算法的高精度时间同步
- ✅ 1μs 硬件精度时间戳
- ✅ 支持多从节点同步
- ✅ UART 命令控制接口
- ✅ RGB LED 状态指示
- ✅ 实时时间偏移计算与校准
- ✅ 支持手动时间偏移模拟

---

## 系统架构

### 节点角色

| 节点类型 | 数量 | 功能 |
|---------|------|------|
| 主节点（TimeSyncProvider） | 1 | 接收同步请求，返回时间戳，作为时间基准 |
| 从节点（TimeSyncRequester） | ≥1 | 发送同步请求，计算时间偏移，执行时间校准 |

### 地址分配

| 节点 | 短地址 | 说明 |
|------|--------|------|
| 主节点 | 0x1111 | 时间同步基准节点 |
| 从节点1 | 0x5671 | 从节点1 |
| 从节点2 | 0x5672 | 从节点2 |
| 从节点3 | 0x5673 | 从节点3 |
| 从节点4 | 0x5674 | 从节点4 |

### 网络配置

| 参数 | 值 | 说明 |
|------|------|------|
| PAN ID | 0x4242 | 网络标识符 |
| 信道 | 19 | 无线通信信道 |
| 通信协议 | IEEE 802.15.4 | 无线通信协议 |
| 时间精度 | 1μs | 硬件时间戳精度 |

---

## 文件结构

```
wsn_04_TPSN/
├── TimeSyncProvider_main.c   # 主节点主程序
├── TimeSyncRequester_main.c # 从节点主程序
├── timestamp_utils.c         # 时间戳工具实现
├── timestamp_utils.h         # 时间戳工具头文件
└── README.md                 # 本文档
```

---

## 快速开始

### 1. 编译主节点

`TimeSyncProvider_main.c` 中的地址配置（如果需要，一般不需要修改）：

```c
#define SHORT_TEST_SENDER 0x1111     // 源短地址
#define LOCAL_ID  0x11               // 源ID
#define LOCAL_NUM 1111               // 源序列号
```

编译并烧录到主节点设备。

### 2. 编译从节点

修改 `TimeSyncRequester_main.c` 中的地址配置，为每个从节点分配唯一地址：

```c
// 从节点1
#define SHORT_TEST_SENDER 0x5671     // 源短地址
#define LOCAL_ID  0x71               // 源ID
#define LOCAL_NUM 5671               // 源序列号
#define PACKET_TYPE_TIMESYNC   0x71  // 时间同步包类型

// 从节点2
#define SHORT_TEST_SENDER 0x5672     // 源短地址
#define LOCAL_ID  0x72               // 源ID
#define LOCAL_NUM 5672               // 源序列号
#define PACKET_TYPE_TIMESYNC   0x72  // 时间同步包类型

// 从节点3
#define SHORT_TEST_SENDER 0x5673     // 源短地址
#define LOCAL_ID  0x73               // 源ID
#define LOCAL_NUM 5673               // 源序列号
#define PACKET_TYPE_TIMESYNC   0x73  // 时间同步包类型

// 从节点4
#define SHORT_TEST_SENDER 0x5674     // 源短地址
#define LOCAL_ID  0x74               // 源ID
#define LOCAL_NUM 5674               // 源序列号
#define PACKET_TYPE_TIMESYNC   0x74  // 时间同步包类型
```

编译并烧录到各个从节点设备。

### 3. 运行系统

1. 先启动主节点
2. 启动所有从节点
3. 在从节点的 UART 终端输入命令进行时间同步

---

## 从节点命令

### UART 命令列表

| 命令 | 说明 | 示例 |
|------|------|------|
| `send` | 发送时间同步请求 | `send` |
| `status` | 显示时间偏移状态 | `status` |
| `change_plus` | 手动增加时间偏移3000μs | `change_plus` |
| `change_minus` | 手动减少时间偏移3000μs | `change_minus` |

### 命令示例

```bash
# 发送时间同步请求
send

# 查看当前时间状态
status

# 模拟时间偏移增加
change+

# 模拟时间偏移减少
change-
```

---

## TPSN 时间同步原理

### 同步流程

1. **T1** - 从节点发送时间同步请求的时刻
2. **T2** - 主节点接收时间同步请求的时刻
3. **T3** - 主节点发送响应的时刻
4. **T4** - 从节点接收响应的时刻

### 时间偏移计算

使用 TPSN 算法计算时间偏移：

```c
// TPSN公式: offset = [(T2 - T1) - (T4 - T3)] / 2
int64_t offset = (forward_delay - reverse_delay) / 2;
```

其中：
- `forward_delay = T2 - T1` - 前向传播延迟
- `reverse_delay = T4 - T3` - 反向传播延迟
- `propagation_delay = (forward_delay + reverse_delay) / 2` - 平均传播延迟

---

## 系统状态指示

### RGB LED 状态

| 状态 | 含义 |
|------|------|
| 每0.5秒闪烁一次 | 正常运行状态 |
| 3秒后恢复闪烁 | 时间同步完成 |

### 日志格式

系统输出以下格式的日志：

```
# 主节点日志
[MASTER: 12345678 us]  # 主节点时间戳

# 从节点日志
[SLAVE: 12345678 us]   # 从节点同步后的时间戳

# 时间同步计算
TPSN时间偏移计算:
T1(发送请求) = 12345678 us
T2(接收请求) = 12345700 us
T3(发送响应) = 12345710 us
T4(接收响应) = 12345732 us
前向延迟 = 22 us
反向延迟 = 22 us
传播延迟 = 22 us
往返时间 = 44 us
计算偏移 = 0 us
```

---

## 技术实现细节

### 高精度时间戳

- 使用 ESP32 GPTimer 实现 1μs 精度的硬件时间戳
- 64位时间戳，支持无上限计时
- 自动处理定时器溢出

### 无线通信

- 基于 IEEE 802.15.4 协议
- 支持单播通信
- 心跳包机制（可选）

### 多线程架构

- 数据处理线程：处理接收到的数据包
- UART 通信线程：处理命令输入
- 主循环：更新 LED 状态和系统状态

---

## 配置参数

### 网络配置

```c
#define PANID 0x4242      // 网络标识符
#define CHANNEL 19        // 无线通信信道
```

### 节点配置

```c
// 主节点
#define SHORT_TEST_SENDER 0x1111     // 源短地址
#define LOCAL_ID  0x11               // 源ID
#define LOCAL_NUM 1111               // 源序列号

// 从节点
#define SHORT_TEST_SENDER 0x5671     // 源短地址
#define LOCAL_ID  0x71               // 源ID
#define LOCAL_NUM 5671               // 源序列号
#define SHORT_TEST_RECEIVER 0x1111   // 目的短地址（主节点）
```

### 时间配置

```c
#define LED_BLINK_INTERVAL_MS 500    // LED闪烁间隔
```

---

## 扩展功能

### 支持的从节点数量

- 理论上支持多个从节点（建议不超过10个）
- 每个从节点需要配置唯一的地址
- 主节点会自动处理来自不同从节点的同步请求

### 时间同步频率

- 默认通过命令触发同步
- 可修改代码实现定时自动同步
- 建议同步频率：每10分钟一次

### 手动时间偏移模拟

- `change+` 命令：增加3000μs时间偏移
- `change-` 命令：减少3000μs时间偏移
- 用于测试时间同步算法的有效性

---

## 故障排除

### 常见问题

#### 1. 时间同步失败

**可能原因**：
- 网络连接问题 → 检查 PAN ID 和信道是否一致
- 主节点未启动 → 确认主节点正常运行
- 距离过远 → 确保节点间距离在通信范围内

**排查步骤**：
```bash
# 检查主节点状态
查看主节点日志，确认是否收到同步请求

# 检查从节点状态
在从节点输入 status 命令查看当前状态
```

#### 2. 时间偏移计算异常

**可能原因**：
- 时间戳获取失败 → 检查硬件定时器初始化
- 网络延迟过大 → 检查节点间距离和环境干扰

**排查步骤**：
```bash
# 查看时间戳数据
send  # 发送同步请求
# 观察日志中的 T1-T4 时间戳是否合理
```

#### 3. UART 命令无响应

**可能原因**：
- 波特率设置错误 → 确认波特率为115200
- UART 连接问题 → 检查串口连接

**排查步骤**：
```bash
# 检查 UART 连接
确认串口线连接正确
确认波特率设置为115200
```

---

## API 接口

### 时间戳相关函数

```c
// 初始化时间戳模块
void timestamp_demo_init(void);

// 获取硬件时间戳（微秒）
int64_t get_hardware_timestamp_us(void);

// 获取系统时间戳（毫秒）
int64_t get_system_timestamp_ms(void);

// 计算时间偏移
int64_t calculate_time_offset(int64_t t1, int64_t t2, int64_t t3, int64_t t4);
```

### 通信相关函数

```c
// 发送时间同步请求
void send_timesync_packet(uint16_t pan_id, uint16_t dst_short, bool ack);

// 发送心跳包
void send_heartbeat_packet(void);
```

### LED 控制函数

```c
// 初始化 RGB LED
void rgb_led_init(void);

// 设置 LED 颜色
void rgb_led_set_color(uint8_t red, uint8_t green, uint8_t blue);

// 更新 LED 状态
void rgb_led_update(void);
```

---

## 性能指标

| 指标 | 值 | 说明 |
|------|------|------|
| 时间精度 | 1μs | 硬件时间戳精度 |
| 同步误差 | <0.05s | 典型环境下的同步误差 |
| 响应时间 | < 100ms | 从发送请求到完成同步的时间 |
| 通信距离 | ≤ 100m | 空旷环境下的最大通信距离 |
| 支持节点数 | ≤ 10个 | 建议的最大从节点数量 |

---

## 应用场景

- 无线传感器网络时间同步
- 分布式系统时间协调
- 实时数据采集与时间戳标记
- 工业自动化系统
- 物联网设备时间同步

---

## 版本历史

- **v1.0.0** - 初始版本
  - 支持 TPSN 时间同步算法
  - 1μs 精度硬件时间戳
  - 多从节点支持
  - UART 命令控制
  - RGB LED 状态指示

---

## 注意事项

1. **地址唯一性**：每个节点必须配置唯一的短地址
2. **网络一致性**：所有节点必须使用相同的 PAN ID 和信道
3. **主节点优先**：必须先启动主节点，再启动从节点
4. **电源稳定**：确保节点供电稳定，避免电压波动影响时间精度
5. **环境因素**：避免在强电磁干扰环境下使用

---

## 扩展建议

- [ ] 实现自动定时同步机制
- [ ] 添加时间同步质量评估
- [ ] 支持动态网络拓扑
- [ ] 实现时间同步精度自适应调整
- [ ] 添加网络延迟补偿算法

---

## 参考资料

- TPSN: Timing-sync Protocol for Sensor Networks
- IEEE 802.15.4 无线通信协议
- ESP32 硬件定时器文档
- RT-Thread 实时操作系统

---

## 联系方式

如有问题或建议，请联系项目维护者。

---