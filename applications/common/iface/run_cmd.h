/*****************************************************************************
 *  运行接口 —— msh 命令
 *
 *  一、先说清楚本层做不到什么
 *  RT-Thread 的 msh 命令表是**链接期符号表**（__fsym_<name>，由
 *  MSH_CMD_EXPORT 宏静态生成），运行期无法追加。所以本层不能提供
 *  "cmd_register()" 这种动态注册函数——提供了也是假的。
 *  命令仍然只能在各组件内部用 MSH_CMD_EXPORT 声明。
 *
 *  二、那这一层提供什么
 *  提供**命名规约**，解决实际发生过的问题：
 *  - 官方 dev_wlan_cmd.c 已占用 `wifi`，自建命令必须叫 `wmode`；
 *  - 实验二自建 `sensor`/`servo`，与 exp3_cmd.c 同名，同时装配会静默合并。
 *  规约：命令名 = <组件前缀>_<动作>，官方已有的裸名一律不加前缀地让出去。
 *  前缀由本头集中登记，装配时人眼可查重。
 *
 *  三、为什么不做"命令分发器"
 *  分发器会让每个命令多一层间接与一张表，只省下 MSH_CMD_EXPORT 一行，
 *  不划算；而且会掩盖"命令名即符号名"这个必须让人看见的事实。
 *****************************************************************************/
#ifndef __RUN_CMD_H__
#define __RUN_CMD_H__

#include <rtthread.h>

/* 已登记的命令前缀。新增组件时在此追加，并在提交前用
 * nm rtthread.elf | grep __fsym_ 核对没有重名。 */
#define CMD_PFX_SENSOR      "sensor"
#define CMD_PFX_ACTUATOR    "actuator"
#define CMD_PFX_NET         "net"
#define CMD_PFX_INDICATOR   "ind"
#define CMD_PFX_LOG         "log"
#define CMD_PFX_TASK        "task"
#define CMD_PFX_IPC         "ipc"
#define CMD_PFX_MQTT        "mqtt"

/* 官方已占用的裸名，禁止再用（登记在此，避免反复踩）：
 *   wifi      dev_wlan_cmd.c
 *   ifconfig  net 组件
 *   help/list/ps/free/date/version/reboot ...  FinSH 内置
 */

#endif /* __RUN_CMD_H__ */
