#ifndef __ESP_LWIP_IP_ADDR_H__
#define __ESP_LWIP_IP_ADDR_H__

#include <stdint.h>

/* 直接定义 ESP-IDF WiFi 需要的类型（不依赖任何 lwip 头文件）*/

typedef struct {
  uint32_t addr;
} ip4_addr_t;

typedef struct {
  uint32_t addr[4];
} ip6_addr_t;

/* ESP-IDF 期望的联合体类型 */
typedef struct {
  union {
    ip6_addr_t ip6;
    ip4_addr_t ip4;
  } u_addr;
  uint8_t type;
} ip_addr_t;

/* 常量定义 */
#define IPADDR_TYPE_V4 0
#define IPADDR_TYPE_V6 6
#define IP4_ADDR_ANY ((ip4_addr_t *)0)
#define IP6_ADDR_ANY ((ip6_addr_t *)0)

#endif