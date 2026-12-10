#include <string.h>
#include "ctp-forwarding-engine.h"
#include "ctp.h"
#include "ctp-temp-task.h"
#include "ctp-statistics.h"

static int timer_running = 0;
static int timer_initialized = 0;
static uint8_t consecutive_failures = 0;
// Global state
static uint8_t forwarding_state = 0;
static uint8_t seqno = 0;

am_addr_t my_short_addr = 0;
static struct rt_timer retxmittimer = {0};

message_t loopbackMsg;
message_t *loopbackMsgPtr;


void start_radio_done_forward(void)
{
    set_state(RADIO_ON);
    // if ( !Queue_empty()) {
    // sendTask();
    //   }
}
// Initialize forwarding engine
int ctp_forwarding_engine_init(am_addr_t node_addr)
{
    // 初始化队列
    rt_kprintf("CTP Forwarding Engine initialized\n");
    my_short_addr = node_addr;
    Queue_init();
    init_cache();
    qentry_pool_init();
    message_pool_init();
    // Initialize client entries
    // for (int i = 0; i < CLIENT_COUNT; i++) {
    //     client_ptrs[i]= &client_entries[i];
    // }
    loopbackMsgPtr = &loopbackMsg;
    // 重置序列号
    seqno = 0;

    return 0;
}
// Clear state bit
static void clear_state(uint8_t state)
{
    forwarding_state &= ~state;
}

// Check if state bit is set
static bool has_state(uint8_t state)
{
    return (forwarding_state & state) != 0;
}
// Set state bit
static void set_state(uint8_t state)
{
    forwarding_state |= state;
}
// Start forwarding engine
int ctp_forwarding_engine_start(void)
{
    set_state(ROUTING_ON);

    return 0;
}

// 配置发送参数
error_t ctp_send_data(uint8_t *payload, uint8_t payload_len)
{
    // 参数验证
    if (payload == NULL || payload_len == 0)
    {
        rt_kprintf("ERROR: Invalid payload parameters\n");
        return FAIL;
    }

    uint8_t ctp_header_len = sizeof(ctp_data_header_t);
    uint8_t total_len = ctp_header_len + payload_len;

    if (total_len > DATA_LENGTH)
    {
        rt_kprintf("Data too long for message_t buffer!\n");
        return FAIL;
    }

    message_t *msg = rt_malloc(sizeof(message_t));
    if (!msg)
    {
        rt_kprintf("ERROR: Failed to allocate message memory\n");
        return FAIL;
    }

    // 初始化消息内存
    memset(msg, 0, sizeof(message_t));

    ctp_data_header_t *header = (ctp_data_header_t *)msg->data;

    // 创建CTP数据包头
    if (!has_state(ROUTING_ON))
    {
        rt_free(msg);
        return FAIL;
    }
    header->thl = 0;
    header->origin = my_short_addr;
    header->originSeqNo = seqno++;

    // 安全的memcpy，确保不会越界
    if (payload_len <= DATA_LENGTH - ctp_header_len)
    {
        memcpy(header->data, payload, payload_len);
    }
    else
    {
        rt_kprintf("ERROR: Payload too large for header data field\n");
        rt_free(msg);
        return FAIL;
    }

    // if (client_ptrs[client] == NULL) {
    //   rt_kprintf("send failed as client is busy.\n");
    //   return EABUSY;
    // }

    fe_queue_entry_t *qe = rt_malloc(sizeof(fe_queue_entry_t));
    if (!qe)
    {
        rt_free(msg);
        rt_kprintf("ERROR: Failed to allocate queue entry memory\n");
        return FAIL;
    }

    // 初始化队列条目
    memset(qe, 0, sizeof(fe_queue_entry_t));

    // qe = client_ptrs[client];
    qe->msg = msg;
    qe->payloadlen = total_len;
    // qe->client = client;
    qe->retries = MAX_RETRIES;
    // rt_kprintf("Forwarder: queue entry for 0x%04x is %d deep\n", client, Queue_size());

    if (Queue_enqueue(qe) == SUCCESS)
    {
        if (has_state(RADIO_ON) && !has_state(SENDING))
        {
            rt_kprintf("posted sendTask.\n");
            sendTask();
        }
        //   client_ptrs[client] = NULL;
        return SUCCESS;
    }
    else
    {
        rt_free(msg);
        rt_free(qe);
        // Return the pool entry, as it's not for me...
        rt_kprintf("queue is full.\n");
        return FAIL;
    }
}
static void retxmittimer_callback(void *parameter)
{
    clear_state(SENDING);
    timer_running = 0;
    rt_kprintf("retxmit: posted sendTask.\n");
    sendTask();
    // // 如果队列还有数据，自动重启定时器
    // if (!Queue_empty()) {
    //     // 这里可以用一个合适的间隔，比如 SENDDONE_OK_WINDOW
    //     retxmittimer_start(SENDDONE_OK_WINDOW);
    // }
}
static void retxmittimer_start(rt_tick_t delay)
{
    rt_err_t ret;
    if (!timer_initialized)
    {
        rt_timer_init(&retxmittimer, "retxmit", retxmittimer_callback, RT_NULL, delay,
                      RT_TIMER_FLAG_ONE_SHOT | RT_TIMER_FLAG_SOFT_TIMER);
        // 标记定时器已初始化
        timer_initialized = 1;
    }
    ret = rt_timer_control(&retxmittimer, RT_TIMER_CTRL_SET_TIME, &delay);
    if (ret != RT_EOK)
    {
        rt_kprintf("Failed to control timer!\n");
        return;
    }
    //  启动定时器
    timer_running = 1;
    ret = rt_timer_start(&retxmittimer);
    if (ret != RT_EOK)
    {
        timer_running = 0;
        rt_kprintf("Failed to start timer!\n");
        return;
    }
}
void sendTask(void)
{
    uint16_t gradient;
    rt_bool_t setAck = TRUE;

    // 检查发送状态或空队列
    if (has_state(SENDING))
    {
        rt_kprintf("sendTask: Already sending, skipping\n");
        return;
    }

    if (Queue_empty())
    {
        rt_kprintf("sendTask: Queue empty, nothing to send\n");
        return;
    }

    // 检查路由有效性
    // 如果节点不是根节点并且没有有效的路由，或者链路估算失败，则会重试发送。
    if (!ctp_is_root() && !Routing_hasRoute())
    {
        rt_kprintf("[Forwarder] No route, retry in %d ms\n", NO_ROUTE_RETRY);
        // 10秒后重传 设置重传定时器
        retxmittimer_start(NO_ROUTE_RETRY);
        return;
    }
    if (CtpInfo_getEtx(&gradient) != SUCCESS)
    {
        rt_kprintf("[Forwarder] No getEtx, retry in %d ms\n", NO_ROUTE_RETRY);
        // 10秒后重传 设置重传定时器
        retxmittimer_start(NO_ROUTE_RETRY);
        return;
    }

    // 获取队列头部数据包
    fe_queue_entry_t *qe = Queue_head();
    if (qe == NULL)
    {
        rt_kprintf("ERROR: Queue head is NULL\n");
        return;
    }

    am_addr_t dest = Routing_nextHop();
    rt_kprintf("sendTask: dest addr: 0x%04x, queue size: %d\n", dest, Queue_size());

    // 检查是否为重复包
    if (lur_cache_lookup(qe->msg)) // 需要实现检查重复包的函数
    {
        rt_kprintf("sendTask: Duplicate packet, skipping.\n");
        Queue_dequeue();
        // 释放消息内存
        put_message_to_pool(qe->msg);
        // 释放队列条目
        put_qentry_to_pool(qe);
        sendTask();
        return;
    }
    // 根节点特殊处理
    if (ctp_is_root())
    {
        memcpy(loopbackMsgPtr, qe->msg, sizeof(message_t));
    }
    else
    {
        // 普通节点转发
        rt_kprintf("sendTask: Setting ETX=%d for packet\n", gradient);
        CtpPacket_setEtx(qe->msg, gradient);
        CtpPacket_clearOption(qe->msg, CTP_OPT_ECN | CTP_OPT_PULL);

        if (setAck == TRUE)
        {
            set_state(ACK_PENDING); // 进入等待ack状态
        }

        if (has_state(QUEUE_CONGESTED))
        {
            CtpPacket_setOption(qe->msg, CTP_OPT_ECN);
            clear_state(QUEUE_CONGESTED);
        }
        set_state(SENDING);
        ctp_data_send(qe->msg, qe->payloadlen, dest, setAck);
    }
}
static void startRetxmitTimer(uint16_t window, uint16_t offset)
{
    uint32_t random_value = random();
    uint16_t r = (uint16_t)(random_value & 0xFFFF);
    r %= window;
    r += offset;
    retxmittimer_start(r);
    rt_kprintf("Forwarder:Rexmit timer will fire in %d ms\n", r);
}
/*
 * 转发数据包准备函数
 * 从消息池执行缓冲区交换。如果池中没有空闲消息，
 * 则返回传入的消息并且不将其放入发送队列
 */
message_t *forward(message_t *msg, uint8_t payloadlen)
{
    if (msg == NULL || msg->data == NULL)
    {
        rt_kprintf("ERROR: forward called with NULL message\n");
        return msg;
    }
    if (payloadlen > DATA_LENGTH)
    {
        rt_kprintf("ERROR: Invalid payloadlen %d\n", payloadlen);
        return msg;
    }
    if (message_pool_empty())
    {
        rt_kprintf("Route:cannot forward, message pool empty.\n");
        return msg;
    }
    else if (qentry_pool_empty())
    {
        rt_kprintf("Route cannot forward, queue entry pool empty.\n");
        return msg;
    }
    else
    {
        message_t *newMsg;
        fe_queue_entry_t *qe;
        uint16_t gradient;

        qe = qentry_Pool_get();
        if (qe == NULL)
        {
            rt_kprintf("ERROR: Failed to get queue entry from pool\n");
            return msg;
        }
      
        newMsg = message_Pool_get();

        if (newMsg == NULL)
        {
            rt_kprintf("ERROR: Failed to get message from pool\n");
            put_qentry_to_pool(qe);
            return msg;
        }

        memset(newMsg, 0, sizeof(message_t));
        memcpy(newMsg->data, msg->data, payloadlen);
       
        memset(qe, 0, sizeof(fe_queue_entry_t));
        // 关键：队列中存储原始消息，返回新消息
        qe->msg = newMsg; // 存储原始消息
        qe->payloadlen = payloadlen;
        qe->retries = MAX_RETRIES;
       
        //  for (uint8_t idx = 1; idx < payloadlen; idx += 8)
        //     {
        //         rt_kprintf("%02x %02x %02x %02x %02x %02x %02x %02x\n",
        //                        qe->msg->data[idx], qe->msg->data[idx + 1],qe->msg->data[idx + 2], qe->msg->data[idx + 3],
        //                        qe->msg->data[idx + 4], qe->msg->data[idx + 5], qe->msg->data[idx + 6], qe->msg->data[idx + 7]);
        //     }
        if (Queue_enqueue(qe) == SUCCESS)
        {
            rt_kprintf("forward: packet enqueued, queue size %d\n", Queue_size());

            // 环路检测代码
            if (CtpInfo_getEtx(&gradient) == SUCCESS) // 获取当前节点到目的地的路径ETX
            {
                uint16_t packetEtx = CtpPacket_getEtx(msg);
                // rt_kprintf("forward: packet ETX=%d, gradient=%d\n", packetEtx, gradient);

                // 如果数据包的etx小于等于我们的gradient，则认为我们处于环路中
                if (packetEtx <= gradient)
                {
                    // rt_kprintf("forward: Loop detected! packet ETX=%d <= gradient=%d\n", packetEtx, gradient);
                    resetInterval();
                    // rt_kprintf("forward: starting retxmit timer\n");
                    startRetxmitTimer(LOOPY_WINDOW, LOOPY_OFFSET);
                }
            }
            rt_kprintf("forward: posted sendTask.\n");
            sendTask();
            // 成功：返回从消息池获取的新消息
            return NULL;
        }
        else
        {
            // 发送队列入队有问题
            rt_kprintf("ERROR: Failed to enqueue packet\n");
            if (put_message_to_pool(newMsg) != SUCCESS)
            {
                rt_kprintf("forward: put_message_to_pool fail.\n");
            }
            if (put_qentry_to_pool(qe) != SUCCESS)
            {
                rt_kprintf("forward: put_qentry_to_pool fail.\n");
            }
            return msg;
        }
    }
}
// 数据帧处理函数
void handle_data_frame(uint8_t *frame, uint8_t *payload, uint8_t payloadlen)
{

    if (payloadlen == 0 || payloadlen > DATA_LENGTH) {
        rt_kprintf("ERROR: data payload too long (%u > %u), drop\n", payloadlen, DATA_LENGTH);
        return;
    }

     message_t *msg = message_Pool_get();
    if (!msg)
    {
        rt_kprintf("ERROR: Message pool exhausted\n");
        return;
    }

    memset(msg, 0, sizeof(message_t));
    memcpy(msg->data, payload, payloadlen);
   
    ctp_data_header_t *rcvData=(ctp_data_header_t *)payload;
 
    if (rcvData->options & CTP_OPT_UAV_CMD)
    {
        if (ctp_is_temp_root()){
            rt_kprintf("Temp data collection completed for task\n");
             // 可以在这里添加收集统计
            // temp_tree.collected_responses++;
            return;

        }else{
           rt_kprintf("Forwarding temp data\n");
           // 只有在有临时任务激活时才转发临时数据
            if (is_temp_task_active()) {
                handle_temp_data_forward(msg, payloadlen);
            } else {
                rt_kprintf("No active temp task, dropping temp data\n");
            }
        put_message_to_pool(msg);
          return;
        }

    }
    else{ 
    bool duplicate = FALSE;
    fe_queue_entry_t *qe;
    uint8_t i, thl;
 
    // 更新跳数(THL)
    thl = CtpPacket_getThl(msg);
    // rt_kprintf("THL1: %d\n", thl);
    thl++;
    CtpPacket_setThl(msg, thl);
    //增加根节点数据统计
     if (ctp_is_root())
    {
        am_addr_t src = rcvData->origin;  // 获取数据包的源地址
      uint8_t seq_no = rcvData->originSeqNo;  // 获取数据包的序列号
      bool found = false;  // 添加标志变量
      rt_kprintf("Root stats: processing packet from 0x%04x, seq=%d\n", src, seq_no);
        // 查找源节点在序列号跟踪表中的位置
    for (int i = 0; i < MAX_NODES; i++) {
        if (seq_table[i].src_addr == src) {
             found = true;  // 标记找到了
            uint8_t last_received = seq_table[i].last_seq_no;
            // 改进的序列号差值计算
            int seq_diff;
            if (seq_no >= last_received) {
                seq_diff = seq_no - last_received;
            } else {
                // 处理序列号回绕 (255 -> 0)
                seq_diff = (256 - last_received) + seq_no;
            }
             rt_kprintf("Node 0x%04x: last_seq=%d, curr_seq=%d, diff=%d\n", 
                       src, last_received, seq_no, seq_diff);
            if (seq_diff > 1) {
                // 丢包情况：序列号不连续，计算丢失的包
                int lost_packets = seq_diff - 1;
                total_lost_packets += lost_packets;
                total_sent_packets += seq_diff;     // 发送数包括丢失的和当前的
                total_received_packets += 1;  // 接收数只算当前这一个
            } else if (seq_diff == 1 ) {  //正常接收
                 total_received_packets += 1;
                total_sent_packets += 1;  // 发送数 = 接收数（无丢包）
            }else if (seq_diff == 0) {
            // 重复包，不计数
            rt_kprintf("Duplicate packet ignored\n");
            }
             // 更新最后接收到的序列号
            seq_table[i].last_seq_no = seq_no;
            break;
        }
    }
    // 如果找不到源节点，初始化它
      if (!found) {  
        for (int i = 0; i < MAX_NODES; i++) {
            if (seq_table[i].src_addr == 0) {  // 找到一个空槽
                seq_table[i].src_addr = src;
                seq_table[i].last_seq_no = seq_no;
                 // 首次接收：假设这是该节点的第一个包
                total_received_packets += 1;
                total_sent_packets += (seq_no + 1);  // 序列号从0开始，所以发送数是seq_no+1
                // 如果序列号不是从0开始，说明之前的包都丢失了
                if (seq_no > 0) {
                    total_lost_packets += seq_no;
                    rt_kprintf("New node 0x%04x: missed first %d packets\n", src, seq_no);
                }
                break;
            }
        }
    }
    }
    // 检查发送缓存中是否存在相同消息
    if (lur_cache_lookup(msg))
    {
        rt_kprintf("Duplicate packet in cache, dropping.\n");
        put_message_to_pool(msg);
        return;
    }

    // 检查是否为本地包（源地址是本节点）
    am_addr_t origin = CtpPacket_getOrigin(msg);
    rt_kprintf("Received packet: origin=0x%04x, my_short_addr=0x%04x\n", origin, my_short_addr);
    if (origin == my_short_addr)
    {
        rt_kprintf("Local packet, processing, ignore forwarding.\n");
        put_message_to_pool(msg); // 记得释放内存
        return;
    }

    // 检查发送队列中是否存在相同消息
    if (Queue_size() > 0)
    {
        for (i = Queue_size(); i > 0; i--)
        {
            qe = Queue_element(i - 1);
            if (qe != NULL && qe->msg != NULL && CtpPacket_matchInstance(qe->msg, msg))
            {
                duplicate = TRUE;
                break;
            }
        }
    }

    if (duplicate)
    {
        rt_kprintf("Duplicate packet in queue, dropping.\n");
        put_message_to_pool(msg);
        return;
    }

    // 如果是根节点，触发接收事件
    if (ctp_is_root())
    {
        // 1. 插入发送缓存（防止重复处理）
        cache_insert(msg);
        rt_kprintf("data received: is root\n");
        put_message_to_pool(msg);
        return;
    }
    // 如果不是根节点且允许转发，则转发消息
    else
    {
        rt_kprintf("Route: Forwarding packet.\n");
        forward(msg, payloadlen);
        put_message_to_pool(msg);
    }
    }
}

void sendDone_success(uint8_t* msg)
{
    rt_kprintf("sendDone_success\n");
    fe_queue_entry_t *qe = Queue_head();
    if (!qe || !qe->msg) { clear_state(SENDING); return; }

    uint16_t dest_addr = (msg[7] << 8) | msg[6];
    Queue_dequeue();
    clear_state(SENDING);
    startRetxmitTimer(SENDDONE_OK_WINDOW, SENDDONE_OK_OFFSET); // 其实是定时发送下一个，避免连续发送导致堵塞
    LinkEstimator_txAck(dest_addr);
    cache_insert(qe->msg);
    put_message_to_pool(qe->msg);
    put_qentry_to_pool(qe);

}

// 发送失败: 需要重传
void sendDone_failed(uint8_t* msg)
{
    rt_kprintf("sendDone_failed\n");
    fe_queue_entry_t *qe = Queue_head();
     if (!qe) { clear_state(SENDING); return; }

    uint16_t dest_addr = (msg[7] << 8) | msg[6];
    if (has_state(ACK_PENDING)) // 没有收到 ACK
    {
        LinkEstimator_txNoAck(dest_addr);
        // 只在连续失败多次后才更新路由，避免频繁的路由更新
        consecutive_failures++;
        if (consecutive_failures >= 3)
        {
            rt_kprintf("Too many failures, evicting parent 0x%04x\n", dest_addr);
            evicted(dest_addr);
            // update_route_task();
            consecutive_failures = 0;
        }
        if (--qe->retries)
        {
            rt_kprintf("Forwarder:not acked, retransmit\n");
            startRetxmitTimer(SENDDONE_NOACK_WINDOW, SENDDONE_NOACK_OFFSET);
        }
        else
        {
            // 达到最大重传阈值: 丢弃包
            Queue_dequeue(); // 把队列第一个数据出队丢弃
            clear_state(SENDING);
            startRetxmitTimer(SENDDONE_OK_WINDOW, SENDDONE_OK_OFFSET); // 发送下一个
            put_message_to_pool(qe->msg);
            put_qentry_to_pool(qe);
        }
    }
}

void CtpPacket_setEtx(message_t *msg, uint16_t e)
{
    if (msg == NULL)
        return;
    ctp_data_header_t *header = (ctp_data_header_t *)msg->data;
    header->etx = e;
}

uint16_t CtpPacket_getEtx(message_t *msg)
{
    if (msg == NULL)
        return 0;
    ctp_data_header_t *header = (ctp_data_header_t *)msg->data;
    return header->etx;
}

void CtpPacket_clearOption(message_t *msg, ctp_options_t opt)
{
    if (msg == NULL)
        return;
    ctp_data_header_t *header = (ctp_data_header_t *)msg->data;
    header->options &= ~opt;
}

void CtpPacket_setOption(message_t *msg, ctp_options_t opt)
{
    if (msg == NULL)
        return;
    ctp_data_header_t *header = (ctp_data_header_t *)msg->data;
    header->options |= opt;
}

// uint8_t CtpPacket_getType(void *msg)
// {
//     ctp_data_header_t *header = (ctp_data_header_t *)msg;
//     return header->type;
// }

uint8_t CtpPacket_getThl(message_t *msg)
{
    if (msg == NULL)
        return 0;
    ctp_data_header_t *header = (ctp_data_header_t *)msg->data;
    return header->thl;
}

void CtpPacket_setThl(message_t *msg, uint8_t thl)
{
    if (msg == NULL)
        return;
    ctp_data_header_t *header = (ctp_data_header_t *)msg->data;
    header->thl = thl;
}

am_addr_t CtpPacket_getOrigin(message_t *msg)
{
    if (msg == NULL)
        return 0;
    ctp_data_header_t *header = (ctp_data_header_t *)msg->data;
    return header->origin;
}

uint8_t CtpPacket_getSequenceNumber(message_t *msg)
{
    if (msg == NULL)
        return 0;
    ctp_data_header_t *header = (ctp_data_header_t *)msg->data;
    return header->originSeqNo;
}

bool CtpPacket_matchInstance(message_t *m1, message_t *m2)
{
    if (m1 == NULL || m2 == NULL)
        return false;
    ctp_data_header_t *h1 = (ctp_data_header_t *)m1->data;
    ctp_data_header_t *h2 = (ctp_data_header_t *)m2->data;
    return (h1->origin == h2->origin) && (h1->originSeqNo == h2->originSeqNo);
}