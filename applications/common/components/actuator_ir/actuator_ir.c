/*****************************************************************************
 *  actuator_ir —— 红外发射设备组件
 *
 *  只有 write()，没有 set()/get()：红外是变长字节流输出，
 *  没有一个"当前值"可以读取（模块只发不收，回传的 F1/F8 收不到）。
 *  set/get 填 RT_NULL，调用方误用会拿到 -RT_ENOSYS，
 *  比返回假成功更容易发现用错了接口。
 *
 *  一帧 236 字节是模块要求的整帧长度，但本层不强制校验长度：
 *  驱动支持变长透传，将来换模块/换协议不该改接口层。
 *  长度约束由调用方（下发码表的那一层）负责。
 *****************************************************************************/
#include <rtthread.h>

#include "dev_actuator.h"
#include "drv_irtrans.h"

static rt_err_t ir_op_init(dev_handle_t *d)
{
    (void)d;
    return irtrans_init();
}

static rt_err_t ir_op_write(dev_handle_t *d, const void *buf, rt_size_t len)
{
    (void)d;
    return irtrans_send((const rt_uint8_t *)buf, len);
}

static const actuator_ops_t s_ir_ops =
{
    ir_op_init,
    RT_NULL,        /* 没有"设定一个值"的语义 */
    RT_NULL,        /* 只写，无回读 */
    ir_op_write,
};

const dev_handle_t dev_ir = { "ir", &s_ir_ops, RT_NULL };
