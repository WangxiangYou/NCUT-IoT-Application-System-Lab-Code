#ifndef __DRV_SOFTI2C_H__
#define __DRV_SOFTI2C_H__


#include <rtconfig.h>


#define BSP_I2C1_SCL_PIN 11
#define BSP_I2C1_SDA_PIN 10


#ifdef RT_USING_I2C  
     int rt_soft_i2c_init(void);                                        
#endif

#endif
 