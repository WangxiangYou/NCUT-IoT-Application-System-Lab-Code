# 探针 A · 编译期/静态基线报告

> 生成：2026-11-14　|　基线提交：`95f1f8d`　|　源码状态：**编程练习尚未开始改动**
> 工具：`kb/tools/probe_a.py`　|　数据：`kb/tools/probe_a_baseline.json`
> **A 类探针不需要烧录、不需要串口日志**；B/C 类是否进行由用户看完本报告后决定。

---

## 一、这次做了什么

1. 编译确认 `scons -j8` 干净（源码与产物一致，`up to date`）。
2. 采集 ELF 与源码的可对比指标，固化为机器可读基线。
3. 把探针写成可重复脚本：**改完任何一批代码后跑一次 `--compare`，自动给出增量与 PASS/FAIL**。
4. 做了负向验证：篡改基线里的线程创建计数 → 脚本正确报 FAIL 并退出 1；恢复 → PASS。

**本轮没有修改任何 `.c` / `.h`，没有新增线程、IPC、命令或驱动。**

## 二、基线数据

| 指标 | 值 |
|---|---|
| git HEAD | `95f1f8d` |
| `scons -j8` | rc=0，**0 warning / 0 error**，up to date |
| `text` | 773288 B |
| `data` | 182236 B |
| `bss` | 1087244 B |
| `dec` | 2042768 B (`0x1f2b90`) |
| `rtthread.bin` | 955632 B，2026-11-13 21:21:32 |
| `dram0_0_seg` | 451232 / 452112 = **99.81 %**（来自上次完整链接日志；本次增量构建未输出段表） |
| `size -A` DRAM 片断 | `.dram0.data` 19884 B、`.dram0.bss` 42912 B、`.dram0.dummy` 117248 B |
| 线程创建调用 `rt_thread_create/init` | **4** |
| 静态 IPC 对象 `rt_*_init` | **10** |
| 动态分配 `rt_malloc/calloc/realloc/free` | **0** |
| `MSH_CMD_EXPORT*` 导出 | **10** |
| ELF `__fsym_*` 命令总数 | **35**（10 自有 + 25 官方/框架） |
| `check_kb.py` | 退出 0 |
| `gen_msh_doc.py --check` | 退出 0 |

最大的静态符号（`nm -S --size-sort`，用于确认新增变量不会落进栈）：
`_timer_thread_stack` 8192 B、`s_early_heap` 4096 B、`g_cnxMgr` 5080 B、
`s_dhcpd_tx_stack` 3072 B（AP DHCP 发送线程的静态栈，坑 45 修复后只建一次）。

## 三、`--compare` 的硬判据（改代码后自动检查）

| 判据 | 阈值 | 目的 |
|---|---|---|
| 编译 | 0 warning / 0 error / rc=0 | 基本交付门槛 |
| `check_kb.py` + `gen_msh_doc.py --check` | 都为 0 | 知识库/命令手册与源码同步 |
| 线程创建调用数 | **不得增加** | 证明方案没有引入新线程 |
| 静态 IPC `rt_*_init` 数 | **不得增加** | 证明没有引入新内核对象 |
| `MSH_CMD_EXPORT` 数 | **不得变化** | `wmode reset` 只是子命令，不应新增导出 |
| `data + bss` 增量 | **≤ 256 B** | 静态 RAM 余量约 880 B，留足余量 |
| 新增符号类型 | 必须是 `b/B/d/D/t/T/r/R` | 确认落在静态区/代码区，不是异常段 |
| 新增/消失符号 | 全部列出供人工核对 | 定位新增状态变量的实际大小与段 |

任一不满足 → 打印 `!` 原因并退出 1。

## 四、怎么重跑

```bash
# 每批代码改完、编译通过后：
wsl -d Ubuntu-RTT-C6 -- bash -lc 'cd /home/rtt/rt-thread-5.2.1/bsp/A__TDY_C6_master && python3 kb/tools/probe_a.py'

# 只想看当前状态、跳过 scons：
python3 kb/tools/probe_a.py --no-build

# 输出 Markdown 摘要到文件：
python3 kb/tools/probe_a.py --report /tmp/probe_a.md

# 若要重设基线（例如决定以某批改动为新起点）：
python3 kb/tools/probe_a.py --save-baseline
```

脚本必须在 WSL 内跑（工具链 `/home/rtt/riscv32-esp-elf/bin/`，Windows 侧 shell 无写权限）。

## 五、结论与待决定

- **当前状态 PASS**：工程干净、文档一致、没有新增线程/对象，静态内存与上次构建完全一致。
- 探针 A 已经把"会不会因为复杂线程机制把内存搞崩"里**能在编译期回答的部分**全部固化了：改完后 `data+bss` 增量、线程/IPC 数量、新增符号段位都会自动对比。
- **A 回答不了的**仍然是运行时两项：`wifi_mgr` 2048 B 栈水位、以及连续 5 次重连后堆是否回落——这两项属于探针 B/C，需要烧录后 `list_thread` / `free` 与压力日志。
- 按用户要求，**B/C 是否进行，等看完本报告再决定**；本轮到此为止。

> 若决定不做 B/C：仍建议每批代码改完跑一次 `probe_a.py`，它零成本、不需要硬件，能挡住绝大多数"悄悄多开一个线程/多一段静态数组"的回归。
