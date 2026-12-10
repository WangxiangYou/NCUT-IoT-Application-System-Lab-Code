/* wifi_port/syscalls.c */
#include <reent.h>
#include <sys/stat.h>
#include <string.h>   /* 解决 memset 警告 */
#include <rtthread.h>

/* 仅保留 _write_r：将 newlib stdout/stderr 重定向到 RT-Thread 控制台 */
// _ssize_t _write_r(struct _reent *ptr, int fd, const void *buf, size_t nbytes)
// {
//     if ((fd == 1 || fd == 2) && buf && nbytes > 0) {
//         rt_device_t dev = rt_console_get_device();
//         if (dev) {
//             rt_device_write(dev, 0, buf, nbytes);
//             return nbytes;
//         }
//     }
//     ptr->_errno = ENOSYS;
//     return -1;
// }