# 归档：2026-11-21 组件化重构前的 WiFi 实现

**这里的代码不参与任何构建。** `applications/SConscript` 中没有任何分支
引用本目录；打开 `using_app_IoT_wsn_04_WiFi=1` 会直接抛异常并指向这里。

## 为什么归档而不是删除

这套实现是**唯一在现场验证过能连上 ThingsCloud 的版本**的组成部分。
新的组件化固件虽然逐行搬移了协议栈，但改了三处接口（发送、收帧注册、L3 注入），
在用户烧录确认之前，这里就是唯一可回滚的参照。

确认新固件能正常上云之后，本目录可以整体删除。

## 文件清单与去向

| 归档文件 | 原职责 | 现在由谁承担 |
|---|---|---|
| `wifi_if.c/.h` | STA 门面（实际以 AP 为默认启动） | `components/net_sta` + `iface/dev_net.h` |
| `wifi_drv.c/.h` | `rt_wlan` 封装 + 事件回调 | 并入 `components/net_sta` / `net_ap` |
| `wifi_app.c/.h` | 783 行：三模式状态机 / 配网 / RGB / PS / RSSI / `wmode` | 拆到 `net_sta`、`net_ap`、`net_prov`、`indicator_rgb` |
| `wifi_mgr.c/.h` | wifi_mgr 线程 + 命令邮箱 + 事件位图 | 各 net 组件自带的 worker（经 `run_task`） |
| `cfg_store.c/.h` | NVS 凭证 | 已取消：凭证只走 `net_open()` 参数 |
| `ap_dhcpd.c` | AP 侧帧级 DHCP/ARP 服务器 | `components/net_ap`（线程改堆分配，去掉固件符号观测） |
| `net_httpd.c/.h`、`net_dhcpd.h` | 配网 HTTP 表单 | `components/net_prov` |
| `wifi_if_print_stub.c` | 打印锁桩（补 `s_print_mtx`） | 已取消：`run_log` 自带锁 |
| `wifi_if_rgb_stub.c` | RGB 空实现 | 已取消：不装配 `indicator_rgb` 就不引用 |
| `IoT_wsn_05/mqtt_main.c` | 1294 行：协议栈 + 业务 + main | 协议进 `components/mqtt_client`，业务进 `app_main.c`（约 280 行） |

## 恢复方式（仅在需要回滚时）

1. 把需要的文件移回原路径（表中"归档文件"列为准）；
2. 恢复 `applications/SConscript` 中实验五分支的 12 项 `src`；
3. 恢复 `wsn_drivers.h` 里的 `#include "wifi_if.h"`。

注意第 2 步必须同时移除 `components.list` 里的 `net_port` / `net_sta` /
`mqtt_client`——两组实现争夺同一个 `sta_netif_rx`，共存必冲突。
