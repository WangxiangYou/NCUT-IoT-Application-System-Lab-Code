# IEEE 802.15.4 定位系统多节点通信实验
本系统基于 IEEE 802.15.4 无线通信协议，实现**锚节点(Anchor)**、**网关节点(Gateway)**、**目标节点(Target)** 三类节点的定位数据交互实验。系统通过采集 RSSI（接收信号强度指示）数据，实现目标节点与锚节点间的双向信号强度采集，并通过网关节点完成数据的串口转发与解析。

### 特点
- ✅ 仅基于 IEEE 802.15.4 MAC 层通信，无路由协议依赖
- ✅ 支持锚节点、网关节点、目标节点三类角色分工
- ✅ 双向 RSSI 数据采集（目标→锚点、锚点→目标）
- ✅ 基于短地址的节点寻址与数据广播
- ✅ 串口数据透传，支持上位机数据解析
- ✅ 模块化节点设计，支持节点类型灵活切换

---

## 系统架构

### 节点角色
| 节点类型 | 数量 | 功能 |
|---------|------|------|
| 网关节点（Gateway_A） | 1 | 接收锚节点广播数据、解析RSSI信息、串口转发数据 |
| 锚节点（Anchor_B/B0/B1） | ≥1 | 接收目标节点数据包、采集RSSI、广播定位数据 |
| 目标节点（Target_B2） | 1 | 发送定位请求包、触发锚节点RSSI采集 |

### 地址分配
| 节点类型 | 短地址 | 标识字符串 | 说明 |
|---------|--------|------------|------|
| Gateway_A | 0x4444 | - | 网关节点，负责数据汇总转发 |
| Anchor_B | 0x5679 | "5679" | 锚节点基础款 |
| Anchor_B0 | 0x5677 | "5677" | 锚节点扩展款1 |
| Anchor_B1 | 0x5680 | "5680" | 锚节点扩展款2 |
| Target_B2 | - | "5679/5677/5680" | 目标节点，与对应锚节点交互 |

---

## 文件结构
```
wsn_05_Location/
├── Location_config.h          # 全局配置（节点类型选择、通用参数）
├── Location_main.c            # 主程序（初始化、主循环、接收回调分发）
├── anchor_node/
│   ├── anchor_node.h          # 锚节点配置与函数声明
│   └── anchor_node.c          # 锚节点核心逻辑（RSSI采集、数据广播）
├── gateway_node/
│   ├── gateway_node.h         # 网关节点配置与函数声明
│   └── gateway_node.c         # 网关节点核心逻辑（数据解析、串口转发）
├── target_node/               # 目标节点代码（示例中未展示，逻辑类似）
│   ├── target_node.h
│   └── target_node.c
└── README.md                  # 本文档
```

---

## 快速开始

### 1. 节点类型配置
修改 `Location_config.h` 文件，**仅启用一个**节点类型宏定义：
```c
// 节点类型选择（只启用一个）
#define NODE_TYPE_ANCHOR_B      // 锚节点B
//#define NODE_TYPE_ANCHOR_B0    // 锚节点B0
//#define NODE_TYPE_ANCHOR_B1    // 锚节点B1
//#define NODE_TYPE_GATEWAY_A    // 网关节点A
//#define NODE_TYPE_TARGET_B2    // 目标节点B2
```

### 2. 编译与烧录
#### 锚节点编译
```bash
# 1. 确认 Location_config.h 中启用对应锚节点宏
# 2. 编译代码
scons --target=mkdeps
# 3. 烧录到锚节点硬件
esptool.py --port COMx write_flash 0x00000 firmware.bin
```

#### 网关节点编译
```bash
# 1. 修改 Location_config.h 启用 NODE_TYPE_GATEWAY_A
# 2. 编译代码
scons --target=mkdeps
# 3. 烧录到网关节点硬件
esptool.py --port COMy write_flash 0x00000 firmware.bin
```

#### 目标节点编译
```bash
# 1. 修改 Location_config.h 启用 NODE_TYPE_TARGET_B2
# 2. 编译代码并烧录到目标节点硬件
```

### 3. 运行实验
1. 启动所有锚节点（至少1个），等待初始化完成
2. 启动网关节点，确认串口设备正常识别
3. 启动目标节点，触发定位数据交互
4. 通过串口工具（如串口助手）查看网关节点转发的数据

---

## 核心功能说明

### 锚节点（Anchor）
#### 核心流程
1. **初始化**：初始化 IEEE 802.15.4 协议栈、设置短地址、开启接收模式
2. **数据接收**：监听目标节点发送的 `TARGET:` 格式数据包，采集双向 RSSI：
   - `local_to_b2`：锚节点→目标节点的 RSSI
   - `b2_to_local`：目标节点→锚节点的 RSSI
3. **数据广播**：按固定间隔（1500ms）广播 `ANCHOR:` 格式数据包，包含节点地址和双向 RSSI

#### 数据格式（广播包）
```
ANCHOR:<锚节点地址>:<目标→锚点RSSI>:<锚点→目标RSSI>
示例：ANCHOR:5679:-75:-80
```

### 网关节点（Gateway）
#### 核心流程
1. **初始化**：初始化 IEEE 802.15.4 协议栈、设置短地址、初始化串口设备
2. **数据接收**：监听锚节点广播的 `ANCHOR:` 格式数据包
3. **数据解析**：提取锚节点地址、双向 RSSI，计算平均 RSSI
4. **串口转发**：将解析后的数据格式化通过串口输出

#### 串口输出格式
```
ANCHOR <4位十六进制地址> <目标→锚点RSSI> <锚点→目标RSSI> <平均RSSI>
示例：ANCHOR 5679 -75 -80 -77
```

### 目标节点（Target）
#### 核心流程（示例逻辑）
1. **初始化**：初始化 IEEE 802.15.4 协议栈、设置短地址
2. **数据发送**：周期性发送 `TARGET:<目标地址>` 格式数据包，触发锚节点RSSI采集
3. **数据接收**：（可选）接收锚节点响应，确认交互完成

---

## 关键配置参数
### 通用配置（Location_config.h）
| 参数名 | 取值 | 说明 |
|--------|------|------|
| PAYLOAD_MAX_LEN | 64 | 最大有效载荷长度（字节） |

### 锚节点配置（anchor_node.h）
| 节点类型 | RADIO_TAG | SHORT_ADDRESS | BROADCAST_INTERVAL |
|---------|-----------|---------------|--------------------|
| ANCHOR_B | "ANCHOR_B" | 0x5679 | 1500ms |
| ANCHOR_B0 | "ANCHOR_B0" | 0x5677 | 1500ms |
| ANCHOR_B1 | "ANCHOR_B1" | 0x5680 | 1500ms |

### 网关节点配置（gateway_node.h）
| 参数名 | 取值 | 说明 |
|--------|------|------|
| RADIO_TAG | "GATEWAY_A" | 日志标识 |
| SHORT_ADDRESS | 0x4444 | 网关节点短地址 |
| UART_DEV_NAME | "uart" | 串口设备名称 |
| MAX_UART_MSG_LEN | 64 | 最大串口消息长度 |

---

## 日志格式
### 锚节点日志
```
I (xxxx) ANCHOR_B: B2→ANCHOR_B RSSI = -75 ANCHOR_B→B2 RSSI = -80  # RSSI采集完成
I (xxxx) ANCHOR_B: Anchor node initialized                       # 初始化完成
```

### 网关节点日志
```
I (xxxx) GATEWAY_A: UART Sent: ANCHOR 5679 -75 -80 -77\r\n       # 串口数据发送
I (xxxx) GATEWAY_A: Gateway node initialized                     # 初始化完成
I (xxxx) GATEWAY_A: Invalid ANCHOR format                        # 数据格式错误
```

---

## 故障排除

### ⚠️ 常见问题
#### 1️⃣ 节点初始化失败
**症状**：日志无 "xxx node initialized" 输出
**可能原因**：
- 未正确启用节点类型宏（Location_config.h）
- IEEE 802.15.4 协议栈初始化失败
- 硬件串口设备未识别（仅网关）

**解决方案**：
- 确认仅启用一个节点类型宏
- 检查硬件射频模块连接（IEEE 802.15.4）
- 确认串口设备名称与硬件匹配（UART_DEV_NAME）

#### 2️⃣ 锚节点未采集到 RSSI
**症状**：锚节点日志无 RSSI 相关输出
**可能原因**：
- 目标节点未发送 `TARGET:` 格式数据包
- 目标节点地址与锚节点配置的 TARGET_ADDRESS_STR 不匹配
- 节点间距离过远，信号未覆盖

**解决方案**：
- 确认目标节点正常运行并发送数据包
- 检查 TARGET_ADDRESS_STR 与目标节点地址一致
- 缩短节点间距离（RSSI 建议 > -90 dBm）

#### 3️⃣ 网关节点未接收到锚节点数据
**症状**：串口无数据输出，网关日志无 ANCHOR 解析记录
**可能原因**：
- 锚节点与网关节点的 IEEE 802.15.4 信道/PAN ID 不一致
- 锚节点未广播数据
- 网关节点接收模式未开启

**解决方案**：
- 确认所有节点使用相同的信道和 PAN ID
- 检查锚节点 BROADCAST_INTERVAL 配置
- 确认代码中调用 `esp_ieee802154_receive()` 开启接收

#### 4️⃣ 串口数据过长/格式错误
**症状**：网关日志输出 "UART message too long"
**可能原因**：
- 解析后的 RSSI 数据拼接后超过 MAX_UART_MSG_LEN
- 锚节点广播的数据包格式错误

**解决方案**：
- 增大 MAX_UART_MSG_LEN 配置（建议不超过 128）
- 检查锚节点 `send_anchor_data()` 函数的数据包拼接逻辑

---

## 扩展功能建议
- [ ] 目标节点动态切换通信的锚节点
- [ ] 增加 RSSI 数据滤波，降低信号波动影响
- [ ] 网关节点添加数据缓存，批量上传上位机
- [ ] 支持多目标节点同时定位
- [ ] 增加节点心跳机制，检测在线状态
- [ ] 串口添加校验位，提高数据传输可靠性

---

## 核心代码解析
### 锚节点 RSSI 采集逻辑
```c
void anchor_node_receive_handler(uint8_t *frame, void *frame_info) {
    esp_ieee802154_frame_info_t *info = (esp_ieee802154_frame_info_t *)frame_info;
    char *payload = (char *)&frame[18];  // 固定偏移提取应用层数据
    char target_header[16];
    
    // 匹配目标节点数据包标识
    snprintf(target_header, sizeof(target_header), "TARGET:%s", TARGET_ADDRESS_STR);
    if (strncmp(payload, target_header, strlen(target_header)) == 0) {
        // 采集锚点→目标的RSSI（当前节点接收目标包的RSSI）
        rssi.local_to_b2 = info->rssi;
        
        // 解析目标→锚点的RSSI（目标包中携带）
        char *rssi_str = strchr(payload + strlen(target_header), ':');
        if (rssi_str) {
            rssi.b2_to_local = atoi(rssi_str + 1);
        }
        
        // 日志输出双向RSSI
        ESP_EARLY_LOGI(RADIO_TAG, "B2→%s RSSI = %d %s→B2 RSSI = %d", 
                       RADIO_TAG, rssi.b2_to_local, RADIO_TAG, rssi.local_to_b2);
    }
    esp_ieee802154_receive_handle_done(frame);
}
```

### 网关节点数据解析与串口转发
```c
static void process_anchor_data(char *payload) {
    // 解析ANCHOR数据包格式：ANCHOR:<地址>:<RSSI1>:<RSSI2>
    char *addr_start = payload + 7;
    char *addr_end = strchr(addr_start, ':');
    char *rssi1_end = strchr(addr_end + 1, ':');
    
    if (!addr_end || !rssi1_end) {
        ESP_EARLY_LOGI(RADIO_TAG, "Invalid ANCHOR format");
        return;
    }
    
    // 临时截断字符串，提取各字段
    *addr_end = *rssi1_end = '\0';
    uint16_t addr = strtoul(addr_start, NULL, 16);  // 解析十六进制地址
    int8_t b_to_b2 = (int8_t)strtol(addr_end + 1, NULL, 10);  // 目标→锚点RSSI
    int8_t b2_to_b = (int8_t)strtol(rssi1_end + 1, NULL, 10); // 锚点→目标RSSI
    int8_t avg_rssi = (b_to_b2 + b2_to_b) / 2;                // 计算平均RSSI
    
    // 格式化串口消息并发送
    char uart_msg[MAX_UART_MSG_LEN];
    snprintf(uart_msg, sizeof(uart_msg), "ANCHOR %04X %d %d %d", addr, b_to_b2, b2_to_b, avg_rssi);
    *addr_end = *rssi1_end = ':';  // 恢复原字符串
    
    uart_send(uart_msg);
}
```

### 节点接收回调分发（主程序）
```c
void esp_ieee802154_receive_done(uint8_t *frame, esp_ieee802154_frame_info_t *frame_info) {
    // 根据节点类型分发到对应处理函数
    #if defined(NODE_TYPE_ANCHOR_B) || defined(NODE_TYPE_ANCHOR_B0) || defined(NODE_TYPE_ANCHOR_B1)
    anchor_node_receive_handler(frame, frame_info);
    #elif defined(NODE_TYPE_GATEWAY_A)
    gateway_node_receive_handler(frame, frame_info);
    #elif defined(NODE_TYPE_TARGET_B2)
    target_node_receive_handler(frame, frame_info);
    #endif
}
```

---

## 版本迭代建议
### v1.0（当前版本）
- 基础功能：锚节点RSSI采集、网关节点数据转发、目标节点触发
- 仅支持单目标节点、固定广播间隔

### v1.1（优化建议）
- ✅ 增加节点自动发现机制
- ✅ 支持动态调整广播间隔
- ✅ 增加 RSSI 数据滤波算法（如滑动平均）
- ✅ 串口添加数据帧头/帧尾，提高解析可靠性

### v1.2（扩展建议）
- ✅ 支持多目标节点同时定位
- ✅ 增加节点状态上报（在线/离线）
- ✅ 上位机可视化界面（显示 RSSI 曲线、节点拓扑）
- ✅ 支持 OTA 固件升级