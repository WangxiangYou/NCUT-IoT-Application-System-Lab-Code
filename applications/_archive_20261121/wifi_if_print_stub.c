/*****************************************************************************
 * MQTT 工程专用的打印锁桩
 *
 * common/thread/wifi_app.c 等模块用 EXP3_PRINT，它依赖 s_print_mtx。
 * 实验四分支由 common/thread/exp3_core.c 定义并初始化该锁；
 * MQTT 分支不编译 exp3_core.c，故用本文件提供同名全局对象并在
 * wifi_if_print_lock_init()（由 wifi_if.c 调用）中初始化。
 *****************************************************************************/
#include <rtthread.h>

struct rt_mutex s_print_mtx;

void wifi_if_print_lock_init(void)
{
    static rt_bool_t s_inited = RT_FALSE;
    if (s_inited == RT_FALSE)
    {
        rt_mutex_init(&s_print_mtx, "wifi_pr", RT_IPC_FLAG_PRIO);
        s_inited = RT_TRUE;
    }
}
