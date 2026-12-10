/*
 * SPDX-FileCopyrightText: 2015-2022 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdbool.h>
#include "esp_attr.h"
#include "esp_private/regi2c_ctrl.h"
#include "esp_private/sar_periph_ctrl.h"
#include "esp_private/sar_periph_ctrl.h"
#include "freertos/FreeRTOS.h"


/*
 * This file is used to override the hooks provided by the PHY lib for some system features.
 * Call phy_override() so that this file will be linked.
 */

static bool s_wifi_adc_xpd_flag;
static bool s_wifi_pwdet_xpd_flag;
static bool s_wifi_tsens_xpd_flag;

void include_esp_phy_override(void)
{
    /* When this empty function is called, all functions below will be linked. */
}

/* Coordinate ADC power with other modules. */
// It seems that it is only required on ESP32, but we still compile it for all chips, in case it is
// called by PHY unexpectedly.
void set_xpd_sar(bool en)
{
    if (s_wifi_adc_xpd_flag == en) {
        /* ignore repeated calls to set_xpd_sar when the state is already correct */
        return;
    }

    s_wifi_adc_xpd_flag = en;
    if (en) {
        sar_periph_ctrl_pwdet_power_acquire();
    } else {
        sar_periph_ctrl_pwdet_power_release();
    }
}

//add spinlock protection
IRAM_ATTR void phy_i2c_enter_critical(void)
{
    regi2c_enter_critical();
}

IRAM_ATTR void phy_i2c_exit_critical(void)
{
    regi2c_exit_critical();
}

void phy_set_pwdet_power(bool en)
{
    if (s_wifi_pwdet_xpd_flag == en) {
        /* ignore repeated calls to phy_set_pwdet_power when the state is already correct */
        return;
    }

    s_wifi_pwdet_xpd_flag = en;
    if (en) {
        sar_periph_ctrl_pwdet_power_acquire();
    } else {
        sar_periph_ctrl_pwdet_power_release();
    }
}

/* 移植注：ESP32-C6 的温度传感器驱动 API 与 phy_override.c 参考版本不同
   （C6 无 temperature_sensor_power_acquire/temp_sensor_get_raw_value），
   phy_set_tsens_power/phy_get_tsens_value 依赖缺失符号会导致链接失败。
   tsens 电源协调不影响 WiFi 扫描/连接核心功能，本移植移除这两个函数。 */
