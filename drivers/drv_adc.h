#ifndef __DRV_ADC_H__
#define __DRV_ADC_H__

#include <rtconfig.h>
#include "drivers/adc.h"
#include "esp_adc/adc_oneshot.h"  // "esp_adc/adc_oneshot.h"
#include "hal/adc_hal.h"
#include "sdkconfig.h"
#include "esp_err.h"
#ifdef RT_USING_ADC
struct esp32_adc //
{
    struct rt_adc_device _adc;
    adc_oneshot_unit_handle_t rt_adc1_handle; //
    rt_int16_t vref;
    rt_uint8_t resolution;
};
int rt_hw_adc_init(void);
extern struct esp32_adc rt_esp32_adc;
#endif

#endif /* __DRV_ADC_H__ */