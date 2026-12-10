/*****************************************************************************
 *  配网凭证持久化 —— 头文件
 *
 *  用 ESP-IDF 的 NVS(非易失存储)把配网拿到的 SSID/密码写进 flash 的 nvs 分区,
 *  断电不丢; 下次上电可直接用上次的凭证连网。
 *
 *  为什么用 NVS 而不是文件系统:
 *    本 BSP 没启用 DFS/文件系统, 而且凭证只有两个短字符串, NVS 的键值模型正好,
 *    写入是原子的、带校验, 不会因为掉电写坏。
 *****************************************************************************/
#ifndef __CFG_STORE_H__
#define __CFG_STORE_H__

#include <rtthread.h>

#define CFG_SSID_MAX   33      /* 32 + 结尾 0 */
#define CFG_PWD_MAX    65      /* 64 + 结尾 0 */

/* 保存一组凭证(覆盖写)。pwd 传 NULL 表示开放热点 */
rt_err_t cfg_store_save(const char *ssid, const char *pwd);

/* 读取凭证。返回 -RT_EEMPTY 表示还没存过 */
rt_err_t cfg_store_load(char *ssid, rt_size_t ssid_len,
                        char *pwd, rt_size_t pwd_len);

/* 清空凭证 */
rt_err_t cfg_store_clear(void);

/* 是否已存过凭证 */
rt_bool_t cfg_store_exist(void);

#endif /* __CFG_STORE_H__ */
