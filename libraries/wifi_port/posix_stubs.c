/*
 * SPDX-FileCopyrightText: 2026 RT-Thread ESP32-C6 WiFi 移植
 *
 * 第162轮：POSIX 文件系统弱符号桩（原位于 blink_main.c 的桩函数）。
 *
 * 背景：WiFi 库（wpa_supplicant / esp_netif / lwip 等）可能引用 mkdir/opendir/
 * readdir/rewinddir/closedir/rmdir 等 POSIX 文件系统符号，而本工程未启用
 * DFS/文件系统——提供 weak 兜底桩防止链接错误。若后续启用 RT-Thread DFS
 * 或 newlib 提供了强符号，weak 定义自动被覆盖。
 */
#include <rtthread.h>

__attribute__((weak)) int mkdir(const char *path, int mode)
{
    (void)path;
    (void)mode;
    return -1;
}

__attribute__((weak)) void *opendir(const char *name)
{
    (void)name;
    return RT_NULL;
}

__attribute__((weak)) void *readdir(void *d)
{
    (void)d;
    return RT_NULL;
}

__attribute__((weak)) void rewinddir(void *d)
{
    (void)d;
}

__attribute__((weak)) int closedir(void *d)
{
    (void)d;
    return -1;
}

__attribute__((weak)) int rmdir(const char *path)
{
    (void)path;
    return -1;
}
