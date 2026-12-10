# msh_doc · MSH 命令文档

本目录是 TDY_C6 工程 msh 命令的**唯一文档位置**。

| 文件 | 作用 | 谁来改 |
|---|---|---|
| `MSH命令手册.md` | 命令手册正文。含 AUTO 区块（自动生成）+ 详解章节（人工维护） | AUTO 区块由脚本写；详解章节人工写 |
| `gen_msh_doc.py` | 扫描源码 / SConscript / ELF，重写 AUTO 区块并做一致性校验 | 不用改 |
| `README.md` | 本说明 | 不用改 |

## 什么时候必须跑

**只要新增、删除、改名或修改了任何 `MSH_CMD_EXPORT` / `MSH_CMD_EXPORT_ALIAS`，就必须跑一次：**

```bash
cd Z:/home/rtt/rt-thread-5.2.1/bsp/A__TDY_C6_master
python msh_doc/gen_msh_doc.py
```

交付前只校验不写文件：

```bash
python msh_doc/gen_msh_doc.py --check
```

## 脚本做了什么

1. 扫描 `applications/**/*.c`，提取所有 `MSH_CMD_EXPORT` / `MSH_CMD_EXPORT_ALIAS` 的命令名、说明、源文件行号，以及函数体里出现的 `usage:` 文案；
2. 解析 `applications/SConscript`，找出**当前唯一为 1** 的 `using_app_xxx` 开关，算出这个固件真正参与编译的 `.c` 集合，据此判断每条命令是否属于"本固件"；
3. 读 `rtthread.elf` 里的 `__fsym_<name>` 符号，作为命令是否真的编进固件的**硬证据**；
4. 只重写手册里 `<!-- AUTO:BEGIN xxx -->` 与 `<!-- AUTO:END xxx -->` 之间的内容，人工写的详解一个字都不碰；
5. 校验：本固件的每条命令，手册里都必须有对应的 `#### <命令> · 标题` 详解小节；缺一条就退出码 1 并列出清单。

## 可选参数

| 参数 | 作用 |
|---|---|
| `--check` | 只校验不写文件。会额外检查 AUTO 区块是否已过期（改了命令没重跑脚本） |
| `--doc <路径>` | 换一份文档做生成/校验（自测或备份对比时用） |

## 退出码

| 码 | 含义 | 处理 |
|---|---|---|
| 0 | 全部一致 | 无 |
| 1 | 有命令缺少详解章节 / 文档残留已删除的命令 / AUTO 区块过期 | 按提示补写、删除或重跑脚本 |
| 2 | 找不到手册、SConscript 或 AUTO 标记；或没有写权限 | 检查文件路径与标记；按提示把临时目录里的成品覆盖回去 |

## 没有写权限时

某些受限终端（只读挂载、受限令牌）无法写本工程目录。**首选改在 WSL 里跑**（`Z:` 就是 WSL 根，
同一份文件）：

```bash
wsl -d Ubuntu-RTT-C6 -- bash -lc "cd /home/rtt/rt-thread-5.2.1/bsp/A__TDY_C6_master && python3 msh_doc/gen_msh_doc.py"
```

实在跑不了时脚本会捕获 `PermissionError`，把最新内容写到系统临时目录并打印路径，
用有写权限的编辑器覆盖回 `MSH命令手册.md` 即可。

## 注意

- **不要手改 AUTO 区块**，下次运行会被覆盖。
- 手册里的命令名以 `MSH_CMD_EXPORT(func, desc)` 的 `func` 为准，不是 usage 文案里的写法。
- 官方框架已占用 `wifi`，实验四的命令叫 `wmode`，改名前先看手册第 6 节。
