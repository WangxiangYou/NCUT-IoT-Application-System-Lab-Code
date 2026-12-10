/*
 * SPDX-FileCopyrightText: 2026 RT-Thread ESP32-C6 WiFi 移植
 *
 * 第162轮：mbedtls 非对齐内存读写补齐（原位于 blink_main.c 的桩函数）。
 *
 * 背景：ESP-IDF v5.2.1 的 mbedtls 启用 MBEDTLS_HAVE_UNALIGNED_ACCESS 相关路径时，
 * 部分代码引用 mbedtls_get/put_unaligned_uint16/32/64（mbedtls/library 的
 * unaligned 访问辅助函数），而本工程使用的 mbedtls 版本未提供这些符号——
 * 补充实现（用 memcpy 保证任意对齐安全）。
 */
#include <stdint.h>
#include <string.h>

uint16_t mbedtls_get_unaligned_uint16(const void *p)
{
    uint16_t r;
    memcpy(&r, p, sizeof(r));
    return r;
}

void mbedtls_put_unaligned_uint16(void *p, uint16_t x)
{
    memcpy(p, &x, sizeof(x));
}

uint32_t mbedtls_get_unaligned_uint32(const void *p)
{
    uint32_t r;
    memcpy(&r, p, sizeof(r));
    return r;
}

void mbedtls_put_unaligned_uint32(void *p, uint32_t x)
{
    memcpy(p, &x, sizeof(x));
}

uint64_t mbedtls_get_unaligned_uint64(const void *p)
{
    uint64_t r;
    memcpy(&r, p, sizeof(r));
    return r;
}

void mbedtls_put_unaligned_uint64(void *p, uint64_t x)
{
    memcpy(p, &x, sizeof(x));
}
