/* wifi_port/newlib_stubs.c */
#include <reent.h>
#include <sys/errno.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/lock.h>
#include <string.h>
#include <rtthread.h>
#include <rthw.h>

static void set_reent_errno(struct _reent *ptr, int err)
{
    if (ptr) {
        ptr->_errno = err;
    }
}

/* ============================================================
 *  newlib 线程锁函数桩
 * ============================================================ */
static struct __lock s_lock_pool[32];
static int s_lock_pool_used;
static struct __lock s_fallback_lock;

static struct __lock *esp_lock_get(_lock_t *lock)
{
    struct __lock *item;

    if (!lock) {
        return RT_NULL;
    }

    if (*lock) {
        return *lock;
    }

    rt_base_t level = rt_hw_interrupt_disable();
    if (!*lock) {
        if (s_lock_pool_used < (int)(sizeof(s_lock_pool) / sizeof(s_lock_pool[0]))) {
            *lock = &s_lock_pool[s_lock_pool_used++];
        } else {
            *lock = &s_fallback_lock;
        }
        memset(*lock, 0, sizeof(**lock));
    }
    item = *lock;
    rt_hw_interrupt_enable(level);

    return item;
}

static void esp_lock_init(_lock_t *lock)
{
    if (lock) {
        *lock = RT_NULL;
    }
}

static void esp_lock_acquire(_lock_t *lock)
{
    struct __lock *item = esp_lock_get(lock);
    if (!item) {
        return;
    }

    if (item->reserved[0]++ == 0) {
        item->reserved[1] = (int)rt_hw_interrupt_disable();
    }
}

static int esp_lock_try_acquire(_lock_t *lock)
{
    esp_lock_acquire(lock);
    return 1;
}

static void esp_lock_release(_lock_t *lock)
{
    struct __lock *item;

    if (!lock || !*lock) {
        return;
    }

    item = *lock;
    if (item->reserved[0] <= 0) {
        return;
    }

    if (--item->reserved[0] == 0) {
        rt_hw_interrupt_enable((rt_base_t)item->reserved[1]);
    }
}

void _lock_acquire(_lock_t *lock) { esp_lock_acquire(lock); }
void _lock_release(_lock_t *lock) { esp_lock_release(lock); }
void _lock_acquire_recursive(_lock_t *lock) { esp_lock_acquire(lock); }
void _lock_release_recursive(_lock_t *lock) { esp_lock_release(lock); }
int _lock_try_acquire(_lock_t *lock) { return esp_lock_try_acquire(lock); }
int _lock_try_acquire_recursive(_lock_t *lock) { return esp_lock_try_acquire(lock); }
void _lock_close(_lock_t *lock) { esp_lock_init(lock); }
void _lock_close_recursive(_lock_t *lock) { esp_lock_init(lock); }
void _lock_init(_lock_t *lock) { esp_lock_init(lock); }
void _lock_init_recursive(_lock_t *lock) { esp_lock_init(lock); }

/* ============================================================
 *  文件 IO 桩函数
 * ============================================================ */
_ssize_t _read_r(struct _reent *ptr, int fd, void *buf, size_t cnt)
{
    (void)fd; (void)buf; (void)cnt;
    set_reent_errno(ptr, ENOSYS);
    return -1;
}

_ssize_t _write_r(struct _reent *ptr, int fd, const void *buf, size_t cnt)
{
    if ((fd == 1 || fd == 2) && buf && cnt > 0) {
        rt_device_t dev = rt_console_get_device();
        if (dev) {
            rt_device_write(dev, 0, buf, cnt);
            return cnt;
        }
    }
    set_reent_errno(ptr, ENOSYS);
    return -1;
}

int _close_r(struct _reent *ptr, int fd)
{
    (void)fd;
    set_reent_errno(ptr, ENOSYS);
    return -1;
}

_off_t _lseek_r(struct _reent *ptr, int fd, _off_t offset, int whence)
{
    (void)fd; (void)offset; (void)whence;
    set_reent_errno(ptr, ENOSYS);
    return -1;
}

int _fstat_r(struct _reent *ptr, int fd, struct stat *pstat)
{
    (void)fd;
    memset(pstat, 0, sizeof(*pstat));
    pstat->st_mode = S_IFCHR;
    return 0;
}

int _isatty_r(struct _reent *ptr, int fd)
{
    (void)ptr;
    return (fd <= 2) ? 1 : 0;
}

int _open_r(struct _reent *ptr, const char *file, int flags, int mode)
{
    (void)file; (void)flags; (void)mode;
    set_reent_errno(ptr, ENOSYS);
    return -1;
}

int _stat_r(struct _reent *ptr, const char *file, struct stat *pstat)
{
    (void)file;
    memset(pstat, 0, sizeof(*pstat));
    pstat->st_mode = S_IFCHR;
    return 0;
}

int _unlink_r(struct _reent *ptr, const char *file)
{
    (void)file;
    set_reent_errno(ptr, ENOSYS);
    return -1;
}

/* ============================================================
 *  进程/信号/时间桩函数
 * ============================================================ */
int _getpid_r(struct _reent *ptr) { (void)ptr; return 1; }
int _kill_r(struct _reent *ptr, int pid, int sig) { (void)pid; (void)sig; set_reent_errno(ptr, ENOSYS); return -1; }

int _gettimeofday_r(struct _reent *ptr, struct timeval *tv, void *tz)
{
    (void)tz;
    if (tv) { tv->tv_sec = 0; tv->tv_usec = 0; }
    return 0;
}

/* ============================================================
 *  ESP-IDF newlib 初始化兼容入口
 * ============================================================ */
extern void rt_hw_newlib_init(void);

void esp_newlib_init(void)
{
    rt_hw_newlib_init();
}

void esp_newlib_time_init(void)
{
}

void esp_reent_init(struct _reent *r)
{
    rt_hw_newlib_init();

    if (r) {
        _REENT_INIT_PTR(r);
    }
}

void esp_sync_timekeeping_timers(void)
{
}

/* ============================================================
 *  【关键】堆统一：wrap 到 RT-Thread 堆管理器
 * ============================================================ */
void *__wrap_malloc(size_t size) { return rt_malloc(size); }
void  __wrap_free(void *ptr)     { rt_free(ptr); }
void *__wrap_calloc(size_t n, size_t size) { return rt_calloc(n, size); }
void *__wrap_realloc(void *ptr, size_t size) { return rt_realloc(ptr, size); }

void *__wrap__malloc_r(struct _reent *r, size_t size) { (void)r; return rt_malloc(size); }
void  __wrap__free_r(struct _reent *r, void *ptr)     { (void)r; rt_free(ptr); }
void *__wrap__calloc_r(struct _reent *r, size_t n, size_t size) { (void)r; return rt_calloc(n, size); }
void *__wrap__realloc_r(struct _reent *r, void *ptr, size_t size) { (void)r; return rt_realloc(ptr, size); }

/* 保留空 _sbrk，防止其他代码直接调用时崩溃 */
void *_sbrk_r(struct _reent *ptr, ptrdiff_t incr)
{
    (void)incr;
    set_reent_errno(ptr, ENOMEM);
    return (void *)-1;
}
void *_sbrk(ptrdiff_t incr) { return _sbrk_r(_REENT, incr); }
