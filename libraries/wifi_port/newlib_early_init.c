#include <reent.h>
#include <rtthread.h>

struct _reent *_impure_ptr = RT_NULL;
extern struct _reent *_global_impure_ptr;

static struct _reent s_main_reent;
static rt_bool_t s_newlib_ready = RT_FALSE;

void rt_hw_newlib_init(void)
{
    if (s_newlib_ready) {
        return;
    }

    _REENT_INIT_PTR(&s_main_reent);

    _impure_ptr = &s_main_reent;
    _global_impure_ptr = &s_main_reent;

    s_newlib_ready = RT_TRUE;
}
