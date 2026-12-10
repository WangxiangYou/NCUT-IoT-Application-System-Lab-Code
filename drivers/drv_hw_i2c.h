#ifndef __DRV_I2C_H__
#define __DRV_I2C_H__

#include <rtthread.h>
#include <rtdevice.h>
#include <rtconfig.h>
#include "sdkconfig.h"

#define I2C_MASTER_SCL_IO GPIO_NUM_19               /*!< gpio number for I2C master clock */
#define I2C_MASTER_SDA_IO GPIO_NUM_18               /*!< gpio number for I2C master data  */
#define I2C_MASTER_NUM I2C_NUM_0

#ifdef RT_USING_I2C
int rt_hw_I2c_init(void);
#endif

#endif /* __DRV_I2C_H__ */