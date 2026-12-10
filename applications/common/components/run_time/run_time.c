/*****************************************************************************
 *  运行接口 —— 时间实现（run_time 组件）
 *
 *  RT_TICK_PER_SECOND 在本工程是 1000（rtconfig.h:69），
 *  所以 run_ms() 直接等于 rt_tick_get()，不做乘除——那既省周期也避免
 *  tick*1000 在 32 位下约 49.7 天回绕时溢出。
 *
 *  换成非 1000 的 tick 频率时走 64 位中间量：32 位 tick 乘 1000 会在
 *  tick > 4294967 时溢出（约 71 分钟），这是必须用 64 位的原因。
 *****************************************************************************/
#include <rtthread.h>

#include "run_time.h"

void run_delay_ms(rt_uint32_t ms)
{
    /* 内核原型是 rt_int32_t；超过 24.8 天才会溢出，实际不会用到那么长的睡眠。 */
    rt_thread_mdelay((rt_int32_t)ms);
}

rt_uint32_t run_ms(void)
{
#if (RT_TICK_PER_SECOND == 1000)
    return (rt_uint32_t)rt_tick_get();
#else
    return (rt_uint32_t)(((rt_uint64_t)rt_tick_get() * 1000u) / RT_TICK_PER_SECOND);
#endif
}

rt_bool_t run_elapsed(rt_uint32_t start, rt_uint32_t ms)
{
    /* 无符号差值天然处理回绕：只要间隔小于 2^32 ms（约 49 天）就正确。 */
    return ((rt_uint32_t)(run_ms() - start) >= ms) ? RT_TRUE : RT_FALSE;
}
