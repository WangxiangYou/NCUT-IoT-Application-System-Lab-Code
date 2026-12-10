#include <stdlib.h>

// 全局数据指针
void *g_scan = NULL;
void *g_chm = NULL;
void *g_ic_ptr = NULL;
void *g_hmac_cnt_ptr = NULL;
void *g_tx_cacheq_ptr = NULL;
void *g_itwt_fid = NULL;

// net80211 函数表（空结构体占位）
struct net80211_funcs {
    int dummy;
} net80211_funcs = {0};

// 回调函数指针
void (*sta_rxcb)(void *, void *) = NULL;
void (*mesh_rxcb)(void *, void *) = NULL;

// 网络栈释放函数
void s_netstack_free(void *ptr) {
    free(ptr);
}

// ROM 版本查询
/* [FIX-ROOT] net80211 固件版本：
 * 原实现返回 0（NULL），而 net80211_funcs_init 将返回值作为字符串传给
 * net80211_printf("%s") → ROM strlen(NULL) → Load fault（MEPC=0x40031c8a，
 * 崩溃前打印 "pp rom version" 之后的确定性崩溃，README 第 24 节）。
 * 返回有效版本字符串（与 pp 固件版本一致，仅用于显示）。 */
const char *esp_net80211_rom_version_get(void)
{
    return "5b8dcfa";
}