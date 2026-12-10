/*****************************************************************************
 *  配网凭证持久化 —— 实现文件(基于 ESP-IDF NVS)
 *
 *  NVS 分区在 partition-table.bin 里已经有了(nvs, 24KB @0x9000),
 *  而且 drivers/drv_wifi.c 初始化 WiFi 时已经调过 nvs_flash_init(),
 *  所以这里直接 nvs_open 即可, 不需要重复初始化。
 *****************************************************************************/
#include <rtthread.h>
#include <string.h>

#include "nvs_flash.h"
#include "nvs.h"

#include "cfg_store.h"

#define CFG_NAMESPACE   "wifi_cfg"
#define CFG_KEY_SSID    "ssid"
#define CFG_KEY_PWD     "pwd"

static rt_bool_t s_nvs_ready = RT_FALSE;

/* 惰性打开 NVS: 第一次用时才初始化, 避免拖慢上电 */
static rt_err_t nvs_ensure(void)
{
    esp_err_t err;

    if (s_nvs_ready)
    {
        return RT_EOK;
    }

    /* 若 WiFi 驱动已初始化过, 这里会返回 ESP_OK; 未初始化时补一次。
     * ESP_ERR_NVS_NO_FREE_PAGES / NEW_VERSION_FOUND 属于分区被写坏,
     * 这里只报错不自动擦除, 免得误删别人的数据。 */
    err = nvs_flash_init();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE)
    {
        rt_kprintf("[CFG ] nvs_flash_init failed: 0x%x\r\n", (unsigned)err);
        return -RT_ERROR;
    }

    s_nvs_ready = RT_TRUE;
    return RT_EOK;
}

rt_err_t cfg_store_save(const char *ssid, const char *pwd)
{
    nvs_handle_t h;
    esp_err_t    err;

    if (ssid == RT_NULL || ssid[0] == 0)
    {
        return -RT_EINVAL;
    }
    if (nvs_ensure() != RT_EOK)
    {
        return -RT_ERROR;
    }

    err = nvs_open(CFG_NAMESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK)
    {
        rt_kprintf("[CFG ] nvs_open failed: 0x%x\r\n", (unsigned)err);
        return -RT_ERROR;
    }

    err = nvs_set_str(h, CFG_KEY_SSID, ssid);
    if (err == ESP_OK)
    {
        err = nvs_set_str(h, CFG_KEY_PWD, (pwd != RT_NULL) ? pwd : "");
    }
    if (err == ESP_OK)
    {
        err = nvs_commit(h);      /* 真正落盘 */
    }
    nvs_close(h);

    if (err != ESP_OK)
    {
        rt_kprintf("[CFG ] save failed: 0x%x\r\n", (unsigned)err);
        return -RT_ERROR;
    }

    rt_kprintf("[CFG ] saved to NVS: ssid=\"%s\"\r\n", ssid);
    return RT_EOK;
}

rt_err_t cfg_store_load(char *ssid, rt_size_t ssid_len,
                        char *pwd, rt_size_t pwd_len)
{
    nvs_handle_t h;
    esp_err_t    err;
    size_t       need;

    if (ssid == RT_NULL || pwd == RT_NULL)
    {
        return -RT_EINVAL;
    }
    if (nvs_ensure() != RT_EOK)
    {
        return -RT_ERROR;
    }

    err = nvs_open(CFG_NAMESPACE, NVS_READONLY, &h);
    if (err != ESP_OK)
    {
        return -RT_EEMPTY;        /* 命名空间还没建过 = 没存过 */
    }

    need = ssid_len;
    err  = nvs_get_str(h, CFG_KEY_SSID, ssid, &need);
    if (err != ESP_OK)
    {
        nvs_close(h);
        return -RT_EEMPTY;
    }

    need = pwd_len;
    if (nvs_get_str(h, CFG_KEY_PWD, pwd, &need) != ESP_OK)
    {
        pwd[0] = 0;
    }

    nvs_close(h);
    return RT_EOK;
}

rt_err_t cfg_store_clear(void)
{
    nvs_handle_t h;
    esp_err_t    err;

    if (nvs_ensure() != RT_EOK)
    {
        return -RT_ERROR;
    }

    err = nvs_open(CFG_NAMESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK)
    {
        return -RT_ERROR;
    }
    err = nvs_erase_all(h);
    if (err == ESP_OK)
    {
        err = nvs_commit(h);
    }
    nvs_close(h);

    return (err == ESP_OK) ? RT_EOK : -RT_ERROR;
}

rt_bool_t cfg_store_exist(void)
{
    char ssid[CFG_SSID_MAX];
    char pwd[CFG_PWD_MAX];

    return (cfg_store_load(ssid, sizeof(ssid), pwd, sizeof(pwd)) == RT_EOK
            && ssid[0] != 0) ? RT_TRUE : RT_FALSE;
}
