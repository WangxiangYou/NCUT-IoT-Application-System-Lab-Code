#ifndef LWIP_ERR_H
#define LWIP_ERR_H

#include <rtdef.h>

/* 映射 RT-Thread 错误码到 LWIP 错误码 */
#define ERR_OK 0
#define ERR_MEM -1
#define ERR_BUF -2
/* ... 其他需要的错误码 */

typedef s8_t err_t;

#endif