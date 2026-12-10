#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "BMP280.h"
#include "ssd1306.h"
#include "drv_hwtimer.h"
struct rt_hwtimer_device *timer = RT_NULL;
struct rt_device_pwm *pwm = RT_NULL;
struct rt_adc_device *adc = RT_NULL;
struct rt_i2c_bus_device *i2cbus = RT_NULL;
int pulse = 100000;
void main(void)
{

    /*SPI_TEST Send*/

    //  rt_ssd1306_init();

    /*SPI_TEST Send And Write*/

    // BMP_main();

    /*HWTIMER_TEST*/

    // rt_pin_mode(10,PIN_MODE_OUTPUT);
    // timer=(struct rt_hwtimer_device *)rt_device_find("hwtimer");
    // timer->ops->init(timer,1);
    // timer->ops->start(timer,50,HWTIMER_MODE_PERIOD);

    /*PWM_TEST*/

    // pwm = (struct rt_device_pwm *)rt_device_find("pwm");
    // rt_pwm_set_period(pwm, 0, 1000000);
    // rt_pwm_set_pulse(pwm, 0, pulse);
    // rt_pwm_enable(pwm, 0);
    // while (1)
    // {
    //     while (pulse < 1000000)
    //     {
    //         rt_pwm_set_pulse(pwm, 0, pulse);
    //         rt_thread_mdelay(1);
    //         pulse += 2500;
    //     }
    //     while (pulse > 2500)
    //     {
    //         rt_pwm_set_pulse(pwm, 0, pulse);
    //         rt_thread_mdelay(1);
    //         pulse -= 2500;
    //     }
    // }

    /* ADC_TEST  */

    // while (1)
    // {
    //     rt_uint32_t value;
    //     adc = (struct rt_adc_device *)rt_device_find("adc");
    //     rt_adc_enable(adc, 0);
    //     value = rt_adc_read(adc, 0);
    //     rt_kprintf("adc value is %d\n", (int)value);
    //     rt_thread_mdelay(1000);
    // }

    /*I2C_TEST*/

    // uint8_t addr = 0x38;
    // uint8_t aht10_init[3] = {0xE1, 0x08, 0x00};
    // uint8_t aht10_measure[3] = {0xAC, 0x33, 0x00};
    // uint8_t data[6];
    // uint32_t raw_data[3] = {0, 0, 0};
    // i2cbus = (struct rt_i2c_bus_device *)rt_device_find("i2c0");
    // rt_i2c_master_send(i2cbus, addr, RT_I2C_WR, aht10_init, 3);
    // while (1)
    // {
    //     rt_i2c_master_send(i2cbus, addr, RT_I2C_WR, aht10_measure, 3);
    //     rt_thread_mdelay(1000);
    //     rt_i2c_master_recv(i2cbus, addr, RT_I2C_RD, data, 6);
    //     for (int i = 0; i < 6; i++)
    //     {
    //         ESP_LOGI("AHT", "data [%d] : %02x", i, data[i]);
    //     }
    //     raw_data[0] = data[0];
    //     raw_data[1] = (((uint32_t)(data[1]) << 12)) | (((uint32_t)data[2]) << 4) | ((data[3] & 0xF0) >> 4);
    //     raw_data[2] = ((uint32_t)(data[3] & 0x0F) << 16) | ((uint16_t)data[4] << 8) | data[5];
    //     ESP_LOGI("Measure:", "[t:%f: h: %f]", ((float)raw_data[2] * 200 / 0x100000) - 50, ((float)raw_data[1] / 0x100000) * 100);
    // }
}
