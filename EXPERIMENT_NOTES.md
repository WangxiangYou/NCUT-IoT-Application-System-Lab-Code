# TDY_C6 工程踩坑与决策记录（历史证据层）

> 平台：ESP32-C6 + RT-Thread 5.2.1，BSP `A__TDY_C6_master`
> **本文件记录“为什么”：按编号保存每个坑的现象 → 根因 → 定位 → 修复 → 通用规律，以及当时的决策时间线。**
> 当前事实（引脚、线程、命令、内存、能力边界）唯一入口是 `kb/INDEX.md`；
> 工作流程与红线唯一入口是 `.workbuddy/skills/rtt-c6-dev-rules/SKILL.md`。
> 本文件**不是当前事实来源**；旧快照按当时日期保留，不追平新数值。
> 最近更新：2026-11-21（组件化重构：接口分族 + 装配清单；实验四 WiFi 实现归档）
> 配套：KB `kb/INDEX.md`；接口总表 `kb/facts/interfaces-map.md`；内存 `kb/facts/memory.md`；msh 手册 `msh_doc/MSH命令手册.md`

---

## 前置：工程结构与编码环境（2026-11-21 现状）

读任何坑之前先看这一节——它回答"这个工程现在长什么样、代码往哪儿放、用什么编"。
**这一节会随架构变化更新；下面的坑正文则按当时原貌保留。**

### 1. 目录结构

```
A__TDY_C6_master/
├── applications/
│   ├── common/
│   │   ├── iface/          ← 唯一对外接口层。应用只 include 这里
│   │   │   ├── dev.h            设备基类型 dev_handle_t + dev_valid()
│   │   │   ├── dev_sensor.h     传感器 ops（sensor_sample_t）
│   │   │   ├── dev_actuator.h   执行器 ops
│   │   │   ├── dev_net.h        网络设备 ops + 配网入口
│   │   │   ├── dev_indicator.h  指示设备 ops
│   │   │   ├── run.h            运行接口总入口
│   │   │   ├── run_log.h run_task.h run_ipc.h run_time.h run_cmd.h
│   │   │   └── svc_mqtt.h       服务接口：MQTT 客户端
│   │   ├── components/     ← 插件实现，一目录一组件（当前 17 个）
│   │   │   ├── sensor_ldr/ sensor_dht11/ sensor_pir/ sensor_chip_temp/
│   │   │   ├── actuator_servo/ actuator_relay/ actuator_fan/ actuator_ir/
│   │   │   ├── indicator_rgb/
│   │   │   ├── net_port/ net_sta/ net_ap/ net_prov/
│   │   │   ├── mqtt_client/
│   │   │   └── run_log/ run_task/ run_ipc/ run_time/
│   │   ├── driver/         ← 被组件包装的驱动（lab 2/3 也直接用，故不搬进组件）
│   │   ├── thread/         ← 实验三专属骨架 exp3_*（lab 5 不链接）
│   │   └── config/         ← exp3_cfg.h / wifi_cfg.h
│   ├── IoT_wsn_01..06/     ← 各实验入口 + components.list
│   ├── Elementary_Experiments/  ← 官方例程，不在重构范围
│   └── _archive_20261121/  ← 重构前的 WiFi 实现，**不参与任何构建**
├── drivers/  libraries/  components/   ← BSP 与内核，禁止修改
├── kb/                     ← 当前事实（入口 INDEX.md）
├── msh_doc/                ← msh 命令手册（自动生成 AUTO 区块）
└── EXPERIMENT_NOTES.md     ← 本文件：历史证据
```

### 2. 固件怎么被装配出来

一个固件 = 一个 `uses_app_xxx=1` 开关 + 该实验目录下的 `components.list`。

```
applications/IoT_wsn_05/components.list
    net_port
    net_sta
    mqtt_client
    ...
        ↓  SConscript 里 _assemble_components() 读取
        ↓  为每个组件定义 PKG_<NAME>，执行组件自带 SConscript
        ↓  DefineGroup 把目标并入构建
    唯一那份固件
```

**清单里没有的组件，固件里就没有它的代码、符号和 msh 命令**——不是"被禁用"，是不存在。
硬规则：`net_sta` 与 `net_ap` 互斥（本 BSP 单模式无 APSTA），同时出现直接终止构建。

### 3. 编码环境

| 项 | 值 |
|---|---|
| 唯一构建环境 | WSL 发行版 `Ubuntu-RTT-C6`，工程路径 `/home/rtt/rt-thread-5.2.1/bsp/A__TDY_C6_master` |
| Windows 侧路径 | `Z:` 盘即上述路径的映射；**不要**在 Windows 侧编译 |
| 构建命令 | `scons -j8` |
| 工具链 | `/home/rtt/riscv32-esp-elf/bin`（gcc 11.2.0，rv32imc） |
| 配置 | `rtconfig.h` 手改；**禁止** `scons --menuconfig`（会覆盖手改内容） |
| 校验脚本 | `kb/tools/check_kb.py`（文档一致性）、`kb/tools/probe_a.py`（静态回归）、`msh_doc/gen_msh_doc.py` |
| 已知环境坑 | Windows 侧写/建目录到 Z: 可能被拒 → 走 WSL；`wsl bash -lc '...'` 里的 `$变量` 会在到达 WSL 前被展开为空 → 改用脚本文件 |

### 4. 三份文档的职责（不要混写）

| 文档 | 只写 | 绝不写 |
|---|---|---|
| `.workbuddy/skills/rtt-c6-dev-rules/SKILL.md` | 流程、提问规则、红线、验证清单 | 当前数值、引脚、坑全文 |
| `kb/` | 当前事实：引脚/线程/接口/内存/能力/决策 | 操作流程、排查长文 |
| `EXPERIMENT_NOTES.md`（本文件） | 坑的现象→根因→修复全文、历史时间线 | 不再自称"当前事实唯一来源" |

---

## 更正索引（旧结论 → 现行结论）

本文件按时间保留当时的判断，下列条目后来被更正或收紧。**引用旧坑前先看这里**，
坑正文保留原貌、以本表为准；新增更正请同时在此登记。

| 原结论 / 位置 | 更正为 | 依据 |
|---|---|---|
| 坑 17：数据区 232 字节 | **数据区 230 字节**（整帧 236 = 头 4 + 数据 230 + 尾 2）；总长 236 本就正确 | 码表数组实测 236 元素，`ac_codes.h` / `drv_irtrans.h`，2026-11-17 |
| 坑 34：“邮箱排队不丢事件” | **仅未 overflow 时不丢**；队列满会 `rt_mb_send` 返回 `-RT_EFULL` 丢事件，须配丢计数 | 坑 49 `s_mb_drop_cnt` |
| 坑 53/54：“跑满 5 次没溢出 / 连跑未崩” | 改为**证据强度陈述**：仅限该场景未越界，不构成长期安全保证 | 样本有限、未覆盖极端场景 |
| 全网明文热点凭证 | 本文档脱敏，凭证只存 `wifi_cfg.h` | 2026-11-17 |
| 坑 54：mesh 省内存估计 226 KB | 更正为 gc 后仅约 68 B（`mesh_parent.o`），旧值误计 Discarded 节 | `capabilities.md` / 坑 54 |
| 命令名 `wifi_cmd`（旧快照） | 实际为 `wmode`（`MSH_CMD_EXPORT` 第一参数） | msh 手册 |
| 坑 53：“DRAM 只剩 112 B，扩栈会溢出 → 无法扩栈”“改栈大小就改 bss” | **扩线程栈不占静态 DRAM**：`rt_thread_create()` 在运行时从 `.heap` 分配；2026-11-18 把 `EXP4_WIFI_STACK` 2048→3072，`dram0_0_seg` 变化 **0 B**（整轮 -256 B 全部来自 `s_dhcpd_tx_stack` 1536→1280） | 实测编译输出；`wifi_mgr.c:163` |

---

## 零、历史铁律索引（规范以 `SKILL.md` 为准）

> 下面五条是用户反复强调过的原始要求，**现行版在 `SKILL.md` §5**。
> 此处只保留历史索引，不更新措辞，以便追溯规则演进。

1. 可以参考作者接口，但必须使用官方接口；先查官方能不能做，再看 BSP 参考实现。
2. 有任何不确定、找不到接口、方案分叉，立即终止工作向用户提问，不许猜测绕行。
3. 写代码前必须与用户商量并主动提问，直到确认且把握充分（一般 ≥95%，架构/多线程 100%）。
4. 不修改官方文件：`drivers/`、`components/`、`libraries/`；改 `rtconfig.h` 后绝不跑 `scons --menuconfig`。
5. 交付后必须验证：`-fsyntax-only` → `scons -j8`（0 warning / 0 error）→ 读回文件 → 核对内存段。

---

## 一、编码习惯（细则）

- **解耦**：一个外设一个模块（独立 `.c/.h`），互不 include、不共享全局状态；
  配置用宏集中在头文件，多数用 `#ifndef` 包住允许外部覆盖；对外只暴露少量 API；
  头文件**不含任何 ESP-IDF / HAL / LL 头**，底层破例只留在 `.c` 内。
- **中文注释说明"为什么"**，不只写"做什么"。
- **注释里禁止出现嵌套的 `/* ... */`** —— C 注释不嵌套，会提前闭合导致中文变代码、编译报乱码。
- **驱动统一放 `applications/common/`**，接口总表 `common/wsn_drivers.h`；
  新实验只 `#include "wsn_drivers.h"`，并在 SConscript 分支的 `CPPPATH` 加 `cwd + '/common'`、
  把需要的 `.c` 写进 `src`。不要在实验目录里再复制一份驱动。
- 一个固件只能有一个 `main`；`applications/SConscript` 的 `using_app_xxx` **一次只能开一个**
  （`src` 是 `=` 覆盖赋值，开多个会被最后一个覆盖，且多个 main 链接冲突）。

---

## 二、本次新增踩坑（实验三重构 + 红外测试台，重点）

### A. 接口选型：反面教材，务必引以为戒

1. **重复造轮子 / 把作者实现当凭据（本次最严重）**
   要发红外码时，我发现 ESP-IDF 的 UART driver 不可用，没有先系统查官方 serial 框架，
   而是照抄 `drivers/drv_uart.c` 的 `uart_hal_write_txfifo()` 自己建 HAL 上下文、自己配 UART1、
   自己轮询 FIFO。结果绕开了现成的 RT-Thread 官方 `rt_device_*` 框架。
   **正确做法**：先查 `components/drivers/serial/dev_serial.c` 与 `dev_serial.h`，
   确认官方接口能承载，再用 `rt_device_find/open/control/write` 实现。
2. **"头文件声明在、elf 里有符号" ≠ 这条 API 可用**
   本 BSP 的 `libraries/driver/uart/uart.c` 里 **`uart_driver_install()` 整个函数体被注释掉了**
   （末尾连 `return` 都没有），`uart_write_bytes()` 首行检查 `p_uart_obj[uart_num] != NULL`，
   而该对象只有被注释掉的 install 才会分配 → **永远 NULL，调用必返回 -1**。
   `uart_wait_tx_done` 同样被注释。选接口前必须**看 `.c` 实现有没有被裁剪**。
3. **`strings` 里出现设备名 ≠ 设备已注册**
   驱动源码里的 `rt_device_find("uart1")` 字符串常量本身就会进 elf。
   硬证据只有运行时 **`list device`**（FinSH 自带，`components/finsh/cmd.c:862`）。
4. 芯片/官方资料里的"SOC_xxx_SUPPORTED=y"是**能力位**，不是功能启用开关；
   真正启用要看 `CONFIG_BT_ENABLED` / `RT_USING_UART1` 这类宏。
   本 BSP 无任何 BLE/NimBLE/Bluedroid/controller/GAP-GATT 组件，**芯片自带蓝牙用不了**。
   `README_ZH.md` 连写三遍"仅支持 UART 和 GPIO"是**最初版本的过时自述**，
   工程实际有 WiFi/ADC/PWM/SPI/RMT/片内温度，不能拿它描述现状。

### B. RT-Thread 官方 serial 框架（V1）必知的坑

5. **`RT_DEVICE_CTRL_CONFIG` 的 `-RT_EBUSY`**
   `dev_serial.c:1093`：`if (pconfig->bufsz != serial->config.bufsz && ref_count) return -RT_EBUSY;`
   设备已被打开时，传进去的 `bufsz` 与当前不同 → 官方框架**直接返回**，
   连 `serial->ops->configure` 都不调用，波特率也设不上。
   BSP 给 UART1 的初始 `bufsz=256`（`drv_uart.c` 的 `default_uart_config[1]`），
   而 `RT_SERIAL_CONFIG_DEFAULT` 的 `bufsz = RT_SERIAL_RB_BUFSZ = 64`。
   **解法**：`serial = rt_container_of(dev, struct rt_serial_device, parent);`
   `cfg = serial->config;` 继承当前配置，只改 `baud_rate/data_bits/stop_bits/parity`，不要改 `bufsz`。
6. **`RT_DEVICE_FLAG_STREAM` 会破坏二进制帧**
   `dev_serial.c:378`：以 STREAM 打开时，`rt_serial_write` 会把数据里的 `0x0A` 改写成 `0x0D 0x0A`。
   发 236 字节红外码这类二进制数据，必须用 `RT_DEVICE_FLAG_RDWR | RT_DEVICE_FLAG_INT_RX` 打开，
   **绝不带 STREAM**。BSP 预打开非控制台 UART 用的正是这个组合（`drv_uart.c:915`）。
7. **`RT_DEVICE_FLAG_ACTIVATED` 在 `dev->flag` 上，不在 `open_flag` 里**
   （BSP `drv_uart.c:352` 注释明确写了）。判断设备是否已打开要用 `dev->ref_count == 0`，
   不要写 `if (!(dev->open_flag & RT_DEVICE_FLAG_ACTIVATED))` —— 恒真，会重复 open。
8. **官方 `rt_serial_control` 调用 `ops->configure` 时忽略返回值**（`dev_serial.c:1103`），
   所以 `rt_device_control` 返回 OK 不等于底层配置一定成功；
   BSP 配置失败会打印 `[UART_CONFIGURE] ERROR: uart_param_config failed`，要看日志确认。
9. **启用第二路串口**（`rtconfig.h` 手加，勿跑 menuconfig）：
   ```c
   #define RT_USING_UART1
   #define UART1_BRIDGE_ENABLE   0   /* 关掉 BSP 的 uart1_sh 命令桥, 否则会往串口写 "msh >" 污染数据 */
   #define RT_BSP_UART1_TX_PIN   18
   #define RT_BSP_UART1_RX_PIN   19
   ```
   设备名由 `drv_uart.c:856` 的 `rt_hw_serial_register` 生成 `"uart1"`；
   `INIT_DEVICE_EXPORT(rt_hw_uart_init)` 在 `rt_components_init()` 里跑，**早于 main()**。
   启用后 DRAM 占用 98.09%（443488/452112），余量很小，加线程/缓冲要留意。
   注册有 4 个 `continue` 会跳过：`uart_param_config` / `uart_set_pin` / `uart_intr_config` /
   `esp_intr_alloc` 任一失败；完整启动日志里的 `ESP_LOGE` 能点名是哪一步。
10. **UART1 引脚**：`drv_uart.h` 默认 5/8，可在 `rtconfig.h` 覆盖。
    ESP32-C6 的 **GPIO18/19 是 SDIO_CMD/SDIO_CLK**，20~22 是 SDIO_DATA，
    GPIO16/17 是 UART0；**GPIO6/7 是 SPI 的 CLK/MOSI**（`BSP_USING_SPI2` +
    `INIT_BOARD_EXPORT(rt_hw_spi_init)` 会自动占用），网上"UART1 一般设 6/7"的说法
    不能直接搬到本工程。`uart_set_pin` 用 `GPIO_IS_VALID_OUTPUT_GPIO` 校验，
    C6 的 `SOC_GPIO_PIN_COUNT=31`，18/19 合法。

### C. C 语言 / 构建 / 工具

11. **注释嵌套**：见第一节。本次在 `drv_irtrans.c` 函数头注释里写了
    `return -RT_EBUSY;  /* 设备已打开... */`，`*/` 提前闭合整个注释块，
    下一行中文变成代码，gcc 报 `expected '=' ... before '\U00007ed9'`。改成圆括号解决。
12. **HAL 原型要求 stdint 的 `uint32_t*`**，`uart_hal_write_txfifo` 第 4 参数传
    `rt_uint32_t*` 会报 incompatible-pointer warning；用 `uint32_t`。
13. **诊断顺序**：先看 `list device` 确认设备在不在 → 再看完整启动日志的 `ESP_LOGE`
    → 再在 `init()` 里给每个失败分支打**不同的错误码/日志**（三个分支都返回同一个
    `-RT_ERROR` 是设计缺陷，会浪费整轮排查时间）。
14. `gcc -E` 预处理 `drivers/drv_uart.c` 可以硬证据确认 `RT_USING_UART1` 是否生效
    （`UART_PORT_MAX` 展开为 2、`default_uart_config[1].tx_pin`）；
    用 `build/compile_commands.json` 取真实编译参数最省事。
15. **Windows 侧 Python 写 Z: 盘可能被拒**（`PermissionError`）：先在 `C:\rtt_tmp`
    生成文件，再用 WSL `cp /mnt/c/rtt_tmp/xxx <目标>`；`cp` 过来是 755，记得 `chmod 644`。
    移动/删除工程文件用 WSL 侧 `mv`/`rm` 更可靠。
16. `wsl -e bash -lc "..."` 里 PATH 含 Windows 路径带括号会报语法错；
    用工具链**绝对路径**调用（如 `/home/rtt/riscv32-esp-elf/bin/riscv32-esp-elf-nm`），
    或把脚本写成文件再执行。

### D. IR05T / YS-IR05F 红外模块与码表

17. **模块数据帧**：学习回传 **236 字节** = `FD FD 30 03`（帧头 4）+ **230 数据** + `DF DF`（帧尾 2）；
    （注：旧版本把数据区写作 232，但 4+232+2=238 与实际不符。实测 16 个码表数组均为 236 元素、
    `AC_CODE_LEN`=236、`IRTRANS_FRAME_LEN`=236，故数据区是 **230**。2026-11-17 据源码更正。）
    通用发射就是把这 236 字节**原样发回**，模块回 `F1`。
    厂家协议短指令以**单个 `DF`** 结尾、数据帧以 **`DF DF`** 结尾，别混。
    进学习 `FD FD F1 F2 DF`；通道学习 `FD FD FA 00~04 DF`→`FA`、
    通道发射 `FD FD F8 01~05 DF`→`F8`（资料里两套编号不一致，需实测）。
18. **通道 vs 直接发射**：通道只有 5 个且码存在模块 Flash（换模块要重录）；
    直接发射把码表放 MCU flash，可复现、不受 5 帧限制，本项目**采用直接发射**。
    两种方式物理链路相同（MCU→UART1→模块自带发射管），**都不涉及 RMT / 外接发射管**。
19. **空调码是整帧绝对状态，不是增量指令**："升温一度"帧实际是"设成某温度"的完整状态，
    连发两次不会升 2 度；红外单向无回传，MCU 也不知道空调当前设定值。
20. 已录 15 帧格力码（`01_blink_LED/ac_codes.h`，由桌面 `编码.txt` 生成）：
    开(26℃制冷)/关/升温/降温/开扫风/关扫风/定时4h/低中高风速/风向上下中/除湿25℃/通风27℃。
    两批录码同名动作内容会不同，**以最新一批为准，别混用**。
21. 规格书图纸线序（红+/黑-/黄 FG/蓝 PWM）与 wiki FAQ（蓝 Tach/黄 PWM）**相反**，
    且 wiki 自承"不同批次颜色可能不同，以实物为准"。

### E. 风扇 / DHT11 / 片内温度 / LEDC

22. **风扇规格书 K-2103-003**：频率 12~50kHz 首选 **25kHz**；高信号 3.3~5V
    （故 C6 的 3.3V GPIO 可直驱）、低 ≤0.2V；**停转后需 >10% 占空比才能起转**
    （代码取 12%）；**控制线断开时风扇全速旋转**（上电到 `fan_init()` 之前就是全速）；
    转速与占空比非线性（100%→7500、50%→3700、25%→1800 RPM）。
23. **同一 LEDC 定时器的所有通道共享频率**：BSP `"pwm"`=TIMER_0/GPIO22、
    `"servo"`=TIMER_1(50Hz)、`"fan"`=TIMER_2(25kHz)，三者绝不混用。
    25kHz 不能用 13bit（25k×8192≈205MHz > 80MHz 时钟），改用 10bit。
24. **DHT11**：本板 `rt_hw_us_delay()` 是 weak 空实现、`ets_delay_us(1)` 量子约 190us、
    无 cycle CSR；已验证解法是 100ms 忙等窗口校准 `loops_per_us` + 多窗口采集 +
    帧头帧尾补位枚举 + 严格校验和选帧。`dht11_read()` 失败重试最坏约 **3 秒**，
    必须放低优先级线程。DHT11 规格要求两次采样间隔 ≥1s。
25. **片内温度传感器测的是结温不是环境温度**（精度约 ±1℃ 档，
    自身发热比环境高 2~5℃）。C6 量程档位表：`-10~80℃/±1`（本项目用）、
    `20~100/±2`、`50~125/±3`；读数超量程官方驱动直接返回 `ESP_FAIL`。
    C6 Datasheet 推荐环境温度 `TA=-40~105℃`。

---

### F. 官方文档查阅（写任何接口前必做）

  31. **凭记忆写接口是最高频的错误来源**，而这类错误编译期完全看不出来。
      实证：`rt_mq_recv` 曾写成 `while (rt_mq_recv(...) == RT_EOK)`，
      导致每条消息被取出即丢弃、DHT11/光敏读数永远为 0、业务状态机一次都没执行。
      官方文档写得很明确：
      ```
      rt_ssize_t rt_mq_recv(rt_mq_t mq, void *buffer, rt_size_t size, rt_int32_t timeout);
      返回值： > 0           成功收到的消息长度
              -RT_ETIMEOUT  超时
              其他错误码    失败
      ```
      查一次文档就不会有这个问题。**结论：写 `rt_*` 调用前先查文档，重点看返回值语义。**

      **抓取方法（关键）**：文档站是 docsify 单页应用，浏览器地址
      `https://www.rt-thread.org/document/site/#/rt-thread-version/rt-thread-standard/<路径>`
      直接抓只会得到 `Loading ...`。正确做法是去掉 `#/`、末尾补 `.md`：
      ```
      https://www.rt-thread.org/document/site/rt-thread-version/rt-thread-standard/<路径>.md
      ```
      完整目录（路径猜错时先抓这个）：
      ```
      https://www.rt-thread.org/document/site/rt-thread-version/rt-thread-standard/_sidebar.md
      ```

      **常用路径**：

      | 主题 | md 路径 |
      |---|---|
      | 线程管理 | `programming-manual/thread/thread.md` |
      | 线程间同步（信号量/互斥量/事件集） | `programming-manual/ipc1/ipc1.md` |
      | 线程间通信（邮箱/消息队列） | `programming-manual/ipc2/ipc2.md` |
      | 设备框架（`rt_device_*`） | `programming-manual/device/device.md` |

      文档给语义、本地 `include/rtthread.h` + `src/ipc.c` 给实际签名，两者不一致时以本地头文件为准。

  32. **蓝牙/BLE 在本工程不可用，不要再重复调研**。芯片硬件支持 BLE 5.0，但没有协议栈软件：

      | 层 | 状态 | 证据 |
      |---|---|---|
      | 芯片能力 | 有 | `soc_caps.h`: `SOC_BT_SUPPORTED` / `SOC_BLE_50_SUPPORTED` |
      | 基带 PHY | 有 | `libraries/esp_phy/lib/esp32c6/libbtbb.a`（符号 `bt_agc_*`、`bbmac_*`）、`libbttestmode.a` |
      | Controller | **无** | 无 `libbt.a` / `libbtdm_app.a` |
      | Host 协议栈 | **无** | 无 nimble / bluedroid 目录；`.config` 里 `# CONFIG_PKG_USING_NIMBLE is not set` |
      | 应用 API | **无** | 全仓无 `esp_bt.h` / `esp_gap_ble_api.h` / `esp_gatts_api.h` |
      | 功能开关 | **无** | `sdkconfig` 无 `CONFIG_BT_ENABLED`；BSP `Kconfig` 无 BT 选项 |

      **易误判**：`sdkconfig` 里 `SOC_*` 前缀是芯片能力位，不是功能启用开关。
      `components/` 里唯一蓝牙代码是 `usbh_bluetooth.c`（USB Host HCI H4，需外接 USB dongle
      且启用 `CONFIG_USBHOST_BLUETOOTH_HCI_H4`），本工程未启用，也不是板载 BLE。
      可行替代：串口蓝牙透传模块（HC-08 / JDY-23）当普通 UART 外设用。
      移植 NimBLE 需引入 controller 二进制并改 `components/`/`libraries/`，违反铁律 4。

### G. 实验四 / WiFi 设计踩坑（2026-11-12 环境检查 + 四轮设计讨论）

  33. **`MSH_CMD_EXPORT(func, desc)` 的第一个参数就是命令名**，不是说明文字、也不是能随便起的别名；
      要指定别名必须用 `MSH_CMD_EXPORT_ALIAS(func, alias, desc)`。
      本工程撞了一次：官方 `dev_wlan_cmd.c:824` 导出的是 **`wifi`**，
      而实验四 `wifi_app.c:307` 的 `MSH_CMD_EXPORT(wifi_cmd, ...)` 实际命令名是 **`wifi_cmd`**，
      偏偏 usage 文案写 `usage: wifi <ap|sta|...>` —— 敲 `wifi ap` 会进官方命令、切不了模式。
      **定稿改名为 `wmode`，官方 `wifi` 留作原生调试**。
      通用做法：定义命令后用 `nm rtthread.elf | grep __fsym_<名字>` 或 msh `help` 核对真实命令名，
      **不要信代码里的 usage 字符串**。

  34. **`rt_wlan` 事件回调既不是硬 ISR，也不是我们创建的用户线程**，不能在里面调含互斥量的打印宏。
      调用链：`ESP-IDF wifi_event_task → wifi_event_handler [drv_wifi.c:72] →
      rt_wlan_dev_indicate_event_handle [dev_wlan.c:411] → on_* 回调 [wifi_drv.c:139]`。
      `dev_wlan.c:428` 只在**拷贝 handler 表**时短暂关中断，回调本身在开中断后执行，
      所以它跑在 ESP-IDF 系统任务上下文。`EXP3_PRINT` 内含 `rt_mutex_take(FOREVER)`，
      让系统任务去等应用锁会拖慢 WiFi 事件处理并带来优先级反转。
      **正确姿势：回调只 `rt_mb_send()`（非阻塞、ISR 也安全），由用户线程取出后打印并执行动作**——
      与实验二 `hcsr501_isr → rt_sem_release → pir_evt` 完全同构。
      另有四条收益：打印串行（`rt_kprintf` 无内部锁）、实时性不降反升（投递+高优先级唤醒
      只一次调度，而 `rt_kprintf` 一行约 5ms）、可统计时延、避免同一事件重复打印。
      **注意边界**：邮箱是**有界队列**，正常负载下按序投递不丢事件，但队列满时
      `rt_mb_send()` 会返回 `-RT_EFULL` 并丢事件——本项目后来确实遇到（见坑 43 的
      “邮箱满丢命令”与 `s_mb_drop_cnt` 计数（坑 49））。所以“不丢”只在**未 overflow** 时成立，
      不是无条件保证；关键事件须配丢计数或溢出处理，不能假设邮箱无限。

  35. **官方文件里的裸打印改不掉，只能保证"应用层日志"串行**。
      `drivers/drv_wifi.c:76` 等处已有 `rt_kprintf("[AP-EVT] ...")`，按铁律 4 不能改，
      所以它与用户线程的日志交错无法 100% 消除。写报告要如实标注这个残留，
      不要声称"所有打印已统一串行"。

  36. **BSP WiFi 是单模式二选一，无 APSTA；三份固件也不等于三套代码**。
      `drv_wlan_mode()` (`drv_wifi.c:292`) 只有 `wifi_init_sta()` / `wifi_init_softap()` 两个分支，
      底层 `esp_wifi_set_mode(WIFI_MODE_STA)` 或 `(WIFI_MODE_AP)`。
      框架虽注册 `wlan0`/`wlan1` 两个设备，**射频同一时刻只能一种模式**——
      所以三种模式只能做成一条线程的状态切换（`mode_stop → mdelay(500) → mode_start`），
      不能做成三条并发线程。
      另外三个 `app_{ap,sta,next}_main.c` 内容几乎相同，都只调 `wifi_app_run(WIFI_MODE_XXX)`，
      共用 `_wsn04_common`；**三份固件的差别仅是上电默认模式**。
      既然 `wifi ap|sta|next` 运行时切换已可用，一份固件就够（本次定稿即一份）。

  37. **一个固件只能有一个 `main()`；复用别的实验骨架必须先剥离 main**。
      实验三 `exp3_main.c:422` 有 `int main(void)`，实验四 `app_*_main.c` 也各有 main，
      直接把 `exp3_main.c` 加进实验四 `src` 会重复定义。
      解法（本次定稿）：抽 `applications/common/exp3_core.c/.h`（不含 main），
      把 5 个线程函数、6 个 IPC 对象、`ipc_init()`、`drivers_init()`、`CREATE_THREAD`
      **原样搬过去**，原 `exp3_main.c` 瘦身为 `int main(void){ return exp3_core_start(); }`；
      `exp3_cfg.h` / `exp3_biz.c` / `exp3_cmd.c` 保持原位不动（它们本就无 main，靠 extern 访问全局对象）。
      **核心逻辑一行不改**，但抽取后必须回归编译实验三确认行为一致。
      **禁止复制一份改函数名**——会形成两份不同步的代码。

  38. **同种 IPC 的两个消费者必须用两个独立对象实例**。
      邮箱"取走即消费"、事件集 `CLEAR` 会清位，两个线程阻塞在同一个对象上会互相抢消息。
      所以 `ctrl` 的 `s_mb`（实验三命令）与 `wifi_mgr` 的 `s_wifi_mb`（WiFi 事件）必须分开。
      这是"一个消费者一个阻塞点"的推论，**新增的是实例不是 IPC 种类**。

  39. **官方 `rt_wlan_dev_send_raw_frame()` 在本 BSP 不可用，帧级 TX 是必要破例**。
      `dev_wlan.c:706` 要求 `device->ops->wlan_send_raw_frame` 非空，缺失时
      `return -RT_ERROR`（`:717`）；而 BSP `drv_wifi.c` 的 22 项 ops 里**没有这一项**（grep 计数 0），
      只有 `.wlan_send`（内部同样是 `esp_wifi_internal_tx()`）。
      因此 `ap_dhcpd.c` / `net_httpd.c` / `wifi_next_main.c` 直调 ESP-IDF 私有
      `esp_wifi_internal_tx()` 是**被适配层逼出来的必要破例**（手册也明确要求无 lwIP 帧级实现）。
      不要为了"接口纯净"去补 `drivers/` 的 ops——那违反铁律 4。
      RX 侧用的是官方 `rt_wlan_dev_report_data()`，没问题。

  40. **`rtconfig.h` 里被注释的 4 组 WiFi 宏是刻意裁剪，不是"忘了开"**。
      `RT_WLAN_AUTO_CONNECT_ENABLE` / `RT_WLAN_WORK_THREAD_ENABLE` 会让 `dev_wlan_mgnt.c`
      引用 `rt_work_submit`，但 `RT_USING_SYSTEM_WORKQUEUE` 未开 → 链接失败；
      `RT_WLAN_PROT_LWIP_ENABLE` / `RT_USING_LWIP` 因 lwIP 配置不完整 → `ipaddr_ntoa` 等链接失败。
      `rtconfig.h:166/176/181` 的注释已写明原因，手册【实验目的 4】也要求"无 lwIP，
      帧级自行实现 DHCP/ARP/HTTP"。代价：无 socket、无框架自动重连（重试由应用层做）。
      **两个易误判**：`libraries/SConscript` 里的 `esp_netif/lwip/*` 是 ESP-IDF 适配层，
      不等于 RT-Thread 协议栈启用；`sdkconfig` 的 `SOC_*` 是芯片能力位，
      不是功能开关（与坑 32 同理）。

  41. **手册路径与开关不一致，且正文与编程练习要分清**。
      手册实验四步骤 1 说进 `applications/IoT_wsn_04`，步骤 4 却让把
      `using_app_WSN06_WiFi_AP` 置 1 —— 而该开关指向
      `Elementary_Experiments/wsn_06_WiFi`（另一套基础例程）。**按字面操作会编出另一套代码**。
      另外实验四正文在 P16–P19，P19–P20 另有独立的
      【编程练习 —— WiFi 通信扩展实验】（断线重连 / RGB 指示 / NVS 持久化 / RSSI），
      用户已明确本次**排除编程练习**。接任务时先确认范围。

  42. **`http://10.10.0.1/` 不是网站，网页渲染在手机浏览器里**。
      设备开热点 = 自建局域网，`ap_dhcpd.c` 给手机分 `10.10.0.100+` 并告知网关
      `10.10.0.1`（设备自己）；`10.x` 是 RFC1918 私有段，公网不转发，
      所以**换别的 WiFi 打不开、断网也能显示**是同一个原因。
      设备只有一个 `net_httpd.c:179` 的 `s_page_form[]` 字符串常量（约 300 B），
      `GET /` 时回 `HTTP/1.1 200 OK` + 这段文本；**解析 HTML、画表单、处理提交全是浏览器干的**，
      设备代码里 grep 不到 `<script>` / `<link>` / CSS / 外链 / 模板引擎。
      提交后由 `net_httpd.c:225` 的 `url_decode()` 解析。
      这也是"没有手机 App 角色"的正解：**网页+浏览器就是 app 角色的替代**。

  43. **WSL 编译验证的两个工具坑（2026-11-12 复现）**。
      ① `export PATH=/home/rtt/riscv32-esp-elf/bin:$PATH` 会因宿主 PATH 含
      `Program Files (x86)` 的括号导致 `bash: syntax error near unexpected token '('`。
      **解法**：Python 脚本里把编译器换成绝对路径，并用
      `subprocess.run(..., env={'PATH': '/home/rtt/riscv32-esp-elf/bin:/usr/bin:/bin'})`。
      ② 从 `compile_commands.json` 取样例命令做 `-fsyntax-only` 时，
      命令里**残留了样例自身的源文件路径**，必须 `cmd.replace(sample['file'], ' ')`，
      否则每次都在编 `blink_main.c`、报 `wsn_drivers.h: No such file or directory` 假失败。
      ③ `-Wl,--gc-sections` 会让 `nm` 查不到当前固件未引用的符号（如 `rt_wlan_scan_sync`），
      **源码里有定义就不算接口缺失**（片内温度驱动那次已踩过，此处通用化）。

  44. **排线程优先级前先查系统已占的档位**（`rtconfig.h`）：
      `RT_MAIN_THREAD_PRIORITY=10`、`FINSH_THREAD_PRIORITY=20`、
      `RT_THREAD_PRIORITY_MAX=32`（0 最高、31 留给 idle）、`RT_TICK_PER_SECOND=1000`。
      本次新增的 `wifi_mgr` 定 **prio 14**：低于 main、高于 tshell 与所有慢采样线程，
      远高于 `display`(25)，保证 WiFi 日志先出；又不抢 `pir_evt`(8) 的硬实时路径。

  45. **静态内核对象只能 `rt_*_init` 一次，重复 init 直接断言崩溃**
      （2026-11-13 `wmode next` 崩溃的根因）：
      现象：`wmode next` → `[AP-EVT] AP STARTED` 之后立刻
      `(obj != object) assertion failed at function:rt_object_init, line number:383`。
      原因：`ap_dhcpd_init()` 每次都无条件 `rt_thread_init(&s_dhcpd_tx_thread, ...)`，
      而 `s_dhcpd_tx_thread` 是 `static struct rt_thread`。上电默认 AP 已经 init 过一次，
      `wmode next` 的 `mode_start(NEXT)` 又调一次 → `rt_object_init()` 在 `object_list`
      里发现同一指针 → `RT_ASSERT(obj != object)`（`src/object.c:383`，
      本工程 `rtconfig.h:84` 开了 `RT_DEBUGING_ASSERT`）。
      **触发面**：`wmode ap` ↔ `wmode next` 任意方向切换必崩；`wmode sta` 不崩（不调该函数）。
      **别当成断言太严**：关掉断言后第二次 `rt_thread_startup()` 会把运行中的线程重新入队、
      重置栈指针，变成更难查的内存破坏。
      **解法**：加 `static rt_bool_t s_tx_inited`，线程只建一次，后续只刷新 MAC/租约表
      （`dhcp_tx` 是 `mdelay(5)` 常驻轮询线程，与 AP 状态无关，常驻无副作用）。
      通用规律：**凡是"进模式就调一次"的 init 函数，里面不能有静态对象的 `rt_*_init`**，
      要么幂等化，要么在 `mode_stop` 里 `detach/delete` 并确认线程已退出。

  46. **ESP32-C6 没有 5 GHz，任何软件配置都切不过去**（2026-11-13 查证，勿重复调研）：
      原 STA 目标是电脑热点，只开了 5 G，现象是“热点明明开着、板子扫不到/连不上”。
      证据链：官方规格 C6 = 2.4 G Wi-Fi 6 + BLE5 + 802.15.4；
      `libraries/soc/esp32c6/include/soc/soc_caps.h` 只有 `SOC_WIFI_SUPPORTED`、
      `SOC_WIFI_HE_SUPPORT`，**没有任何 5G / band 能力位**；
      `wifi_cfg.h` 的 `WIFI_AP_CHANNEL 1~13` 就是 2.4 G 的 13 个信道；
      `esp_wifi_set_channel()` 只收信道号，C6 的 esp_wifi 里没有 `WIFI_BAND` 这类枚举。
      **ESP32 家族**：ESP32/S2/S3/C3/C6/H2 全 2.4 G only，**只有 ESP32-C5 是双频**，
      ESP32-P4 无 Wi-Fi。要真 5 G 只能换 C5，BSP/`soc_caps`/`drv_wifi.c` 全要重做。
      排查口诀：**"能搜到热点但连不上"先确认热点是不是 2.4 G，再怀疑代码**。

  47. **Windows 侧终端对本工程目录没有写权限，但 `Z:` 就是 WSL 根，同一份文件**
      （2026-11-13 实测）：Git Bash 的 `touch`、PowerShell 的 `New-Item`、
      Python 的 `open(w)` 全部 `Permission denied`（即使关掉沙箱也一样），
      只有 WorkBuddy 的文件工具能写。而 `wsl -d Ubuntu-RTT-C6 -- bash -lc "..."` 里
      以 root 写 `/home/rtt/...` 完全正常，且改动立刻出现在 `Z:\home\rtt\...`（同一个文件）。
      **所以**：需要写文件的脚本（如 `msh_doc/gen_msh_doc.py`）、`scons -j8` 构建，
      一律走 WSL：
      `wsl -d Ubuntu-RTT-C6 -- bash -lc "cd /home/rtt/rt-thread-5.2.1/bsp/A__TDY_C6_master && <命令>"`
      WSL 内 Python 是 3.10.12，`python3` 可用；工具链在 `/home/rtt/riscv32-esp-elf/bin/`。
      另注：`wsl.exe` 每次会打印 `Failed to translate 'z:\...'` 警告，是 Windows 侧
      当前目录转换失败，**不影响命令执行**，可忽略。

  48. **Git Bash 只转换"命令行参数"里的路径，不转换 heredoc/脚本里的字符串**：
      `python msh_doc/gen_msh_doc.py --doc /tmp/t.md` 能跑（参数被转成 `C:\...\Temp\t.md`），
      但 `python - <<'EOF'` 里写 `open('/tmp/t.md')` 会 `FileNotFoundError`（Windows Python
      把 `/tmp` 当相对路径）。**混用时**要么全程用 bash 工具（`sed -i`、`cp`）改临时文件，
      要么在脚本里用 `os.environ['TEMP']` 取路径，不要手写 `/tmp/...`。

  49. **BSP 环境移植缺口：官方接口的 `ops` 落地实现是空的（2026-11-13 修复）**。
      现象：上电 AP → `wmode next` 电脑能连 → 切回 AP → 切 STA 连不上手机热点；
      反向先切 STA 能连、切 NEXT 配网后再连就不行；几乎"只能连一次"；偶发
      `wmode error -3`。根因全在 BSP 层，不是应用架构、更不是官方框架：

      | 缺口 | 位置 | 后果 |
      |---|---|---|
      | `drv_wlan_ap_stop()` 只有 `return RT_EOK;` | `drivers/drv_wifi.c` | `rt_wlan_dev_ap_stop()` 假成功，AP 从未停止，状态残留 |
      | `wifi_init_sta()` / `wifi_init_softap()` 是 `{}` | 同上 | `rt_wlan_set_mode()` 空转，硬件模式没切 |
      | `drv_wlan_mode()` 把 `RT_WLAN_NONE` 归进 else(AP) | 同上 | 官方 `rt_wlan_set_mode()` 冲突时会下发 NONE（`dev_wlan_mgnt.c:718-727`） |
      | 断连回调无条件 `esp_wifi_connect()` | 同上 | 主动断开/切 AP 后反向发起 STA 连接 |
      | `s_retry_num` 只 `++` 从不清零 | 同上 | 累计 5 次断连后不再重连 |
      | 漏报 `RT_WLAN_DEV_EVT_DISCONNECT` | 同上 | `rt_wlan_disconnect()` 每次白等 10 s 超时 |
      | `ESP_ERROR_CHECK(esp_wifi_disconnect())` | 同上 | 未连接/未启动时 abort 复位 |
      | 应用层 `wifi_drv_sta_connect()` 5 次同步重试 | `wifi_drv.c` | 每次 `rt_wlan_connect` 最多 10 s，最坏阻塞 `wifi_mgr` 62 s，邮箱满丢命令 |

      **官方文档依据（本次全部查过，不是凭记忆）**：
      - RT-Thread `programming-manual/device/wlan/wlan.md`：`rt_wlan_connect()` 是阻塞式、
        `rt_wlan_ap_stop()` 停止前须先查询是否已启动、事件表含 `RT_WLAN_EVT_AP_STOP`；
        框架分 DEV 驱动接口层 / Manage 管理层 / Protocol 层，**DEV 层由 BSP 实现**。
      - 官方 `dev_wlan.h:494` `struct rt_wlan_dev_ops`（函数指针表）、`:65` `RT_WLAN_DEV_EVT_AP_STOP`；
        `dev_wlan.c:207` `rt_wlan_dev_ap_stop()` 只做 `rt_device_control(RT_WLAN_CMD_AP_STOP)`，
        `:800` 调 `wlan->ops->wlan_ap_stop`；`dev_wlan_mgnt.c:1093` 等 DISCONNECT 事件、
        `:420/:452/:467` 分别处理 CONNECT / CONNECT_FAIL / DISCONNECT。
      - ESP-IDF `esp_wifi.h:357-368` `esp_wifi_stop()` 在 AP 模式下停 soft-AP 并释放控制块；
        `:312-326` `esp_wifi_set_mode()` 只设模式；`:340-355` `esp_wifi_start()` 按模式创建控制块；
        `:406-415` `esp_wifi_disconnect()` 未 init/未 start 时返回对应错误码。
      - ESP-IDF Wi-Fi Driver 编程指南 §Wi-Fi Start/Deinit Phase：
        `set_mode → start → connect`，卸载顺序 `disconnect → stop → deinit`；
        `WIFI_EVENT_STA_START` 只在 `esp_wifi_start()` 返回 ESP_OK 时产生（**start 幂等不会再发**）。

      **修复（路线 A，用户 2026-11-13 明确授权破例改 `drivers/`）**：
      1. `drv_wlan_ap_stop()` 补 `esp_wifi_stop()`；`WIFI_EVENT_AP_STOP` 由 IDF 产生，
         `wifi_event_handler()` 已上报 `RT_WLAN_DEV_EVT_AP_STOP`，**不要重复上报**。
      2. `wifi_init_sta/softap()` 补 `esp_wifi_set_mode(STA/AP)`（只设模式不 start）；
         `drv_wlan_mode()` 三态分开，NONE → `WIFI_MODE_NULL`。
      3. 删除 BSP 自动重连与 `s_retry_num`；断连回调改为如实上报 DISCONNECT，
         若是一次未出结果的 join 再补报 CONNECT_FAIL，让 `rt_wlan_connect()` 立即返回。
         新增 `s_expecting_connect` 标志区分"连接尝试中"与"已连接后掉线"。
      4. `drv_wlan_softap()` 在 `set_mode/start` 前先 `esp_wifi_stop()`（start 幂等不重发
         AP_START，从 STA 切回 AP 必须 stop 后重启）。
      5. `drv_wlan_disconnect()` 去掉 `ESP_ERROR_CHECK`，容错 NOT_INIT/NOT_STARTED，
         并在无 IDF 事件时补报 DISCONNECT。
      6. 应用层：`wifi_drv_sta_connect()` 删 5 次同步重试改单次；
         `wifi_app.c` 的 `s_last_retry` 改从"启动完成"起算、重连加
         `s_req_mode == s_cur_mode` 判断（用户请求切模式立即放弃）；
         `wifi_mgr.c` 新增 `s_mb_drop_cnt`，邮箱满不再静默丢 `-3`。

      **验证**：`scons -j8` 0 warning / 0 error，`rtthread.bin` 955632 B，
      `dram0_0_seg 451232/452112 = 99.81%` 不变，ELF 中 `esp_wifi_stop` 已链接。
      **待现场**：AP↔STA↔NEXT 任意顺序切换 10 次、配网页二次提交、
      `wmode clear` 后连 STA 热点（凭证见 `wifi_cfg.h`）。

      **git**：本次开工前已 `git init` 并提交基线 `d38cc4f`（含完整
      `drivers/drv_wifi.c` 与 `applications/`），后续可用 `git diff` / `git checkout` 回滚。
      `.gitignore` 排除 build/、二进制、`.sconsign.dblite`、Zone.Identifier。

  50. **探针 B/C 现场结果 + RGB 恒白的真正根因（2026-11-16）**。
      用户烧录编程练习固件后贴回日志与 `list_thread`：
      - **栈水位坐实**：`wifi_mg` 栈 0x800 / max used **96%**（仅剩 ~82 B），
        而当时 `wmode probe` 显示 `cnt=0/5`——最深的退避重连调用链还没跑。
        这是唯一只能现场量、探针 A 无法覆盖的盲区，现已被证实为真风险。
        但 `dram0_0_seg` 原本 99.81% 只剩 ~880 B，栈扩到 4096 实测溢出 1424 B，
        **DRAM 物理上没有 2 KB 余量**，不能简单扩容（见坑 51 的腾挪办法）。
      - **堆健康**（单点）：`total 180136 / used 86440 / maximum 92072 /
        available 93696`，峰值已回落，无泄漏迹象；`list mq` 敲错，正确是
        `list mailbox` / `list msgqueue`。
      - **事件成对重复**：`[AP-EVT] AP STARTED`、`[STA] CONNECTED`、
        `wifi connect success` 全部 ×2。根因：`drv_wifi.c` 的 `rt_hw_wifi_init()`
        注册 wlan0/wlan1 两个独立 `rt_wlan_device`，共用同一 `ops`，各自首次
        `rt_device_init` 都调 `drv_wlan_init()` → `esp_event_handler_instance_register`
        把同一 handler 注册两遍 → 每个 IDF 事件回调执行两次。连带使
        `s_ap_clients++` 翻倍、RGB 档位跳错。

  51. **RGB 恒白 / 不灭灯：裸 GPIO nop 时序在 RT-Thread 下不成立（2026-11-16）**。
      现象：AP 模式灯恒一个颜色（用户后确认是**白色**）、红蓝绿都出不来、
      切 STA 不灭灯；亮度偏大（不是设定的 30）。
      **排除链**：白色 = WS2812B 把 24 bit 全解成 1；代码里从未发过 R=G=B 的帧，
      故是"帧从未正确锁存"。做了单文件双实现探针固件
      （`applications/rgb_probe/`，A=逐字照抄 `blink.TXT` 裸 nop，B=`drv_rgb.c`），
      在实验一纯净环境（无 WiFi/事件/6 线程）下**两套都恒亮一色**——
      差异极大的两套实现表现相同，排除了 pull_down / 关中断 / RES 长度等参数差异。
      **根因**：单线协议靠脉宽区分 0/1（±150 ns 精度），RT-Thread 调度 +
      `gpio_set_level()` 函数调用开销（`jalr`）+ Flash 等待周期叠加使软件波形偏移；
      `blink.TXT` 裸机当年能过，是因无 OS 调度层。
      **修复**：改用 ESP-IDF `led_strip`（RMT 硬件产生波形），与社区
      `h4fide/ESP32-C6-RGB-LED-Control`（Adafruit_NeoPixel、GPIO8、NEO_GRB+KHZ800）
      及工程内 `wsn_04_TPSN`/`13_RGB_LED` 同源。探针验证 RMT 版红/绿/蓝/白/灭全对。
      `common/drv_rgb.c` 已整体替换为 RMT 实现，对外 API 不变。
      **DRAM 腾挪**：RMT 组件使 `dram0_0_seg` 溢出 1424 B；栈扩 4096/2560 无效
      （溢出量固定，证明与栈无关），最终把 `ap_dhcpd.c` 的
      `s_dhcpd_tx_stack[3072]→[1536]`（该线程只 memcpy+internal_tx，无深调用链）
      省出 1536 B，编过后 `dram0_0_seg 452000/452112 = 99.98%`，**仅剩 112 B**。
      **通用规律**：WS2812B 这类单线 ns 级协议，在有 OS 调度的固件里必须用硬件
      RMT/SPI 外设产生波形，裸 nop 只适合裸机；且本工程 DRAM 已到顶，
      换驱动前先算静态内存余量。

  52. **首次连接失败不会重连（2026-11-16）**。
      上电 NVS 有凭证直接进 STA 时若手机热点未开：`rt_wlan_connect` 报
      `not find ap`，应用打印 `connect failed, keep retrying in background`，
      但 `wmode probe` 显示 `active=0 cnt=0/5 due_in=-1`——退避根本没启动。
      根因：退避只由 `WIFI_EVT_STA_LOST`（曾连上后掉线）触发，首次失败走
      `WIFI_EVT_STA_FAIL` 分支，原实现只打印不调 `retry_on_lost()`。
      修复：该分支补调 `retry_on_lost()`（内含模式/主动断开/上限判定，可安全复用）。

      **2026-11-16 现场复测发现补充根因（重要）**：以上修复只覆盖"曾连上后掉线"
      这条路径。现场日志显示另一条更常见的失败——`rt_wlan_connect()` 在**扫描阶段**
      就同步返回 `-RT_ERROR`（`dev_wlan_mgnt.c:936 not find ap`），**框架根本不发
      CONNECT_FAIL / DISCONNECT 事件**，所以：
      - 上电首次连不上：只打印 `connect failed`，退避不启动；
      - 退避 `reconnect #1/5` 后扫描失败：无事件推进，`s_retry_active=0` 且 poll
        进不去 → **永久卡在 #1**（现场实测只见 #1，再无 #2~#5）。
      修复：凡 `wifi_drv_sta_connect()` 同步返回非 EOK，调用点自己调
      `retry_on_lost()` 推进下一档；返回 EOK 才交给事件判定。涉及两处：
      `mode_start(STA)` 的首次失败、`wifi_app_poll()` 的 reconnect 失败。
      **通用规律**：RT-Thread `rt_wlan_connect()` 的失败分"同步返回"（扫描/参数）
      与"异步事件"（join 后断开）两类，依赖事件的状态机必须同时处理前者，
      否则扫描不到 AP 时状态机静默卡死。

      **现场完整退避序列（2026-11-16，功能验收通过）**：
      ```
      backoff #1 1000ms → reconnect #1 → not find ap
      backoff #2 2000ms → reconnect #2 → not find ap
      backoff #3 4000ms → reconnect #3 → not find ap
      backoff #4 8000ms → reconnect #4 → not find ap
      backoff #5 16000ms → reconnect #5 → not find ap
      retry limit reached (5), stop and fall back to AP
      ```
      各档 tick 间隔实测 1005/2002/4002/8002/16002 ms（误差 ≤5 ms），
      指数退避 1/2/4/8/16 s + 次数打印 + 到顶回 AP 全部达标。

  53. **退避的实时性损耗（2026-11-16 记录，判定可接受，不修）**。

      从上表 tick 精算发现两段同步阻塞（RT_TICK_PER_SECOND=1000）：
      - **每次 reconnect 失败后固定多 2686 ms**：`rt_wlan_connect()` 在
        `dev_wlan_mgnt.c:927` 调 `rt_wlan_scan_with_info()` 扫描全信道找 SSID，
        同步等 `SCAN_DONE`（超时上限 `RT_WLAN_CONNECT_WAIT_MS=10s`），扫完没找到
        才在 `:936` 返回 -RT_ERROR。理论退避 31 s，实测到 #5 是 41.8 s，
        多出 ~10.7 s = 4×2686 ms。这段在 `wifi_mgr` 线程内阻塞，期间敲 `wmode`
        不会立即处理。
      - **到顶回 AP 卡 10.5 s**：`rt_wlan_disconnect()`（L:1101）在等 `DISCONNECT`
        事件，但 STA 5 次全在扫描阶段失败、从未连上，该事件永不产生，干等
        `RT_WLAN_CONNECT_WAIT_MS=10s` 超时；`mode_stop()` 不检查返回值继续切 AP，
        功能完成但慢 10.5 s。日志证据：两个 IDF 时间戳 `W(52970)`→`W(63470)`。
      **结论**：用户复测后判定现场可接受（WiFi 扫描本就需要时间，演示中不构成问题），
      本轮**仅记录不修改**。若要优化：扫描阻塞改异步（先排退避、扫描放后台 task），
      disconnect 在"STA 从未连接"时按状态跳过——但会动调用结构，非必要不做。

      **栈水位判读（`list_thread` 的 max used）**：该值是扫线程栈内 `#` 填充算出的
      **      历史最深水位**（`components/finsh/cmd.c:248`），不会回落。故 `wifi_mg 96%`
      是真实发生过的峰值，不是瞬时值。**证据强度**：退避实测跑满 5 次未溢出，只能说明
      “这 5 次、该负载下没越界”，不能推出“2048 B 长期安全”——样本有限、未覆盖弱信号/
      满邮箱/长时运行等更坏情况。DRAM 仅剩 112 B 无法扩容，故定为已知风险、维持现状，
      表述为“当前够用且已判定可接受”，不写成“已验证安全”。

      **栈优化尝试与回退（2026-11-16，结论：不值得，已回退）**：
      曾把 `drv_wlan_join`/`drv_wlan_softap` 的局部 `wifi_config_t`（union ~110 B）
      改成共用 `static s_wifi_config` 以挪出 `wifi_mgr` 最深调用链的栈帧。
      实测代价远高于收益：
      - bss 净增 112 B，`dram0_0_seg` 达到 **100.00%（452112/452112，零余量）**，
        为腾这 112 B 还不得不把 `s_dhcpd_tx_stack` 从 1536 再砍到 1472；
      - 用户现场复测 `wifi_mg` 峰值**只降约 1%**（96%→约 95%），说明 96% 主要来自
        框架更深的调用帧，而非这个结构。
      代价（DRAM 归零 + 另一次缩栈）与收益（1%）严重不对等，且零余量会让后续
      任何静态改动都链接失败。**已用 `git revert` 回退**（提交 `6dfdcf9`），
      代码恢复为局部 `wifi_config_t`、`s_dhcpd_tx_stack[1536]`、`dram0_0_seg 99.98%`。
      **通用结论**：在 DRAM 已到顶的工程里，挪 100 B 级结构出栈几乎无收益；
      真要降 `wifi_mgr` 栈峰值，得从框架调用链本身（更深的帧）入手，而非搬局部结构。
      现状维持 96% / 2048 B：已有证据仅限“退避跑满 5 次未溢出”，判定为可接受风险，
      非长期安全证明；后续若出现更低水位场景需重新评估。

      **纠正（2026-11-18）：上面“DRAM 仅剩 112 B 无法扩容”这句推理是错的。**
      `wifi_mgr.c:163` 用的是 `rt_thread_create("wifi_mgr", th_wifi_mgr, RT_NULL,
      EXP4_WIFI_STACK, ...)`，栈在**运行时从 `.heap` 分配**，`EXP4_WIFI_STACK` 只是
      一个传给函数的整数，改它**不会改 bss、不占 `dram0_0_seg`**。当时那次“扩到 4096
      溢出 1424 B”是同批改动里别的静态对象造成的，账记错了地方。
      实测反证：2026-11-18 单独把 `EXP4_WIFI_STACK` 2048→3072（同时把 4 条用户线程栈
      从 2048/2048/2048/3072 收到 1024/1024/1536/1024），`dram0_0_seg` 从 449712 只降到
      449456，**-256 B，恰好等于 `s_dhcpd_tx_stack` 1536→1280 那 256 B**，线程栈部分变化 0。
      于是 `wifi_mg` 已扩到 3072 B，水位降到约 63 %。
      通用规律：**判断“改一个宏会不会吃静态 DRAM”，看的是它最终落到 `rt_thread_create()`
      还是 `rt_thread_init()`+静态数组，不是看宏本身。**

      **本轮统一验证**：`scons -j8` 0 warning / 0 error；
      `rtthread.bin 973056 B`；`dram0_0_seg 99.98%`；
      `check_kb.py` 0、`gen_msh_doc.py --check` 0、`probe_a.py` PASS（线程/IPC/命令数不变）。
      **待现场**：RMT RGB 档位、事件不再 ×2、退避中 `wifi_mg` 栈是否安全、
      `dhcp_tx` 缩栈后是否正常（看 `list_thread`）。

  54. **HP SRAM 99.98% 的解剖：谁吃掉了 452 KB，以及为什么 mesh 不省内存（2026-11-16）**。

      **先纠正直觉**：99.98% 是链接期静态分配装满，不是运行期濒危。这 452 KB 开机即划死，
      运行期只要堆不枯竭、栈不越界就一直稳。**“连跑 WiFi/RGB/DHCPD 未崩”只能作为该场景下的
      经验证据，不构成长期安全保证**（未覆盖长时、压力、极端时序等场景）。
      真正危害是**扩展性归零**：再加 ~100 B 全局变量就链接失败（wifi_config_t 尝试已实测撞墙）。

      **实测解剖（`kb/tools/_collect_mem.py` 解析 rtthread.map，与链接汇总对账）**：
      - `.heap` 176 KB (39.9%)：RT-Thread 系统堆，WiFi 缓冲、lwIP pbuf、线程栈(~13 KB)
        运行期从这里出；
      - `.iram0.text` 119 KB (26.4%)：IDF WiFi 驱动 + RT-Thread 内核高频代码放 SRAM 执行；
      - `.stack` 89 KB (20.1%)：IDF 主任务栈等链接期保留，大概率虚高；
      - `.dram0.bss` 41 KB (9.2%) + `.dram0.data` 20 KB (4.4%)：协议栈静态为主。
      根本原因一句话：**440 KB 单片 SRAM 上跑整套 WiFi 协议栈，且 ESP32-C6 代码与数据
      共享同一块内存**——三块保留区合计吃掉 86%，自有代码只有几十 KB。
      另注：`size` 报 bss 1,153,342 B 是因为把 `.dram0.dummy`（119,408 B 链接器幻影
      填充）等全计入了，不代表 SRAM 实际占用。

      **三个真实优化杠杆（按收益排序）**：
      1. `.heap` 176 KB → 100 KB 量级（~70 KB）：必须先用 `rt_memory_info()` 实测堆峰值
         （跑满扫描/连接/AP+STA 全场景），砍过头是真崩溃；
      2. `.stack` 89 KB → 8-16 KB（~70 KB）：先查归属（IDF 主任务栈配置项），查清后
         可能是白捡的；
      3. `.iram0.text` 部分移出（几十 KB）：关 IDF WiFi/lwIP 的 IRAM 优化项，代价是
         执行变慢 + 关中断窗口行为要重验（时序敏感场景谨慎，参照坑 51）。
      **已否决**：挪 100 B 级结构体出栈（收益 1%）、bss 抠字节（112 B 量级）、
      ESP32-C6 无 PSRAM 无外挂内存可选。

      **mesh 判定（grep 实测，勿凭印象）**：
      - 本工程有**经典 ESP-MESH** 全套：`libraries/esp_wifi/include/esp_mesh.h`
        （111 个 `esp_mesh_*` 接口）+ `lib/esp32c6/libmesh.a`（归档 1 MB，按需链接）；
        sdkconfig 的 `CONFIG_SOC_WIFI_MESH_SUPPORT=y` 只是 SoC 能力标志，非功能已启用。
      - **esp-mesh-lite 全工程零命中**：纯 IDF 生态组件，接入 RT-Thread 要过
        `wifi_port` 适配层，非拷头文件可用。
      - **mesh 不省内存、是净增负载**：组网任务/路由表/缓冲全部加在堆与静态区。
        静态余量仅 112 B，任何 mesh 方案的静态需求都会直接链接失败；flash 侧估计
        +40~80 KB（factory 余量 73.75 KB，勉强或不够，此数未经实测）。
        前置条件：先做杠杆 1/2 腾出 ~100 KB，再引入组件实测链接报告。

  55. **切到 AP 后 RGB 不亮红灯：迟到的异步断连事件灭掉了新模式的灯（2026-11-17）**。

      **现象**：STA 已连接（绿灯）→ `wmode ap` → 灯**直接熄灭**而不是红灯；
      之后有设备连上变绿、断开变红，一切正常。即"只有切换那一下不对"。

      **根因**：ESP-IDF 的断连事件是**异步投递**的。`wmode ap` 的执行序列是
      `mode_stop(STA)` → `wifi_drv_sta_disconnect()`（此刻 IDF 只是把 DISCONNECT
      事件放进队列）→ `mdelay(500)` → `mode_start(AP)` → `rgb_show_client_count(0)`
      **点亮红灯** → 本轮 poll 结束，`wifi_mgr` 才从邮箱取出那条迟到的
      `WIFI_EVT_STA_LOST` → 事件处理里无条件 `rgb_off()` → **红灯被熄灭**。
      后续 `AP_STA_JOIN/LEAVE` 都晚于这次 `rgb_off()`，所以连接/断开显示正常，
      掩盖了问题。

      **修复**：事件处理里的 `rgb_off()` 只在**当前模式仍是 STA** 时执行
      （`if (s_cur_mode == WIFI_MODE_STA)`），离开 STA 引发的断连不得触碰 AP 的灯。
      同时把两套显示缓存做成互斥：`rgb_show_rssi()` 写入后置 `s_last_shown=-1`，
      `rgb_show_client_count()` 写入后置 `s_last_rssi=-1`，避免"缓存说没变、
      实际灯是另一种内容"的假早退。

      **通用规律**：**任何跨模式的事件处理都必须按"当前模式"守卫**，不能假设
      事件与当前状态同源——异步事件从产生到被消费之间，模式可能已经换了。
      本工程同类已有先例：`AP_STA_JOIN/LEAVE` 早就用
      `s_cur_mode == AP || NEXT` 守卫，只有新加的 STA_LOST/FAIL 漏了。
      排查这类"切换瞬间不对、稳态正常"的问题，先画出**事件产生时刻 vs 处理时刻**
      两条时间线。

  56. **组件化 net_sta 漏 `rt_wlan_set_mode(STATION)`：STA 连接同步失败，无扫描/无 reason（2026-11-21）**。

      **现象**：组件化实验五首次真机烧录，串口反复
      `[NET] connecting to "word_phone" ...` → 紧跟 `[NET] down: connect call failed`，
      退避 1/2/4/8 s 递增；全程没有 `L2 up`、没有 DHCP、没有任何 802.11 reason 码。
      在 msh 里敲 `wifi scan` 返回 `-10`（`-RT_EINVAL`）。用户确认 SSID 精确、2.4 GHz、
      不隐藏、物理环境正常，且旧固件连过同一个热点——现场条件全部排除。

      **根因**：RT-Thread 框架的 `_sta_mgnt.device` 只在
      `rt_wlan_set_mode(dev, RT_WLAN_STATION)` 时赋值（`dev_wlan_mgnt.c:761`）。
      `rt_wlan_connect()` / `rt_wlan_scan_with_info()` 入口都先查 `_sta_is_null()`，
      为空则分别返回 `-RT_EIO` / `-RT_EINVAL`——**同步返回，不扫描、不关联、不产生事件**。
      组件化迁移时 net_sta 漏掉了这句：旧 `wifi_drv.c:219` 有、
      `net_ap.c:463` 也保留了 AP 侧，唯独 `net_sta.c` 的 `sta_op_init()` 没有，
      因此 `dev_sta` 只是一个空壳 netdev，从未在框架里注册为 station。

      **为什么编译无法确定**：`rt_wlan_connect` 是合法官方 API，签名/链接都正确，
      `net_init()` 也返回 RT_EOK；缺的是一次运行期注册调用，`-Wall` 与 `check_kb.py`
      都看不出来。这正是"协议栈逐行搬移、三处接口替换"里最容易被忽略的一类。

      **修复**：`net_sta.c` 的 `sta_op_init()` 在 `net_port_init()` 之前补
      `rt_device_find(RT_WLAN_DEVICE_STA_NAME)` + `rt_wlan_set_mode(..., RT_WLAN_STATION)`，
      并校验两者返回值。

      **验证**：重编后 `scons -j8` 0 warning/error、静态 RAM +0；烧录后日志出现
      `wifi connect success` → `L2 up` → `DHCP ACK ip=10.208.168.166` →
      `gateway mac` → `[NET] up`，全链路通（用户 16:00 现场确认）。

      **通用规律**：**框架层的"角色注册"与设备层的"能调用 API"是两回事**。
      只要某官方 API 入口有 `_xxx_is_null()` 之类的前置检查，就必须逐条核对
      谁来满足这个前置条件；尤其在把"隐式初始化"的旧代码重构成组件时，
      这类散落在别处的注册调用最容易漏。同步失败且无任何事件/reason，
      第一嫌疑就是前置检查没过，而不是 cryptographic/密码/频段问题。

  57. **组件化 mqtt_client 漏 ARP 广播刷新：publish 前几条成功、之后全部 ACK 超时（2026-11-21）**。

      **现象**：STA 与 MQTT 都连上（`[MQTT] up (port 40256)`），前几条上报成功
      （`event sent` ×3 + `attr sent` ×1），随后连续 `event publish FAIL` /
      `attr publish FAIL (data likely lost)`。关键点：**没有 `[NET] down:`、
      也没有 `[MQTT] idle ... link lost`** —— s_link 一直是 MQTT_UP，是"假性在线"，
      失败纯粹是 `mqtt_publish()` 里 `tcp_send_wait()` 等 TCP ACK 超时
      （3 s × 5 次 = 15 s 全无确认）。

      **根因**：手机热点省电会缓存【长连接期间】的下行单播帧，TCP ACK 被扣住；
      上行广播（ARP request）才能促使 AP 投递积压下行。这是 228.17 现场定案，
      旧 `mqtt_main.c:760` 在每次 publish 重试前都调 `send_arp_request(s_gw_ip)`。
      组件化时 `mqtt_publish()` 的注释仍写着"每次重试前先发一次 ARP 广播"，
      代码里却只剩 `s_f_ack=0u;` + `tcp_send_wait(...)`，**ARP 那句丢了**。
      短连接版每轮 SYN 阶段天然有 ARP 刷新所以不受影响，长连接只在建连刷一次，
      于是"第 3 条发布起无 ACK"，服务器只入库前几条。

      **修复**：`mqtt_client.c` 新增 static `arp_broadcast_refresh()`，用 net_port
      的数据面工具（`get_l3`/`get_mac`/`wr16`/`wr32`/`tx`）自行构造 42 B ARP request
      广播帧（DA=广播、EtherType=0x0806、TPA=网关 IP），在 publish 重试循环里每次
      `tcp_send_wait` 之前调用。不依赖 net_sta 的私有 ARP 函数，保持客户端与网络设备解耦。

      **验证**：`scons -j8` 0 warning/error，DRAM 442000（97.76%）不变，
      probe_a text +176 B / 静态 RAM +0，check_kb exit=0；烧录后用户确认连续上报不再 FAIL。

      **通用规律**：**注释与代码不符本身就是缺陷信号**——尤其当注释描述的是
      "现场定位的修复"而代码里找不到对应动作时，几乎可以断定是重构/迁移丢失。
      排查"连上后过一会儿才失效、且没有掉线事件"的问题，先确认链路状态标志
      （本例 s_link）是否真的变了；若没变，就不要往"断线重连"方向查，
      而应看具体业务调用（publish）的等待条件为什么不满足。

  58. **建连阶段同样丢 ARP 广播 + 省电补设缺失：MQTT 根本连不上（2026-11-21，坑 57 的同源第三处）**。

      **现象**：坑 57 修复后烧录，STA/DHCP 正常（10.208.168.166），但 MQTT
      **从未 `up`**：只有连续的 `mqtt connect fail, backoff 1/2/4/8/16 s`，
      诊断计数 `rx_tcp=2→4→4→4→4`（收帧停住）、`mism=0`（非端口错配）。
      与坑 57 区别：这次失败在**建连阶段**（SYN-ACK/CONNACK），不是 publish 阶段。

      **根因（两个同源丢失）**：
      ① 旧 `mqtt_main.c:705-713` 在等 SYN-ACK 的 8 s 窗口里第 1.5/3.5/6 s
      各发一次 ARP 广播刷热点缓存（228.17 定案），新 `tcp_connect()` 只剩
      `wait_flag(&s_f_synack, 8000)` 裸等，**一次都不发**。坑 57 补的是 publish
      阶段，建连这条独立入口漏了。
      ② `net_sta.c:610` 注释承诺"上电时 set_ps 可能因 WiFi 未就绪（0x3001）
      失败，连接后再补一次"，但代码只在 `sta_op_init()` 调一次
      `esp_wifi_set_ps(WIFI_PS_NONE)`（`:611`），**关联成功后没有补调**。
      若首次失败，STA 一直跑在默认 `WIFI_PS_MIN_MODEM`，AP 持续缓存下行单播。

      **修复**：① `tcp_connect()` 用 `arp_after[]={1500,3500,6000}` 静态表，
      在 SYN-ACK 等待循环里按点调 `arp_broadcast_refresh()`；② `sta_on_l2_up()`
      在关联成功后补调 `esp_wifi_set_ps(WIFI_PS_NONE)`，兑现注释承诺。

      **社区规范核对**（Espressif Wi-Fi Driver / Wi-Fi Performance and Power Save，
      v4.0~v6.0 一致）：STA 默认 `WIFI_PS_MIN_MODEM`，省电时下行延迟可达一个
      DTIM 周期；`WIFI_PS_NONE` 关省电、RF 常开、延迟最低，是低延迟长连接的标准做法。
      AP 只为睡眠 STA 缓存**单播**帧（不缓存组播）——印证本项目"下行 ACK 被扣住"
      的机制准确。标准化替代方案是 802.11 PS-Poll / listen interval 对齐，
      项目的 ARP 广播是该思路的土法实现。结论：**先按规范真正关掉省电，ARP 广播作兜底**。

      **验证**：`scons -j8` 0 warning/error（仅重编 mqtt_client.o + net_sta.o），
      DRAM 442000（97.76%）不变，probe_a text +264 / 静态 RAM +12 B（arp_after 表），
      check_kb exit=0；bin 830944 B @16:14:39。待用户烧录确认 MQTT 能稳定 up。

      **通用规律**：同一"现场定案"的 workaround 往往在**多个阶段各有一份**
      （本例 connect / publish 两处 ARP 广播，加上省电设置）。修一处后若同类故障
      换了个阶段复现，要立刻反查所有同类入口，而不是在原处继续加码。社区规范做法
      优先于项目土法：能从源头关闭成因（省电）就不要只靠触发式绕过（广播刷新）。

  59. **~~CONNACK refused rc=5 的真因是 broker 残留会话、clientId 必须每次重连都不同~~ —— 本条结论已被坑 60 推翻，真因是设备 AccessToken 失效（2026-11-21，此处仅留作错误推断的记录）**。

      **现象**：坑 56/57/58 修完后，STA 稳定连上、DHCP 正常、TCP 能收到 CONNACK，
      但 broker 回 `CONNACK refused rc=5`（Not authorized），反复重连 rc 一直是 5，
      `mism` 从 1 涨到 16（旧四元组回包混入）。设备平台页显示离线但 `visible_light`
      数值是"25 分钟前更新"——**说明凭据/属性/接入点全对，历史上连成功过**。
      核对桌面原始 `mqtt信息.txt`：token `2yzom3eqc2f2k3an`、key `QU2sSlYLhC`、
      接入点 `gz-5-mqtt.iot-api.com`、IP `0x6A3796ED` 全与代码一致（中途一次口述
      把 key 说成 `QU2sSlYLhCA1` 是打字错误，已回退）。

      **根因**：`rc=5 = Not authorized`（区别于 `rc=4 = Bad user/pass`）——**凭据对，
      但 broker 拒绝这次会话**。代码里 `s_local_port` 每次重连 `+0x100` 且**从不发
      TCP FIN / MQTT DISCONNECT**，而 clientId 恒为 `esp32c6`：broker 上残留着上一条
      同名 clientId 的"幽灵会话"，新连接被判会话冲突而拒。日志 `mism` 一路涨、
      **断电 3 分钟后重连立即成功并连续上报几十条**——坐实是会话残留，不是凭据错。

      **修复**：`build_mqtt_connect()` 给 clientId 拼本地端口 4 位十六进制后缀
      （`esp32c6_9d40` 形式，`s_local_port` 每次 +0x100 → 每次都不同），40 B 栈缓冲、
      手写 hex 不用 `rt_snprintf`，避开同 ID 会话冲突。ThingsCloud 用 username(AccessToken)
      识别设备，clientId 只标识 MQTT 会话，变化不影响设备归属与上报。

      **验证**：`scons -j8` 0 warning/error，probe_a text +392 / 静态 RAM +29 B（hex 表），
      check_kb exit=0；bin 831104 B @16:45:04。待用户烧录后反复断热点/复位验证。

      **通用规律**：**CONNACK rc 要先分流**——rc=4 查凭据字符串，rc=5 查会话/授权状态，
      两者修法完全不同。判据："历史上成功过 + 凭据逐字匹配" ⇒ 不是凭据问题，往会话冲突/
      残留找。帧级 TCP 栈若不发 FIN，就要在别处（如唯一 clientId / clean session）保证
      broker 侧不积累幽灵会话。另：口述的凭据必须回查原始文件，不能据一次口述改代码
      （本次 key 的 `A1` 教训）。

      **⚠️ 本坑结论已被坑 60 推翻（2026-11-21 17:16）**：clientId 后缀**对 rc=5 完全无效**，
      ThingsCloud 官方文档明确"即便 clientId 不同，平台仍按设备身份（username/password）
      视为同一设备"。真正的根因是 AccessToken 失效，见坑 60。本坑保留的价值仅在于
      记录"错误假设如何被逐步排除"的过程，以及"rc=4/rc=5 必须分流"这条仍成立的判据。

  60. **rc=5（Not authorized）的真因是设备 AccessToken 失效，不是协议栈缺陷——用 PC 客户端做对照实验一击定性（2026-11-21 17:16）**。

      **最终现象与定位**：设备反复出现 `CONNACK refused rc=5`，改为唯一 clientId、
      核对 ProjectKey、断电验证均无效。用户在 PC 上用 **MQTT.fx**（标准 Paho 客户端，
      clientId 由工具自行生成 `3fd5dfa751bb46888aa6f7efa1a369fa`）以同一
      username/password 直连，同样报
      `MqttSecurityException: Not authorized to connect`（即 rc=5）。
      **这一条对照实验直接排除了整条固件链路**：不同实现、不同 clientId、同样被拒
      ⇒ 平台在认证阶段就否定了这个身份，与帧级 TCP/MQTT 代码无关。
      用户随后在控制台**新建一个设备**，用新 AccessToken
      （`7go8381ht78luxcn`，旧为 `2yzom3eqc2f2k3an`；ProjectKey 仍为项目级的
      `QU2sSlYLhC`）测试：MQTT.fx 通，重新写入代码后固件也通。

      **平台侧机制（ThingsCloud 官方文档）**：
      - 普通认证：`Username = 设备 AccessToken`、`Password = 项目 ProjectKey`、
        `ClientId` 任意不参与识别——**所以换 clientId 永远治不好 rc=5**。
      - **设备被移除后无法恢复**（控制台"移除设备"，需满足"无上报数据超过 24 小时"），
        其 AccessToken 随之作废；重新创建设备会生成新的 AccessToken。
      - **两种 AccessToken 名字相同但毫无关系**：项目 HTTP API 的 AccessToken
        （有效期 1 天/7 天）与设备证书里的 AccessToken 不可混用。
      - 免费版设备数上限（本次项目 3 台）、日消息量上限（1000/天）等超限是另一类
        拒绝，与 rc=5 不是同一路径，需分别排查。

      **必须记住的排查顺序**（本次绕了太多弯路，顺序写死）：
      1. **先做 PC 对照**：MQTT.fx / mosquitto_pub 用同一凭据直连。
         PC 也失败 ⇒ 平台/凭据问题，**不要动固件**；PC 成功 ⇒ 才轮到查固件。
      2. 凭据必须**从控制台设备详情【连接】页重新复制**，不要用历史文件、
         不要用口述值（本次桌面 `mqtt信息.txt` 里就是已作废的旧 token）。
      3. 确认 ProjectKey 是**项目级**的（换设备不用改），AccessToken 是**设备级**的
         （换设备必须改）。
      4. 以上都对仍 rc=5，再查设备是否被禁用、项目是否欠费/超限。

      **通用规律**：**先做"同凭据、换客户端"的对照实验**，它能一次性把
      "客户端实现问题"和"服务端认证问题"分开，成本 1 分钟，胜过在固件里盲改十轮。
      本次连续三轮（key 误抄 / clientId 会话冲突 / 配额耗尽）都在没有对照实验的情况下
      推断，均被推翻——**没有对照的推断不要写进代码**。

  61. **下行有两条独立主题：只订 `command/send/+` 时，平台"属性下发"设备毫无反应（2026-11-21）**。

      **现象**：平台设备页"下发属性"后，串口没有任何输出；但"下发命令"能正常收到并执行。
      固件既不报错也不断线，看起来像"平台没发"。

      **根因**：ThingsCloud 的下行是两个**互不重叠**的主题——
      - `command/send/+`：命令（payload 带 `method`/`id`）
      - `attributes/push`：属性下发（payload 是属性键值对）

      MQTT 订阅是按主题精确匹配的，订了 A 不会收到 B。`mqtt_client` 早期只订阅了
      `command/send/+`，所以属性下发这条通道根本没建立。**这不是解析失败，是压根没订阅。**

      **修复**：`mqtt_connect()` 里两条都订，且 **packet id 必须不同**：
      ```c
      (void)mqtt_subscribe_internal("command/send/+", 0x0001u);
      (void)mqtt_subscribe_internal("attributes/push",  0x0002u);
      ```
      原来 `mqtt_subscribe_internal()` 把 packet id 写死成 `0x0001`，订第二条时会与
      第一条撞 id（broker 可能把两个 SUBACK 关联到同一个订阅），所以改成由调用方传入。
      下行回调收到后按 topic 前缀分流：`command/send/` 走命令执行，其余（含
      `attributes/push`）只打印。

      **验证**：`scons -j8` 0 warning/error，DRAM 不变（442864 B），probe_a PASS；
      bin 845984 B @17:58。

      **通用规律**：MQTT 的**订阅清单本身就是一份接口契约**，平台文档里"设备接收平台下发的
      消息"那张表列了几行，固件就必须有几条订阅。排查"平台发了但设备没反应"时，
      第一步不是查解析，而是**核对订阅主题是否与平台文档逐条一致**；同时注意
      多主题订阅时 packet id 不能复用。

  62. **网络层掉线不会让 MQTT 会话失效：`s_link` 停在 UP，于是永不重连、补传对着死
      TCP 反复发（2026-11-21 19:00）**。
      **现象**：关掉手机热点 2 分钟后重新打开，日志出现 `[NET] up, ip=...`，网络明明
      回来了，但 `[APP] cache flush attr FAIL, keep queued` 一直重复，**始终没有
      `[MQTT] up`**；平台侧消息量停止增长。断网约 7 分钟，期间一次 MQTT 重连都没发生。
      **根因**：`mqtt_client.c` 里 `s_link` 只有三个写入点——初始化(54)、保活超时(734)、
      `mqtt_init`(766)。**没有任何路径由"WiFi 掉线"触发**。于是主循环的
      `need_connect = (mqtt_is_up() == TRUE) ? FALSE : TRUE`（app_main.c:847）永远算出
      FALSE，重连分支根本不进；而 `flush_pending()` 看到 `mqtt_is_up()` 为真，就在已经
      死掉的 TCP 上发，每次等满 15 s（5 次 × 3 s）才失败。只能等 keepalive 2×60 s = 120 s
      超时兜底——但这 120 s 里主循环被补传反复占满，重连、采样、PIR 全被拖慢。
      **连带症状**：平台命令记录里回复时延在 0~30 s 之间乱跳（18:09 那条 30 s、
      18:15 那条 20 s、18:47 那条 13 s，而 18:48 三条是 0~7 s）。**不是网络抖动，
      是主循环被必然失败的发送阻塞**，命令只能排队等空隙。
      **修复（三处，2026-11-21 19:01）**：
      ① 新增 `mqtt_mark_down()`，主循环每轮检查 `net_status(&dev_sta,&st)`，一旦
         `state != NET_UP` 立即调它把 `s_link` 置 DOWN —— 重连分支随即生效；
      ② `flush_pending()` 失败后按 15→30→60 s 退避（原来每 5 s 撞一次），成功清零；
      ③ 新增 `mqtt_publish_ex(retry, ack_wait_ms)`，补传用 2 次 × 1 s，常规发布仍用
         5 次 × 3 s。断网期间单次代价从 15 s 降到 2 s。
      **验证**：`scons -j8` 0 warning/error，DRAM 443536 B 不变，static RAM +5 B，
      probe_a PASS；bin 847808 B @19:01。（`report_attribute` 符号从 map 消失是它被
      内联进 `main`——只有一个调用点——不是功能丢失，同类于 `wait_flag`。）

      **通用规律**：**多于一层的状态机，下层失效必须显式通知上层，超时兜底不能代替
      事件通知**。本项目有"网络层(dev_sta.state)"与"会话层(s_link)"两套状态，之前只靠
      keepalive 超时把两者对齐，结果恢复延迟等于超时窗口（120 s），而且窗口内上层还在
      持续做无效动作。凡是"超时值"被当成"正确性保证"的地方，都要问一句：在这段窗口内，
      上层会做什么？如果它在做必然失败的事，就必须补事件联动。

  63. **主循环里的 `continue` 把"断网期间的采集"整轮跳过了：缓存永远是空的，补传自然
      永远不发生（2026-11-21 19:17）**。
      **现象**：断网 2~3 分钟再恢复，串口自始至终**没有一条 `attr cached` / `event cached`**，
      恢复后也没有 `cache flush`。用户的原话是"我试了断开两三分钟，都没发现你说的 cache flush"。
      **根因**：主循环结构是
      ```c
      if (need_connect == RT_TRUE) {
          if (网络不通) { run_delay_ms(500); continue; }   /* ← 问题在这 */
          if (退避未到) { run_delay_ms(50);  continue; }
          app_mqtt_connect();
      }
      /* 属性采集、事件处理、cache_flush 都在下面 */
      ```
      那两个 `continue` 原本是为了"没 IP 时不要反复试 MQTT、别把 broker 失败计数打满"，
      但它们跳的是**整轮循环**，把后面的采集、事件、补传一并跳过。断网期间每轮都在第 907 行
      返回，`report_attribute()` 从未被调用 → 缓存没东西 → `flush_pending()` 无事可做。
      更隐蔽的是：前一轮（19:01）已经把 `mqtt_is_up()` 的前置判断从采集处移走了，看起来
      "断网也采集"已经成立，**但主循环上游还有一个 continue 在更早的位置拦截**。
      **修复**：把 `continue` 换成"只跳过连接尝试"，流程继续往下走：
      ```c
      net_ok = ((net_status(&dev_sta,&st) == RT_EOK) && (st.state == NET_UP)) ? RT_TRUE : RT_FALSE;
      if ((net_ok == RT_TRUE) && ((rt_int32_t)(run_ms() - s_next_connect_ms) >= 0)) {
          (void)app_mqtt_connect();
      }
      ```
      顺带删掉断网时的 `run_delay_ms(500)`——主循环末尾已有 20 ms 节拍，不需要额外降速。
      **验证**：`scons -j8` 0 warning/error，DRAM 443536 B 不变。

      **通用规律**：**`continue` / `return` 的跳过程度必须精确等于"只想跳过的那一个动作"**。
      在长主循环里用 `continue` 做"本轮先不干某事"，很容易连着把后面几十行业务一起跳过，
      而且**症状会伪装成"某个功能没实现"**（本例表现为"缓存功能失效"，实际是采集没跑）。
      排查"某功能在异常场景下完全不生效"时，先在主循环里数一遍有几处 `continue`/`return`/
      `goto`，确认每处跳过的范围；不要只盯着该功能自己的代码。
      另一条教训：**修"前置条件"时要沿调用链往上找一遍还有没有同类拦截**——19:01 移走了
      `mqtt_is_up()` 这个闸，但 20 行之外的 `continue` 仍在拦，两次才修对。

  64. **"能上报、订阅全被拒" = 设备编号与凭证不是同一台设备：ThingsPanel 的 ACL 按设备授权
      （2026-11-25）**。
      **现象**：`[MQTT] up` 正常，`devices/telemetry` 与 `devices/attributes/<id>` 都发得出去，
      但两条订阅全被拒，平台侧命令一律"超时未应答"：
      ```
      [MQTT] SUBACK rc=0x80 topic="devices/command/<旧编号>/+"        REJECTED by broker
      [MQTT] SUBACK rc=0x80 topic="devices/attributes/set/<旧编号>/+" REJECTED by broker
      [MQTT] WARN subscribe failed (cmd=-1 attrs=-1) - downlink will NOT work
      ```
      而 MQTTX 用**同一套**凭证订阅 `devices/command/<新编号>/+` 能正常收到命令。
      **根因**：换设备凭证时只改了 username/password，`APP_DEVICE_NUMBER` 还是上一台设备的编号。
      ThingsPanel 的 ACL 按"凭证所属设备"授权：发布主题 `devices/telemetry` 不含编号，按凭证归属
      写入，所以能上报；订阅主题必须带 `{device_number}`，编号不是自己的就直接回 `0x80`（拒绝），
      与报文编码无关。本例平台给的是 `3cc98fba-...`，代码里是 `7e184d88-...`。
      **定位**：先排除报文——官方规范的订阅主题本来就是 `devices/command/{device_number}/+`，
      且同一份代码用旧凭证时 `SUBACK` 是 `0x00`；再把平台"设备详情/主题列表"列出的编号与
      `APP_DEVICE_NUMBER` 逐字对比。最快的对照实验是在 MQTTX 里用同一套凭证订阅同一主题：
      若也被拒，就是纯平台侧授权，与固件无关。
      **修复**：改 `APP_DEVICE_NUMBER`，并把身份类宏在开机日志里打出来：
      ```c
      log_printf("[APP] device_number=%s\r\n", APP_DEVICE_NUMBER);
      ```
      改后主题长度：`devices/command/<dn>/+` = 54 B、`devices/attributes/set/<dn>/+` = 61 B，
      均在 88 B 订阅上限内（UUID 等长，换编号不影响长度）。
      **验证**：`scons -j8` 0 warning/error，`dram0_0_seg 443824/452112 = 98.17%`；
      固件内旧 UUID 0 次、新 UUID 3 次；烧录后 `SUBACK rc=0x00`，平台命令立即执行。

      **通用规律**：**"能上不能下"先查 ACL，不要先怀疑协议栈**。发布与订阅的授权粒度不同：
      发布常按"凭证 → 设备"归属写入，主题可以不含身份；订阅必须带身份，身份错了就是硬拒绝
      （MQTT 3.1.1 的 SUBACK 只有一个失败码 `0x80`，它不会告诉你"哪一段不匹配"）。
      换平台设备时，"凭证 + 设备编号 + 物模型标识符"是一组必须同时更新的东西，
      只换其中一项的症状恰好是"半通"。把身份类宏在开机日志打出来，比事后翻固件快得多。

### H. 实验六自研项目固件踩坑（2026-11-27 ~ 11-28，坑 65-71）

  65. **沿用实验六目录的旧构建分支：只编一个旧入口，14 个组件全丢（2026-11-27）**。

      **现象**：把新应用写进 `applications/IoT_wsn_06/` 后，若继续用原有的
      `using_app_IoT_wsn_06_Cloud` 分支，编译只处理 `mqtt_ctrl_main.c` 一个文件，
      没有 `_COMMON_INC`、没有 `_assemble_components`、没有驱动源；链接期成片
      undefined（`dev_*` / `run_*` / `svc_mqtt_*` 全部找不到）。

      **根因**：该分支是别人留下的裸文件清单，从未走组件化装配；同目录还躺着一个
      66 KB 的 ThingsCloud 旧入口。目录里"有文件"不等于"构建分支认识它"。

      **定位**：读 `applications/SConscript` 该分支的 `CPPPATH` 与 `src`，和 05_TP
      分支逐行对比——05_TP 有 `_COMMON_INC` + `_assemble_components()`，06 分支两者都没有。

      **修复**：新增 `using_app_IoT_wsn_06_Proj` 开关，分支照搬组件化写法：
      `CPPPATH += [cwd + '/IoT_wsn_06'] + _COMMON_INC`；`src` 列 `app_main.c`、
      `indicator_status.c` 与需要的 `common/driver/drv_*.c`；最后
      `_assemble_components(dir, 'IoT_wsn_06')`。旧的 Cloud 分支原样保留、不使用。

      **验证**：`scons -j8` 0 warning / 0 error；`dram0_0_seg 446160/452112 = 98.68 %`。

      **通用规律**：**一个实验目录可以有多套入口，但每个开关的 `src` 必须自洽**。
      组件化装配不是风格选择——能力不写进 `components.list` 就不存在：没有源、没有符号、
      没有命令，编译期不报错，运行时才表现为"这个功能没实现"。

  66. **broker IP 十六进制手算错一个字节：症状是 ARP 超时，不是"连不上"（2026-11-27）**。

      **现象**：烧录后 WiFi/DHCP 全正常（`ip=10.208.168.166`），但
      `[MQTT] WARN: peer ARP timeout for local broker` 反复出现，
      `[APP] mqtt connect fail, backoff 1000 ms (rx_tcp=0 mism=0 fails=1)`，
      三次失败后打印 `broker 0x0AD0A847 (10.208.168.71) unreachable? check the PC address`。

      **根因**：私网地址要转成 4 字节大端整数：`10.208.168.70` = `0x0A D0 A8 46`。
      写成 `0x47` 末字节就是 71，同网段根本没有这台主机，ARP 无人应答，TCP 连 SYN 都发不出去。
      注意失败计数里 `rx_tcp=0`——一帧都没收到，说明问题在更下层，不在 MQTT 认证。

      **定位**：固件在连续失败 3 次后会打印地址的 dotted 形式，直接和 PC 的 `ipconfig`
      对比；或用 `ping` 目标地址。抓包里没有 SYN 只有 ARP 请求，也指向同一结论。

      **修复**：`#define APP_MQTT_IP 0x0AD0A846u`，改完必须重新编译烧录。

      **通用规律**：**手写十六进制 IP 必须逐字节换算并反读回十进制**。
      把地址同时以十六进制和点分十进制打进日志，能把这类错误从"怀疑协议栈/凭证"
      降级为"看一眼日志"。另外私网地址是 DHCP 发的、会变，属于易变项，
      不要当成常量记在脑子里。

  67. **平台 v9 把 `tempertue` 更名 `temperature`：上报成功但不出点（2026-11-27）**。

      **现象**：设备侧 `telemetry sent:` 有数据、抓包里 PUBLISH 帧也在，但平台数值卡空白、
      历史曲线没有点；其余三个字段正常。

      **根因**：平台物模型标识符是 `temperature`（正确拼写），设备沿用了实验五的旧拼写
      `tempertue`（少一个 `a`）。平台按字段名匹配，未知键被静默忽略，不报错、不回执异常。
      遥测与属性发的是同一份 payload，所以两条链路一起失效。

      **定位**：平台"设备详情 → 物模型"里的标识符，和设备日志 `telemetry sent:` 的键
      逐字对比；不要用肉眼扫，复制到编辑器里比。

      **修复**：上报 payload 键改 `temperature`；物模型、规则、看板里引用的键名同步。

      **验证**：抓包 payload 出现 `temperature`，平台曲线出点。

      **通用规律**：**"上报成功"不等于"入库成功"**。拼写类错误不会触发任何错误码，
      只会静默丢字段；平台标识符与代码键名必须逐字一致，改平台版本时要拿旧 payload 对一遍。

  68. **先入为主认为 PINGREQ 没实现，差点去改公共组件（2026-11-28）**。

      **现象**：设计文档要求"设备侧主动 PINGREQ 保活"，按印象判断 `mqtt_client` 只有
      CONNECT、没有心跳，准备直接改 `applications/common/components/mqtt_client/`。

      **根因**：心跳其实早已实现且由 `keepalive_s` 驱动——CONNACK 后初始化
      `s_last_ping_ms`；"距上次 ping ≥ keepalive 且距上次活动 ≥ keepalive"才发；
      收到 PINGRESP 刷新活动时间；空闲 `2 × period` 判定 `link lost`。
      应用侧只要把 keepalive 设小即可，组件一行都不用改。

      **定位**：动手前先 grep 关键符号
      （`PINGREQ` / `PINGRESP` / `s_last_ping_ms` / `keepalive`），再读实现，
      最后才决定"改还是不改"。

      **修复**：应用设 `APP_MQTT_KEEPALIVE 30`；公共组件零改动，
      顺带避开了"改 `components/` 需单独确认"的红线。

      **通用规律**：**动公共组件之前，先证明它没有这个能力**。默认假设应是"框架已经处理"，
      用符号搜索去证伪，而不是凭印象加代码。重复加心跳会造出两个 PINGREQ 源，更难排查。

  69. **`rgb_write()` 是 static：状态灯不能"直接设颜色"（2026-11-28）**。

      **现象**：要做"断连闪红 / 在线暗绿"，发现 `drv_rgb.c` 里真正写灯的 `rgb_write()`
      是 `static`，对外只暴露语义化 API（客户端数、空闲等），没有"设 RGB 值"的公开接口。

      **根因**：驱动按**语义**而非**颜色**暴露能力，这是既定设计；要写颜色就得新增公共接口，
      触发"新增接口先说明"的红线。

      **定位**：读 `dev_rgb` / `drv_rgb` 的导出符号，确认哪一层能表达需求。

      **修复**：复用现有语义——`IND_CLIENT_COUNT(0)` = 红、`(1)` = 绿，
      亮度 `30/255` 本身就是暗绿；闪烁在"红 / 灭"之间以 500 ms 翻转，颜色仍走同一语义 API。
      结果：**零新增接口，`applications/common` 一行未改**。

      **验证**：`scons -j8` 0/0；Probe A PASS；日志里 RMT 刷新输出的起止与
      `MQTT link -> DOWN / UP` 一一对应。

      **通用规律**：**先看接口的语义粒度，再决定是否扩接口**。语义 API 往往能表达新需求，
      扩接口是最后手段，而且要走确认流程。

  70. **新增状态灯线程让 Probe A 超预算 9 B：不要改预算，改对象生命周期（2026-11-28）**。

      **现象**：加入 RGB 线程后 Probe A FAIL——静态 RAM 增量 **+265 B**，超过每批 256 B
      的预算，只超 9 B；而 `scons` 本身 0 warning / 0 error。

      **根因**：`static const task_cfg_t s_ind_task` 落在静态区；但 `task_start()` 是把配置
      **拷贝**进槽表、并不保存指针，这份配置的生命周期其实只到调用返回。

      **定位**：读 `run_task.c` 确认是否保存 `cfg` 指针；再看 probe 的增量归属。

      **修复**：把 `s_ind_task` 改成函数内**栈上 const**，`task_start()` 返回后即释放；
      增量降到 **+241 B**，通过。

      **验证**：`python3 kb/tools/probe_a.py` 退出码 0。

      **通用规律**：**预算差一点也不要改预算常量**——那等于掩盖问题。先找"生命周期其实很短"
      的静态对象。Probe A 的 256 B 是每批代码的硬门禁，编译通过不能替代它。

  71. **`check_kb.py --update` 写回失败会整批回滚，AUTO 区块只能按脚本输出手写（2026-11-28）**。

      **现象**：切换活动开关后跑 `check_kb.py --update`，其中一个文件（`kb/facts/hardware.md`）
      写入被拒、退出码非 0；随后发现另外两个 AUTO 区块（`build-and-config.md` 的 switches、
      `memory-map.md` 的 experiments）仍是旧值——已经算好的内容没有落盘。

      **根因**：脚本是"全部生成成功才统一写回"的批处理语义，任一文件失败整批不生效；
      而 `Edit` 是逐文件写入，两者行为不同。

      **定位**：`git status --short` 看哪些文件真的变了；或直接 grep AUTO 区块读现值。

      **修复**：用
      `python -c "import sys;sys.path.insert(0,'kb/tools');import check_kb as c;print(c.render_experiments())"`
      取脚本的计算值，再用 `Edit` 手写进 AUTO 区块。**内容必须与脚本输出逐字一致**，
      否则下次 `check_kb.py` 仍报差异。

      **附带的坑**：同目录遗留的 `mqtt_ctrl_main.c` 会被 `collect_experiments()` 一并列出，
      所以 entry 列是 `app_main.c, mqtt_ctrl_main.c` 两项。这是**正确输出**，
      不要"顺手修正"成单个文件名。

      **通用规律**：**AUTO 区块原则上不手改，只在自动更新失败时按脚本输出手写**，
      写完必须再跑一次 `check_kb.py` 确认退出码 0。

  72. **`rt_mp_create` 参数写反：6 字节块承载 292 字节结构，堆被踩烂后 Load access fault（2026-12-01）**。

      **现象**：四线程固件跑几十秒后 panic：
      `Guru Meditation Error: Core 0 panic'ed (Load access fault)`，`MTVAL=0x72747489`；
      崩溃前日志里 topic 明显错位——`[MQTT] nb publish: ibutes/46597`（少了 `devices/attr`）、
      `[MQTT] nb publish FAIL: devices/X{�@devices/attributes/14484`（两个字符串粘连）。
      崩溃后 WDT 复位，重新走 WiFi 关联，**看起来像"程序自己重连热点"，其实是被复位了**。

      **根因**：`rt_mp_create()` 的签名是 `(name, block_count, block_size)`，代码写成
      `rt_mp_create("wb_pool", sizeof(work_block_t), WB_COUNT)` —— 创建了 **292 个 6 字节块**。
      随后每块写入 96+192+4 字节的 `work_block_t`，越界覆盖相邻块与堆控制块；
      某些块的首字段被字符串覆盖，于是把 ASCII（`0x72747461` = `attr`）当指针解引用。

      **定位**：`MTVAL`/`S0` 是明显的 ASCII 值（`attr`）而不是 RAM 地址，说明"字符串被当指针"；
      再看崩溃前 topic 被截断/粘连，指向写越界而非协议错误。对照内核头文件确认参数顺序。

      **修复**：改为 `rt_mp_create("wb_pool", WB_COUNT, sizeof(work_block_t))`。

      **验证**：`scons -j8` 0 warning/0 error，`dram0_0_seg 447632/452112 = 99.01%`；Probe A PASS。

      **通用规律**：**`rt_mp_create` / `rt_mq_create` / `rt_mb_create` 的参数顺序各不相同**
      （`(name, block_count, block_size)` / `(name, msg_size, max_msgs, flag)` / `(name, size, flag)`），
      这三个都是 `rt_size_t`，写反了**编译期完全不报错**。用 create 系列时逐个对照头文件，
      不要凭记忆。判据：若崩溃地址或寄存器值像 ASCII，优先怀疑写越界，而不是协议/网络。

  73. **回执 payload 漏掉 `method`，平台无法把回执对上命令，界面显示"未执行"（2026-12-01）**。

      **现象**：四线程固件里命令能执行（日志有 `[CMD] servo angle=128 -> OK (now=128)`），
      但平台侧命令记录一直是失败/未执行；同一 msgid 的命令被平台反复重发，
      串口里 `[DIAG] down mid=5c3051a6 len=49 ...` 连续出现十几次。
      换成 `IoT_wsn_06_Proj`（gen-1）烧录则正常。

      **根因**：gen-1 的回执是
      `{"result":0,"message":"success","method":"control_relay"}`；
      四线程版把 `method` 只放在执行器线程的局部变量里，回执块没带，
      写成了 `{"result":0,"message":"success"}`。平台用 `method` + msgid 关联
      `command-executions`，缺 `method` 就不认这条回执，于是判命令超时并重发。

      **定位**：对比两版 `APP_REPLY_PREFIX` 附近的 `rt_snprintf` 格式串即可发现差异；
      另外"平台反复重发同一 msgid"是回执未被接受的典型症状（不是网络丢包）。

      **修复**：`work_block_t` 增加 `char method[24]`，执行器线程执行后回填，
      回执按 gen-1 的三字段格式发送。顺带把回执行从"发布邮箱空闲才处理"改成独立推进，
      并在发布失败时留在 pending 里重试 15 s（gen-1 用阻塞 `mqtt_publish` 自带 5 次重试，
      非阻塞版必须自己补，否则链路抖动一次回执就永久丢失）。

      **验证**：`scons -j8` 0 warning/0 error，`dram0_0_seg 447632/452112 = 99.01%`（未涨，method 在堆块里）。

      **通用规律**：**平台侧"命令没执行"先看回执，不要先怀疑设备**。
      回执三要素：msgid 在 topic 末段、`result` 在根、`method` 与原命令逐字一致。
      换了发布通道（阻塞→非阻塞）时必须同时补上重试，否则可靠性会静默退化。

  74. **单行日志超过 `LOG_LINE_MAX`(128) 会截断并丢掉 `\r\n`，下一行接在同一行 → 串口"乱码"（2026-12-01）**。

      **现象**：串口出现 `[DIAG] downlink READY topic=devices/command/... payload=` 后
      直接跟着 `[CMD] reply OK: ...`、`[DIAG] tcp ...`、` aaaa` 等别的线程输出，
      看起来像日志乱码、payload 为空；实际 payload 完好、命令也执行了。

      **根因**：`[DIAG] downlink READY topic=` (28) + 订阅主题 (89) + ` payload=` (9) + payload (≈49)
      ≈ 186 字符 > `LOG_LINE_MAX`(128)。`rt_vsnprintf` 截断到 127 字符且**丢掉行尾 `\r\n`**，
      于是同一行继续被后续输出填充——不是并发写坏，也不是数据错。

      **定位**：数一下被截断那行"恰好到 `payload=` 为止"，且它总是缺行尾、后面直接粘别的输出，
      就是行缓冲打满的特征。并发交错是逐字符穿插，行尾仍在。

      **修复**：① `handle_downlink` 只打 msgid 尾段（`[DIAG] down mid=%.8s len=%u payload=%s`），
      行长稳定在 100 以内；② `log_printf` 预留 2 字节，格式化结果没有 `\n` 时强制补 `\r\n`，
      任何将来过长的行都不会再吞掉下一行。

      **验证**：`scons -j8` 0 warning/0 error；Probe A PASS。

      **通用规律**：**日志本身也是"有容量上限的外设"**。
      带 topic/payload 的诊断行必须按"最坏长度"核算，不能按平均值；
      公共打印函数应保证"一行一定以换行结束"，把截断的锅留在日志侧，不要污染下一条。

  75. **离线补传主题写死成 `.../cache`，且发送后读已移交的块（2026-12-02）**。

      **现象**：未在现场暴露（本轮未做断网测试）。源码复核发现四线程版 `flush_pending()` 与 gen-1 不一致：
      补传时主题写成字面量 `devices/attributes/cache`、`devices/event/cache`
      （gen-1 是 `make_topic(..., APP_ATTR_PREFIX)` → `devices/attributes/<msgid>`）；
      另外属性补传成功后仍打印 `b->topic`，而该块已通过邮箱交给保连线程。

      **根因**：重构时把"拼主题"简化成了固定字符串占位；同时沿用了"打印块内字段"的写法，
      没有意识到块的所有权已经转移（Q1A/Q2A 的所有权接力规则）。

      **后果**：① 所有补传共用同一个主题后缀 `cache`，平台侧若按 msgid 去重会丢弃后续补传；
      ② 保连线程随时可能 `blk_free` 并复用该块，生产者再读 `b->topic` 属于 use-after-free，
      轻则打印乱码，重则取到已被覆写的指针。

      **修复**：补传主题改回 `make_topic()` 生成（与正常上报同一规则）；打印改用局部 `tbuf`；
      事件补传改成"发送成功后才推进 `s_evt_head`/`s_evt_cnt`"，失败留在队列里下一轮再补（gen-1 的语义）。

      **验证**：`scons -j8` 0 warning/0 error，`dram0_0_seg` 不变；Probe A PASS。
      **未验证**：需要一次主动断网才能看到补传主题与顺序。

      **通用规律**：**"块交给别人之后就不能再碰"**——凡 `post_pub()`/邮箱发送成功之后，
      生产者只剩"不再引用"这一件事；要打日志就在发送前需要的字段拷到局部变量。
      重构时凡是"主题/字段拼接"，都要和旧版逐行对照，别用占位字符串凑。

  76. **PIR 轮询跟着 30 s 上报周期走，"触发立即上报"变成"最多等 30 s"（2026-12-02）**。

      **现象**：四线程版运行正常，命令、上报都对；但源码复核发现 `samp` 线程把
      "读 LDR/DHT11/片温 + 读 PIR + `run_delay_ms(APP_PUBLISH_PERIOD_MS)`"放在同一个循环体里，
      于是 **PIR 每 30 s 才采一次**。日志里能看到 `[APP] PIR edge -> SOMEONE`，
      所以现场不会觉得"坏了"，但触发到上报的时延最坏 30 s。

      **根因**：拆分线程时把 gen-1 主循环"每 20 ms 跑一圈、每 30 s 才上报"的两级节奏，
      压平成了"30 s 跑一圈"，采样频率被上报周期绑死。

      **后果**：① 违反"红外触发后立即上报"的原始需求；② 人在 30 s 窗口内走过、
      或 PIR 输出脉冲短于采样间隔时会整段漏掉；③ 用户层"5 分钟无事件判无人"的输入变稀疏。

      **修复**：`samp` 改为 200 ms 一拍的快循环（`SAMP_TICK_MS`），
      环境量按 `SAMP_ENV_EVERY = APP_PUBLISH_PERIOD_MS / SAMP_TICK_MS`（150 拍 = 30 s）才采一次，
      PIR 每拍都采。DHT11 单次最长约 2 s（3 次重试 × 1 s 间隔），只影响那一拍的 PIR 时延。

      **验证**：`scons -j8` 0 warning/0 error，`dram0_0_seg` 不变。

      **通用规律**：**采样频率和上报频率是两件事**，拆线程/改循环时必须分别确认。
      凡是"传感器 → 用户层"的链路，先问一句"这个量的最短可感知间隔是多少"，
      再决定循环节拍；把节拍写成 `上报周期` 是最容易犯的错。

## 三、历史踩坑（实验二时期，沿用；已修正过时项）
1. `rtconfig.h` 手工改过，**绝不跑 `scons --menuconfig`**（会按 `.config` 覆盖手改项）。
2. `RT_USING_PWM` / `RT_USING_ADC` 未定义时，`rtdevice.h` 里对应头文件被 `#ifdef` 包住，
   **连函数原型都不可见**；手加宏即可（仅改配置）。
3. BSP `drv_pwm.c` 把 LEDC 写死 GPIO22/TIMER_0，应用层改不了；
   解法是官方 `rt_device_pwm_register()` 自注册设备。
4. `rt_adc_read(dev, channel)` 传**通道号**；C6 上 ADC1 通道号 == GPIO 号（GPIO5=通道5）。
5. ~~只有一路串口~~ → **已修正**：现已在 `rtconfig.h` 启用 `RT_USING_UART1`，
   `uart0` 仍是 FinSH 控制台（GPIO16/17），`uart1` 给红外模块（GPIO18/19）。
   自写线程直读 uart0 会抢字符，命令入口一律用 msh。
6. 引脚占用：LED=1、RGB=8、UART0=16/17；SPI=MOSI7/MISO2/CLK6/CS3/DC11/RES10；
   ADC1 仅 GPIO0~6；strapping 疑似 4/5/8/9/15。
7. PowerShell → WSL 传命令的引号/管道坑：脚本写成文件再 `bash /tmp/xxx.sh`。
8. `write_file` 写出的 `.sh` 带 CRLF，执行前 `tr -d '\r'`。
9. WSL 有两个发行版，工程与工具链只在 **`Ubuntu-RTT-C6`**，必须 `-d` 显式指定；
   Z: 盘就是该发行版根文件系统。
10. **绝不在 Windows 侧编这个工程**（Z: 盘对原生 Windows 进程基本只读，gcc 写 `.o`
    报 Permission denied；Windows 侧 gcc 版本也不对）。**构建只在 WSL 里做**。
11. 别用 "Windows Python + WSL SCons" 绕过：路径分隔符变 `\` 全量重编，
    且 `.sconsign.tmp` 在 9p 盘 rename 被拒 → 签名库丢失。
12. gcc 临时目录必须 ASCII 路径（用户名含中文会乱码），设 `TMPDIR/TEMP/TMP=C:\rtt_tmp`。
13. WSL 输出乱码先 `export WSL_UTF8=1`；`Failed to translate 'z:\...'` 只是 cwd 在 Z: 盘，**无害**。

---

## 四、可复用技术事实（历史记录；当前值以 `kb/` 为准）

> 以下是当时整理的可复用结论，**数值为历史快照**。当前工具链、构建命令、内存段见
> `kb/facts/build-and-config.md` 与 `kb/facts/memory-map.md`；引脚分配见 `kb/facts/hardware.md`。

- 工具链 `/home/rtt/riscv32-esp-elf/bin`（esp-2022r1 / gcc 11.2）。
- 构建：
  ```bash
  wsl.exe -d Ubuntu-RTT-C6 -e bash -lc "cd /home/rtt/rt-thread-5.2.1/bsp/A__TDY_C6_master && scons -j8"
  ```
  典型结果 0 warning / 0 error；`rtthread.bin` 约 924 KB；`dram0_0_seg` 已 98%，留意膨胀。
- 烧录：bootloader `0x0` / partition-table `0x8000` / rtthread.bin `0x10000`。
- 官方接口头：`components/drivers/include/drivers/{dev_pin.h, adc.h, dev_pwm.h, dev_serial.h}`。
- 官方 serial 框架实现是 **`components/drivers/serial/dev_serial.c`**（V1），不是 `serial.c`。
- `build/compile_commands.json` 可取真实编译参数做 `-fsyntax-only` 单文件校验；
  当前构建目标只编被 `src` 列出的 `.c`，**其它实验分支要用语法校验单独覆盖**。
- 运行时诊断：`list device`、`list_thread`、`free`；完整启动日志里的 `ESP_LOGE`。
- **公共驱动目录** `applications/common/`：8 个驱动的 `.c/.h` + `wsn_drivers.h` 接口总表。
  实验三旧目录 `IoT_wsn_03/` 的 `drv_temp.c`/`drv_ldr.c`/`drv_rgb.c` 是旧版、未并入，
  已于 2026-11-10 删除（与 `common/` 重复，且同名 `drv_ldr.h` 会挡在 `CPPPATH` 前面）。
- 码表数据 `01_blink_LED/ac_codes.h` 是数据不是驱动，保留原位。

---

## 五、历史工作区状态快照（2026-11-12 更新，已过期）

> 整节是**当时的状态快照**，不是当前事实。当前开关 / 线程 / 命令 / 固件大小一律查 `kb/INDEX.md` §4。

- `applications/SConscript` 开关：当前 **`using_app_IoT_wsn_04_WiFi=1`**（实验四，一份固件），
  实验三开关已置 0；一次只开一个。`01_blink_LED` 的 IR05T 码表测试台功能已停用。
- `01_blink_LED/blink_main.c` 是测试入口：`ir list` / `ir <1~15>` / `ir <别名>` / `ir all`；
  `irtrans_init` 走官方 serial 设备 `"uart1"`，只写不读（模块回的 `F1` 收不到，
  `sent OK` 只代表串口写出，需摄像头看发射管紫光 / 观察空调反应人工确认）。
- **实验三已于 2026-11-09 23:04 重构为「纯 IPC 演示版」并完整编译通过**（0 warning / 0 error）：
  开关 `using_app_01_blink_LED=0` / `using_app_IoT_wsn_03_Thread_IPC=1`；
  入口 `IoT_wsn_03/exp3_{cfg.h,biz.c,main.c,cmd.c}`，**5 条用户线程 + tshell**，五种 IPC 各有真实用途。
  线程：`pir_evt`(8, 信号量) / `ctrl`(12, 邮箱) / `relay_evt`(20, 读光敏 200ms) / `env_smp`(22, DHT11+结温 5s) / `display`(25, 事件集+队列, 1s)。
  IPC：信号量（ISR→pir_evt）、事件集（叫醒）、消息队列（送数据）、邮箱（4B 命令）、互斥量（快照/UART1/打印）。
  命令：`servo` / `fan` / `ir`（走邮箱）+ `sensor` / `flow` / `bench` / `pins` / `report`（只读）。
  已删除：空调三态、45min 无人、座位状态机、芯片自动温控、`relay`/`mode`/`demo`/`force_idle`/`idle` 命令。
  方案见同目录 `演示方案.md`；旧 `业务设计.md` / `线程设计.md` 保留为上一版业务架构记录。
  `实验二草案.md`、`ThreadIPC_app_main.c`、`ThreadIPC_main.c`、`drv_ldr/rgb/temp` 的旧 `.c/.h`、
  旧 `readme.md` 均已删除（2026-11-10 整理，删除前打包备份）；实验三目录现只含
  `exp3_{cfg.h,biz.c,main.c,cmd.c}` + 4 份设计 md。
- 红外码表统一在 `applications/common/ac_codes.h`，**16 帧**（第 16 帧 `ac_cool_26c` 为 2026-11-07 新录制冷帧，
  别名 `cool`，自动策略 `T>30℃` 专用）；`ac_codes.h` 含 static 定义，每个固件只应由一个 `.c` 包含。
- 新增两条易错点：
  26. **官方宏名是 `RT_MQ_BUF_SIZE`（`include/rtthread.h:576`）**，不是 `RT_MQ_POOL_SIZE`。
  27. **结构体 padding 会让消息比手算大**：`src(1)+valid(1)+temp_x10(2)+humi(1)+lux(4)+tick(4)`
      实际是 **16 B**（`humi` 后 3 B padding），不是 12 B；`RT_MQ_BUF_SIZE(16,8)=192 B`。
      用 `nm -S rtthread.elf | grep s_mq_pool` 读回 `0xc0` 可作硬证据，别只靠手算写报告。
  28. **`rt_mq_recv` 返回的是长度不是错误码**（本次实验三运行时全 0 的根因）。
      `include/rtthread.h:613` 声明 `rt_ssize_t rt_mq_recv(...)`：成功返回收到的字节数，
      队列空返回 `-RT_ETIMEOUT`。写成 `while (rt_mq_recv(...) == RT_EOK)` 会恒假，
      但**函数已在条件里被调用，消息被取出后直接丢弃**，现象是传感器快照全 0、
      业务状态机从不执行、编译零警告、串口无任何报错。
      正确写法：`rt_ssize_t len; while ((len = rt_mq_recv(..., 0)) > 0) { ... }`。
      对照：`rt_mq_send` / `rt_mb_recv` / `rt_event_recv` / `rt_sem_take` 都是 `rt_err_t`，
      **唯独 `rt_mq_recv` 是 `rt_ssize_t`**。选 IPC API 前逐个核对声明，不要凭印象。
  29. **多线程 `rt_kprintf` 会交错**（日志里 `msh />` 插进 `[INIT]` 中间）。
      本工程解法：`EXP3_PRINT(...)` 宏包一层 `s_print_mtx` 互斥量，
      应用侧所有打印统一走它；该锁必须在 `ipc_init()` 里**最先**初始化，
      `main()` 顺序相应改成"先 IPC → 后驱动 → 再建线程"，初始化失败分支只能用裸 `rt_kprintf`。
  30. **`drv_gpio.c` 的全局 `io_conf` 会残留 `intr_type`**（DHT11 读数全 0 的隐藏推手）。
      该结构是文件级全局，`mcu_pin_mode()` 只设 `pin_bit_mask/mode/pull_*`，不重置 `intr_type`；
      `mcu_pin_attach_irq()` 设成 `GPIO_INTR_ANYEDGE` 后永久保留。`gpio_config()`
      (`libraries/driver/gpio/gpio.c:448`) 在 `intr_type != 0` 时会 `gpio_intr_enable()`，
      所以 PIR 初始化之后**任何** `rt_pin_mode()` 都会把目标脚的双边沿中断打开。
      日志里 `GPIO[2]|...|Intr:3` 的 `Intr:3` 就是硬证据。DHT11 靠忙等测 26~70us 位宽，
      中断抢占会毁掉时序。解法（只改自己的驱动）：`drv_dht11.c` 用 `dht11_pin_mode()` 封装，
      每次切方向后 `rt_pin_irq_enable(DHT11_PIN, PIN_IRQ_DISABLE)`，共 3 处。
      注意"把 `hcsr501_init()` 挪到初始化末尾"**不够**，运行时每次采样仍会中招。

- **当前引脚定稿（2026-11-09 用户确认，电路不再改动）**：
  LDR=5(ADC1_CH5) / RELAY=10 / DHT11=2 / PIR=21 / SERVO=15 / IR05T=UART1(18/19) / FAN=20；
  UART0=16/17 控制台、BSP `"pwm"`=22、板载 LED=1、板载 RGB=8、SPI2 开机自动配 2/3/6/7。
  8 个驱动之间无重复脚。改引脚只需改对应 `.h` 的 `#ifndef` 宏，但**必须同步**
  `common/wsn_drivers.h` 资源表与两份设计 md；msh `pins` 命令打印的是编译进去的实值，最可信。
  `DHT11=2` 与 `RT_BSP_SPI_MISO` 复用，`rt_pin_mode()` 会把 IO_MUX 切回 GPIO，本实验不用 SPI 设备，无碍。

- **实验四（2026-11-12 21:39 实现完成，完整编译通过 0 warning / 0 error）**：
  - 环境检查报告 `applications/IoT_wsn_04/WiFi接口环境检查.md`：STA/AP 官方接口完整
    （98 个 `rt_wlan_*` 符号、`wlan0`/`wlan1` 双设备）；无 lwIP、无框架自动重连、
    帧级 TX 必须走 ESP-IDF 私有 API（见坑 39/40）。
  - 设计方案 `applications/IoT_wsn_04/实验四设计方案.md`（含 §12 实现记录）。
    一份固件 + 6 条线程（实验三 5 条 + `wifi_mgr` prio 14/2048 B）+ 独立邮箱 `s_wifi_mb`，
    命令 `wmode`，默认 AP，热点凭证见 `applications/IoT_wsn_04/wifi_cfg.h`（本文档不记明文）
    （2026-11-13 更换过 STA 热点：原电脑热点只跑 5 GHz，C6 只支持 2.4 GHz）。
  - **重构**：`exp3_main.c` 抽成 `common/exp3_core.c/.h`（不含 main，核心逻辑一字未改），
    实验三瘦身为薄入口；**回归编译实验三 0 warning / 0 error、符号齐全、固件已备份**
    `_backup_20261031/exp3_regress_20261112.bin`。
  - 新增/改造：`wifi_mgr.c/.h`、`app_wifi_main.c`（唯一 main）、`wifi_app.c/.h`
    （拆 init/poll、命令改 `wmode`）、`wifi_drv.c`（日志走 `EXP3_PRINT`）、`wifi_cfg.h`。
    旧三份固件分支已删（旧 main 文件保留但不参与构建）。
  - 固件 `rtthread.bin` **953984 B**；`dram0_0_seg 451232/452112 = 99.81%`。
    专题文档见同目录 **`线程说明.md`**（6 线程职责/栈/IPC 与实测对象大小）
    与 **`内存占用分析.md`**（DRAM 逐段拆解）。后者说明：`.heap` 段显式保留 176 KB
    （`__HEAPSIZE__=0x2C000`，`0x408422a0~0x4086e2a0`），99.81% 里含堆，
    **不是堆不足**；真实余量是静态数据仅约 880 B，后续加约 1 KB 全局数组就可能链接溢出。
    **更正一个易错判断**：`ac_codes.h` 的 16 帧码表是 `const`，位于 `drom_seg`(flash)，
    实测 `ac_on_26c` 在 `0x420a1690`，**不占 DRAM**；要腾空间首选缩
    `ap_dhcpd.c` 的 `s_dhcpd_tx_stack`(3072→1536)。
  - **2026-11-12 清理**：实验四目录删除 7 个无用文件（`README.md` 内容已过时、
    三个废弃入口 `app_{ap,sta,next}_main.c`、三个旧版入口 `wifi_{ap,sta,next}_main.c`，
    均各带独立 `main()` 且不在 `src`），删除前打包备份到桌面
    `实验四废弃文件备份_20261112.tar.gz`；`build/` 下 3 个孤儿 `.o` 一并清理。
    目录现只含 13 个代码/头 + 3 份 md（环境检查、设计方案、内存分析）。
  - 范围：手册实验四正文 P16–P19，**排除** P19–P20 编程练习。
  - 待现场：`list_thread` 读 6 条线程栈水位、`wmode` 全流程、手机配网页、
    切 STA 连文档中约定的热点（凭证见 `wifi_cfg.h`；热点须 2.4 GHz，NVS 有旧凭证时先 `wmode clear`）。
    核心 WiFi 日志串行，但 `net_httpd.c`/`ap_dhcpd.c`/
    `cfg_store.c` 与官方 `drv_wifi.c` 的裸诊断打印仍可能交错（已如实记入设计方案 §12.3）。

## 六、msh 命令文档（2026-11-13 历史记录；现行流程见 `SKILL.md` §8）

> 命令**当前清单与详解**唯一位置：`msh_doc/MSH命令手册.md`。本节保留当时的机制说明。

- **唯一位置**：`msh_doc/MSH命令手册.md`（单独文件夹，不再散落到各实验目录）。
  同目录 `gen_msh_doc.py` 生成器 + `README.md` 使用说明。
- **自动更新机制**：脚本扫描 `applications/**/*.c` 的 `MSH_CMD_EXPORT*` 拿命令名/desc/usage，
  解析 `applications/SConscript` 里唯一 `=1` 的开关算出"本固件编译了哪些 .c"，
  再读 `rtthread.elf` 的 `__fsym_<name>` 符号作硬证据；只重写手册的 AUTO 区块，
  人工详解（`#### <命令> · 标题`）不动。
- **一致性校验**：本固件每条命令必须有详解小节，缺 → 退出码 1；改名/删除残留 → 退出码 1；
  AUTO 区块过期（改了命令没重跑）→ `--check` 退出码 1。
- **强制时机**：新增/删除/改名/改参数/改 desc/换 `using_app_xxx` 开关之后必须跑
  `python msh_doc/gen_msh_doc.py`，交付前 `--check` 必须为 0。已写入项目 skill
  `.workbuddy-ai/skills/rtt-c6-dev-rules/SKILL.md` 的"msh 命令文档同步"一节与交付验证清单。
- 当前固件（`using_app_IoT_wsn_04_WiFi=1`）自有命令 10 条：
  `ir` `servo` `fan` `relay` `sensor` `flow` `bench` `pins` `report` `wmode`；
  源码全仓 56 条（含实验二、`01_blink_LED`、`Elementary_Experiments` 的 46 条）。

## 七、工程知识库 kb/（2026-11-14 历史记录；现行入口见 `kb/INDEX.md`）

> 下面记录建立 KB 时的决策背景。**当前权威顺序 / 分册清单 / 校验规则一律以 `kb/INDEX.md` 为准**；
> 本文件现在只承担“坑全文”职责。

- **唯一入口 `kb/INDEX.md`**，全英文、只面向用户本人；范围 = 实验三/四 +
  `applications/common` + `drivers/drv_wifi.c` + 构建配置 + `msh_doc`；
  **排除 `Elementary_Experiments` 基础实验**。实验三之前的内容均为历史定论。
- **当时的权威顺序（现行版见 `kb/INDEX.md` §2）**：`实测 ≥ 代码/ELF/SConscript/rtconfig.h >
  EXPERIMENT_NOTES.md > 实验设计文档 > 历史注释与 memory 日志`。
  设计文档与代码冲突时**直接改设计文档**（当时已修正 `实验四设计方案.md` §7 旧命令名结论）。
  现在 KB 已置于 NOTES 之上：当前事实直接查 `kb/`，不再通过本文件转述。
- **每次写代码必须先读 `kb/INDEX.md`**，已写入项目 skill 的开工流程与交付验证清单。
- **分册**：`facts/`（接口、硬件、构建、内存）、`experiments/`（实验三/四）、
  `decisions/DECISIONS.md`（D-001~D-016）、`pitfalls/PITFALLS.md`（活坑检索层）、
  `official-docs/`（RT-Thread docsify 抓法 + WLAN ops 链路；ESP-IDF 官方指南与本地头文件）、
  `glossary.md`（术语 + RT-Thread / ESP-IDF / 802.11 三套错误码）。
- **自动校验 `kb/tools/check_kb.py`**：从源码抽 15 个引脚/设备宏、14 个线程宏、
  43 个构建开关、10 条本固件命令，比对 `facts/` 的 AUTO 区块；
  联动 `msh_doc/gen_msh_doc.py --check`；检查 SKILL.md 的知识库入口指针与
  设计文档中的过期命令名。默认只读 `--check`（漂移退出 1），`--update` 重写 AUTO 区块。
  实测：篡改一个 AUTO 值 → 正确报 stale 并退出 1；恢复 → 退出 0。
- **AI 主动提醒义务**（用户授权）：触发同步项却没更新文档、设计文档与代码矛盾、
  未查官方文档就写接口、需要用户才有的硬件事实、风险改动前 git 不干净、
  源码改了没重编译、30 天日志该蒸馏。
- 物理接线以 `wsn_drivers.h` 及 `common/drv_*.h` 宏为准，用户会主动告知变更；
  git 仅本地，暂不推远端。

## 八、实验四编程练习 (1)(2)(3) 实现（2026-11-14 晚，历史记录）

> 当时的实现记录；**当前状态**见 `kb/experiments/exp4-wifi.md` 与 `kb/INDEX.md` §4。
> 编程练习 (4) 于 2026-11-17 追加，见下一节。

手册 P20 四项要求与逐条证据见 `applications/IoT_wsn_04/编程练习任务完成清单.md`。
本轮实现 (3)(1)(2)，(4) 选做按用户决定后延。

- **(3) NVS 决定启动模式**：`wifi_app_init()` 调 `cfg_store_exist()`，有凭证直接把
  `default_mode` 改成 STA（`app_wifi_main.c` 仍传 AP，覆盖在此处）；新增
  `wmode reset`（清 NVS + 强制回 AP）、`wmode probe`（探针 B 只读诊断）。
  两者只是 `wmode` 的子命令，`MSH_CMD_EXPORT` 数量不变。
- **(1) 指数退避重连**：`RT_WLAN_EVT_STA_DISCONNECTED` 已注册（`wifi_drv.c:145`）→
  `WIFI_EVT_STA_LOST` → `retry_on_lost()` 启动序列；`wifi_app_poll()` 按
  `s_backoff_ms[5]={1000,2000,4000,8000,16000}` 到点执行并打印 `reconnect #N/5`；
  到顶停止+提示+`wifi_app_request_mode(AP)`；`STA_CONNECTED` 或重新进 STA 清计数；
  `mode_stop(STA)` 与 `wifi_app_request_mode(非STA)` 置 `s_intentional` 封锁反向重连。
  **不改 `drivers/`、不恢复 BSP 回调重连、不新增线程/IPC**，D-015 仍成立。
  熔断宏 `EXP4_RETRY_PROBE`（`wifi_cfg.h`，=0 退回固定 10 s 轮询）。
- **(2) RGB 指示**：新增 `common/drv_rgb.c/.h`（GPIO8 WS2812B），红/绿/蓝对应
  0/1/≥2 个客户端，亮度 30；计数来自 `AP_ASSOCIATED/DISASSOCIATED`，只在档位变化时
  刷新，切走 AP 灭灯。
  **2026-11-16 更正：初版照抄 `blink.TXT` 的裸 GPIO nop 时序，实测恒白（坑 51），
  现实现为 ESP-IDF `led_strip`（RMT 硬件波形），不再关中断、不依赖调度时序。**
  `SConscript` 的 `_exp3_common` 加 `common/drv_rgb.c`，**实验三分支不受影响**
  （`wsn_drivers.h` 不 include 它，只在头部引脚表登记 GPIO8）。
- **探针 A 结果**：`scons -j8` 0 warning / 0 error；`probe_a.py --compare` PASS，
  静态 RAM（nm b/B/d/D）80578→80639 B（**+61 B**，预算 256）；
  线程创建 4 / 静态 IPC 10 / 动态分配 0 / 导出 10 全部不变；
  `dram0_0_seg 451264/452112 = 99.81%`；`rtthread.bin` 957792 B。
- **待现场（探针 B/C，用户烧录后）**：`wmode probe` 看退避状态；`list_thread` / `free` /
  `list mq` 看栈水位与堆；关手机热点走完 1/2/4/8/16 s 序列；退避中敲 `wmode ap`；
  AP↔STA 切 10 次；手机连热点看 RGB 红→绿→蓝。

## 九、实验四编程练习 (4) 自由扩展实现（2026-11-17）

原题建议"AP 设备列表 / RSSI 上报 / 多热点自动选择"。**第三项在单凭证模型下不成立**：
`wifi_cfg.h` 宏写死一个 SSID+密码、`cfg_store` 只存一条，候选集为空；
若强行实现需改 NVS schema + 配网流程（300–500 行），与实验设计冲突。
故替换为**低功耗管理**，并把前两项做成"可观测性"，三项共同覆盖"状态可见 + 能耗可控"。

- **(a) AP 设备列表 + 事件计数交叉校验**：`wifi_drv_ap_get_clients()` 封装
  `esp_wifi_ap_get_sta_list()`，`wifi_client_t`（`mac[6]` + `rssi`）不暴露 IDF 类型；
  `wmode status` 在 AP/NEXT 下打印 `events=N, sta_list.num=M` 与每条 MAC/RSSI，
  两者不等时打印 `MISMATCH (event lost?)`——**事件计数与真实关联表互为校验**。
  列表用栈上局部数组（4×8=32 B），`wifi_sta_list_t`（约 124 B）留在驱动函数栈内，
  **静态区零增长**（DRAM 仅剩 112 B）。
- **(b) STA RSSI 上报**：`wifi_drv_sta_get_rssi()` 封装 `esp_wifi_sta_get_rssi()`；
  `wifi_app_poll()` 每 2 s 采样一次，`rgb_show_rssi()` 用**绿色亮度**表示强度：
  ≥-50 dBm 满亮（30）、-50~-90 线性衰减、≤-90 用下限亮度 3、未连接熄灭；
  亮度变化 <2 级不刷新（RSSI 抖动 ±3 dB 不闪）。`wmode status` 同时打印数值。
- **(c) 低功耗管理（WiFi modem sleep，仅 STA）**：
  `wifi_drv_set_ps()/get_ps()/apply_ps()` 封装 `esp_wifi_set_ps()` / `esp_wifi_get_ps()`，
  等级与 IDF `wifi_ps_type_t` 一一对应（0=none 1=min 2=max）；
  新增 `wmode ps [none|min|max]`（无参=查询），打印 `request/ret/readback` 三段，
  **readback 是 `esp_wifi_get_ps()` 实际生效值**，不是"调了就当成功"。
  AP 模式直接拒绝（`esp_wifi_set_ps` 对 AP 无效）。
  **时序坑**：上电 `wifi_drv_init()` 时 esp_wifi 可能未就绪（`0x3001`），
  等级会先记住、在 `STA_CONNECTED` 事件后自动补发一次。
  原 init 里写死的 `esp_wifi_set_ps(WIFI_PS_NONE)` 已改为走该接口，默认等级仍是 NONE
  （否则 `wmode ps min` 会被下次 init 覆盖）。

- **为什么走 `esp_wifi_*` 而不是 `rt_wlan_set_powersave()`**：框架侧
  `rt_wlan_set_powersave()` → `ops->wlan_set_powersave` → BSP `drv_wlan_set_powersave()`
  是**空壳**（`drivers/drv_wifi.c:625`，与坑 49 同款），调用只会返回 RT_EOK 而无效果。
  填它需再动 `drivers/`（铁律 4 要求单独授权），故本次按文件内既有惯例
  （`wifi_drv.c` 本就直调 `esp_wifi_set_ps/get_mac`）在应用封装层实现；
  `drv_wlan_get_rssi()`（620 行）同样是空壳，留作后续授权后补齐。
- **验证（本轮）**：`scons -j8` 0 warning / 0 error；
  `dram0_0_seg 452000/452112 = 99.98%`（**新增静态 12 B 被对齐空隙吸收，余量仍 112 B**）；
  `rtthread.bin 975680 B`（factory 93.05%，余量 72,896 B）；
  `text 787574 / data 188004 / bss 1153342`；
  `check_kb.py=0`、`gen_msh_doc.py --check=0`、`probe_a.py PASS`（命令仍 10 条）。
- **待现场**：AP 下 `wmode status` 看列表与交叉校验；STA 下看 RGB 亮度随距离变化；
  `wmode ps min/max/none` 看 readback 与 ping 延迟变化（**电流数据待硬件实测**）。
