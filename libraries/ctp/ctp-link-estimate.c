#include "ctp-link-estimate.h"
#include <string.h>
#include "ctp.h"

// 全局邻居表
static neighbor_table_entry_t NeighborTable[NEIGHBOR_TABLE_SIZE] = {0}; // 初始化为0
static uint8_t linkEstSeq = 0;
static uint8_t prevSentIdx = 0;
static am_addr_t my_short_addr = 0; // 初始化为0
// 配置参数和常量
enum
{
    EVICT_EETX_THRESHOLD = 55,    // EETX阈值，低于此值不驱逐
    MAX_AGE = 6,                  // 链路信息最大生命周期
    MAX_PKT_GAP = 10,             // 包序号间隔过大则重置链路
    BEST_EETX = 0,                // 最好链路EETX
    INVALID_RVAL = 0xff,          // 无效返回值
    INVALID_NEIGHBOR_ADDR = 0xff, // 无效邻居地址
    VERY_LARGE_EETX_VALUE = 0xff, // 极差链路质量
    ALPHA = 9,                    // EWMA参数
    DLQ_PKT_WINDOW = 5,           // 数据驱动链路质量窗口
    BLQ_PKT_WINDOW = 3,           // 信标驱动链路质量窗口
    LARGE_EETX_VALUE = 60         // 较大EETX
};
void ctp_link_estimate_init(am_addr_t node_addr)
{
    my_short_addr=node_addr;
    NeighborTable_init();
}
// 初始化邻居表
void NeighborTable_init(void)
{
    // 完全清零邻居表
    memset(NeighborTable, 0, sizeof(NeighborTable));
}
// 初始化邻居表某项
static void initNeighborIdx(uint8_t i, am_addr_t ll_addr)
{
    if (i >= NEIGHBOR_TABLE_SIZE)
    {
        rt_kprintf("ERROR: Invalid neighbor index: %d\n", i);
        return;
    }
    
    neighbor_table_entry_t *ne = &NeighborTable[i];
    ne->ll_addr = ll_addr;
    ne->lastseq = 0;
    ne->rcvcnt = 0;
    ne->failcnt = 0;
    ne->flags = (INIT_ENTRY | VALID_ENTRY);//标记为“初始化的有效条目”
    ne->inage = MAX_AGE;
    ne->outage = MAX_AGE;
    ne->inquality = 0;
    ne->outquality = 0;
    ne->eetx = 0;
    ne->data_success = 0;
    ne->data_total = 0;
}
// 查找邻居索引
static uint8_t findIdx(am_addr_t ll_addr)
{
    if (ll_addr == INVALID_ADDR)
        return INVALID_RVAL;
        
    for (uint8_t i = 0; i < NEIGHBOR_TABLE_SIZE; i++)
    {
        if ((NeighborTable[i].flags & VALID_ENTRY) && NeighborTable[i].ll_addr == ll_addr)
        {
            return i;
        }
    }
    return INVALID_RVAL;
}
// 查找空槽
static uint8_t findEmptyNeighborIdx(void)
{
    for (uint8_t i = 0; i < NEIGHBOR_TABLE_SIZE; i++)
    {
        if (!(NeighborTable[i].flags & VALID_ENTRY))
        {
            return i;
        }
    }
    return INVALID_RVAL;
}
// 查找最差邻居
static uint8_t findWorstNeighborIdx(uint8_t thresholdEETX)
{
    uint8_t worstNeighborIdx = INVALID_RVAL;
    uint16_t worstEETX = 0;
    for (uint8_t i = 0; i < NEIGHBOR_TABLE_SIZE; i++)
    {
        if (!(NeighborTable[i].flags & VALID_ENTRY))
            continue;
        if (!(NeighborTable[i].flags & MATURE_ENTRY))
            continue;
        if (NeighborTable[i].flags & PINNED_ENTRY)
            continue;
        uint16_t thisEETX = NeighborTable[i].eetx;
        if (thisEETX >= worstEETX)
        {
            worstNeighborIdx = i;
            worstEETX = thisEETX;
        }
    }
    if (worstEETX >= thresholdEETX)
        return worstNeighborIdx;
    return INVALID_RVAL;
}

// 更新反向链路质量
static void updateReverseQuality(am_addr_t neighbor, uint8_t outquality)
{
    if (neighbor == INVALID_ADDR)
        return;
        
    uint8_t idx = findIdx(neighbor);
    if (idx != INVALID_RVAL && idx < NEIGHBOR_TABLE_SIZE)
    {
        NeighborTable[idx].outquality = outquality;
        NeighborTable[idx].outage = MAX_AGE;
    }
}
// 更新EETX
static void updateEETX(neighbor_table_entry_t *ne, uint16_t newEst)
{
    if (ne == NULL)
        return;
    ne->eetx = (ALPHA * ne->eetx + (10 - ALPHA) * newEst + 5) / 10;
}

// 更新数据驱动EETX
static void updateDEETX(neighbor_table_entry_t *ne)
{
    if (ne == NULL)
        return;
        
    uint16_t estETX;
    if (ne->data_success == 0)
    {
        estETX = (ne->data_total - 1) * 10;
    }
    else
    {
        estETX = (10 * ne->data_total) / ne->data_success - 10;
        ne->data_success = 0;
        ne->data_total = 0;
    }
    updateEETX(ne, estETX);
}

// 计算双向EETX
static uint8_t computeBidirEETX(uint8_t q1, uint8_t q2)
{
    uint16_t q;
    if ((q1 > 0) && (q2 > 0))
    {
        q = 65025u / q1;
        q = (10 * q) / q2 - 10;
        if (q > 255)
            q = LARGE_EETX_VALUE;
        return (uint8_t)q;
    }
    else
    {
        return LARGE_EETX_VALUE;
    }
}
uint16_t get_link_quality(am_addr_t neighbor) {
    uint8_t idx = findIdx(neighbor);
    if (idx == INVALID_RVAL) {
        // rt_kprintf("get_link_quality: neighbor 0x%04x not found in table\n", neighbor);
        return VERY_LARGE_EETX_VALUE;
    }
    
    neighbor_table_entry_t *ne = &NeighborTable[idx];

    if (ne->flags & MATURE_ENTRY) {
        // rt_kprintf("get_link_quality: neighbor 0x%04x mature, eetx=%d\n", neighbor, ne->eetx);
        return ne->eetx;
    }
    
    // rt_kprintf("get_link_quality: neighbor 0x%04x not mature, returning %d\n", neighbor, VERY_LARGE_EETX_VALUE);
    return VERY_LARGE_EETX_VALUE;//若邻居未成熟（如刚初始化）
}

error_t insertNeighbor(am_addr_t neighbor)
{
    if (neighbor == INVALID_ADDR)
    {
        rt_kprintf("ERROR: Cannot insert invalid neighbor address\n");
        return FAIL;
    }
    
    uint8_t nidx = findIdx(neighbor);
    if (nidx != INVALID_RVAL)//邻居已在表中
    {
        rt_kprintf("LI:insert: Found the entry, no need to insert\n");
        return SUCCESS;
    }
    nidx = findEmptyNeighborIdx();//查找表中第一个空闲位置
    if (nidx != INVALID_RVAL)
    {
        rt_kprintf("LI:insert: inserted into the empty slot\n");
        initNeighborIdx(nidx, neighbor);//初始化该位置
        return SUCCESS;
    }
    else
    {
        nidx = findWorstNeighborIdx(BEST_EETX);//找到最差的邻居条目索引
        if (nidx != INVALID_RVAL && nidx < NEIGHBOR_TABLE_SIZE)
        {
            rt_kprintf("LI:insert: inserted by replacing an entry for neighbor: %d\n",NeighborTable[nidx].ll_addr);
            evicted(NeighborTable[nidx].ll_addr);//触发回调函数，通知被淘汰的邻居地址
            initNeighborIdx(nidx, neighbor);//复用该位置初始化新邻居
            return SUCCESS;
        }
    }
    return FAIL;//仅当表满且无法淘汰任何邻居时（如所有条目均被锁定），返回 FAIL。
}
error_t pin_neighbor(am_addr_t neighbor)
{
    if (neighbor == INVALID_ADDR)
        return FAIL;
        
    uint8_t nidx = findIdx(neighbor);
    if (nidx == INVALID_RVAL || nidx >= NEIGHBOR_TABLE_SIZE)
        return FAIL;
    NeighborTable[nidx].flags |= PINNED_ENTRY;
    return SUCCESS;
}

error_t unpin_neighbor(am_addr_t neighbor)
{
    if (neighbor == INVALID_ADDR)
        return FAIL;
        
    uint8_t nidx = findIdx(neighbor);
    if (nidx == INVALID_RVAL || nidx >= NEIGHBOR_TABLE_SIZE)
        return FAIL;
    NeighborTable[nidx].flags &= ~PINNED_ENTRY;
    return SUCCESS;
}
error_t LinkEstimator_txAck(am_addr_t neighbor)
{
    rt_kprintf("LinkEstimator_txAck\n");
    uint8_t nidx = findIdx(neighbor);
    if (nidx == INVALID_RVAL || nidx >= NEIGHBOR_TABLE_SIZE)
        return FAIL;
    neighbor_table_entry_t *ne = &NeighborTable[nidx];
    ne->data_success++;
    ne->data_total++;
    if (ne->data_total >= DLQ_PKT_WINDOW)
    {
        updateDEETX(ne);
    }
    return SUCCESS;
}

error_t LinkEstimator_txNoAck(am_addr_t neighbor)
{
    uint8_t nidx = findIdx(neighbor);
    if (nidx == INVALID_RVAL || nidx >= NEIGHBOR_TABLE_SIZE)
        return FAIL;
    neighbor_table_entry_t *ne = &NeighborTable[nidx];
    ne->data_total++;
    if (ne->data_total >= DLQ_PKT_WINDOW)
    {
        updateDEETX(ne);
    }
    return SUCCESS;
}
error_t clear_dlq(am_addr_t neighbor)
{
    uint8_t nidx = findIdx(neighbor);
    if (nidx == INVALID_RVAL || nidx >= NEIGHBOR_TABLE_SIZE)
        return FAIL;
    neighbor_table_entry_t *ne = &NeighborTable[nidx];
    ne->data_total = 0;
    ne->data_success = 0;
    return SUCCESS;
}
// 它通过分析接收到的数据包和失败的数据包来调整链路质量估计，并根据一定的规则更新链路的状态。
void updateNeighborTableEst(am_addr_t n)
{
    uint8_t i, totalPkt;//总包数
    neighbor_table_entry_t *ne;
    uint8_t newEst;
    uint8_t minPkt;//最小统计包数阈值

    if (n == INVALID_ADDR)
        return;

    minPkt = BLQ_PKT_WINDOW;
    for (i = 0; i < NEIGHBOR_TABLE_SIZE; i++)
    {
        ne = &NeighborTable[i];
        if (ne->ll_addr == n)
        {
            if (ne->flags & VALID_ENTRY)
            {
                if (ne->inage > 0)
                    ne->inage--;
                if (ne->outage > 0)
                    ne->outage--;

                if ((ne->inage == 0) && (ne->outage == 0))
                {
                    ne->flags ^= VALID_ENTRY;
                    ne->inquality = ne->outquality = 0;
                }
                else
                {
                    rt_kprintf("LI: Making link: %d mature\n", i);
                    ne->flags |= MATURE_ENTRY;
                    totalPkt = ne->rcvcnt + ne->failcnt;
                    rt_kprintf("LI: MinPkt: %d, totalPkt: %d\n", minPkt, totalPkt);
                    if (totalPkt < minPkt)//链路质量计算
                    {
                        totalPkt = minPkt;
                    }
                    if (totalPkt == 0)
                    {
                        ne->inquality = (ALPHA * ne->inquality) / 10;
                    }
                    else
                    {
                        newEst = (255 * ne->rcvcnt) / totalPkt;
                        rt_kprintf("LI,LITest: 0x%04x: inquality: %d -> %d\n", ne->ll_addr, ne->inquality, (ALPHA * ne->inquality + (10 - ALPHA) * newEst + 5) / 10);
                        ne->inquality = (ALPHA * ne->inquality + (10 - ALPHA) * newEst + 5) / 10;
                    }
                    ne->rcvcnt = 0;
                    ne->failcnt = 0;
                }
                updateEETX(ne, computeBidirEETX(ne->inquality, ne->outquality));
            }
            else
            {
                rt_kprintf("LI - entry %i is invalid.\n", (int)i);
            }
        }
    }
}

// 根据接收到的邻居节点信标序列号（seq），更新指定邻居表条目（idx）的链路质量统计信息
// 包括：数据包接收/丢失计数/链路年龄（新鲜度）链路质量估计值（通过后续调用 updateNeighborTableEst）
void updateNeighborEntryIdx(uint8_t idx, uint8_t seq)
{
    uint8_t packetGap;

    if (idx >= NEIGHBOR_TABLE_SIZE|| idx == INVALID_RVAL)
    {
        rt_kprintf("ERROR: Invalid neighbor index: %d\n", idx);
        return;
    }
     // 确保NeighborTable[idx]有效
    if (!(NeighborTable[idx].flags & VALID_ENTRY))
    {
        rt_kprintf("ERROR: Accessing invalid neighbor entry: %d\n", idx);
        return;
    }
    
    if (NeighborTable[idx].flags & INIT_ENTRY)//首次初始化,直接记录当前序列号并清除初始化标志。
    {
        rt_kprintf("LI:Init entry update\n");
        NeighborTable[idx].lastseq = seq;
        NeighborTable[idx].flags &= ~INIT_ENTRY;
    }
    
    // 修复序列号gap计算，处理序列号回绕
    if (seq >= NeighborTable[idx].lastseq) {
        packetGap = seq - NeighborTable[idx].lastseq;
    } else {
        // 序列号回绕：seq < lastseq，计算回绕后的gap
        packetGap = (256 - NeighborTable[idx].lastseq) + seq;
    }
    
    rt_kprintf("LI: updateNeighborEntryIdx: prevseq %d, curseq %d, gap %d\n",
               NeighborTable[idx].lastseq, seq, packetGap);
    NeighborTable[idx].lastseq = seq;
    NeighborTable[idx].rcvcnt++;
    NeighborTable[idx].inage = MAX_AGE;
    if (packetGap > 0)
    {
        NeighborTable[idx].failcnt += packetGap - 1;
    }
    if (packetGap > MAX_PKT_GAP)//序列号出现巨大跳跃，视为邻居节点重启或严重丢包。重置统计信息
    {
        NeighborTable[idx].failcnt = 0;
        NeighborTable[idx].rcvcnt = 1;
        NeighborTable[idx].outage = 0;
        NeighborTable[idx].outquality = 0;
        NeighborTable[idx].inquality = 0;
    }
    if (NeighborTable[idx].rcvcnt >= BLQ_PKT_WINDOW)
    {
        rt_kprintf("Calling updateNeighborTableEst for neighbor 0x%04x\n", NeighborTable[idx].ll_addr);
        updateNeighborTableEst(NeighborTable[idx].ll_addr);
    }
}
// 如果接收到消息，
void processReceivedMessage(uint16_t from, uint8_t *msg, void* payload, uint8_t len,uint8_t beacon_len)
{
    // rt_kprintf ("processReceivedMessage\n");
    uint8_t nidx;
       // 参数验证
    if (msg == NULL || payload == NULL)
    {
        rt_kprintf("ERROR: Invalid parameters in processReceivedMessage\n");
        return;
    }
    linkest_header_t *hdr = (linkest_header_t *)msg; // 指向链路头
    am_addr_t ll_addr = from; // 获得发送方地址
    rt_kprintf("LI: Got seq: %d from link: 0x%04x\n", hdr->seq, ll_addr);
    uint8_t num_entries = hdr->flags & NUM_ENTRIES_FLAG; // 提取邻居条目的数量
   
    // 计算头、信标、尾部应占总长，并做越界校验
    const uint8_t hdr_len = sizeof(linkest_header_t);
    if (len < hdr_len || len < (uint8_t)(hdr_len + beacon_len)) {
        rt_kprintf("ERROR: bad lengths (len=%u, hdr=%u, beacon=%u)\n", len, hdr_len, beacon_len);
        return;
    }

     uint8_t *payload_start = (uint8_t *)payload;

    // 更新邻居表
    nidx = findIdx(ll_addr);
    if (nidx != INVALID_RVAL)
    {
        // 如果找到了该邻居，更新条目
        rt_kprintf("LI:Found the entry so updating\n");
        updateNeighborEntryIdx(nidx, hdr->seq);
    }
    else
    {
        // 如果没有找到该邻居，查找空闲条目
        nidx = findEmptyNeighborIdx();
        if (nidx != INVALID_RVAL)
        {
            rt_kprintf("LI:Found an empty entry\n");
            initNeighborIdx(nidx, ll_addr);
            updateNeighborEntryIdx(nidx, hdr->seq);
        }
        else
        {
            // 如果没有空闲条目，找一个质量最差的邻居进行驱逐
            nidx = findWorstNeighborIdx(EVICT_EETX_THRESHOLD);
            if (nidx != INVALID_RVAL)
            {
                rt_kprintf("LI:Evicted neighbor %d at idx %d\n", NeighborTable[nidx].ll_addr, nidx);
                evicted(NeighborTable[nidx].ll_addr);
                initNeighborIdx(nidx, ll_addr);
            }
            else
            {
                // 如果没有空间，也没有合适的邻居可以驱逐
                rt_kprintf("LI:No room in the table\n");   
            }
        }
    }
    //如果邻居表中有可用的条目，并且链路估算包中有邻居信息，则继续解析尾部数据
      if ((nidx != INVALID_RVAL) && (num_entries > 0)) {
	 uint8_t *payload_end  = payload_start + beacon_len; // 计算 payload 结束的位置
	// rt_kprintf("LI:Number of footer entries: %d\n", num_entries);
	linkest_footer_t *footer = (linkest_footer_t *)payload_end;
	{
	  uint8_t i;
	  am_addr_t my_ll_addr = my_short_addr;
          
	  for (i = 0; i < num_entries && i < NEIGHBOR_TABLE_SIZE; i++) {
	    // rt_kprintf("LI: %d  0x%04x  inquality: %d\n", i, footer->neighborList[i].ll_addr,
	    	// footer->neighborList[i].inquality);
	    if (footer->neighborList[i].ll_addr == my_ll_addr) {
	      updateReverseQuality(ll_addr, footer->neighborList[i].inquality);//更新反向链路质量
	    }
	  }
	}
      }
}

uint8_t addLinkEstHeaderAndFooter(ctp_routing_header_t *msg, uint8_t len)
{
    if (msg == NULL)
    {
        rt_kprintf("ERROR: NULL message in addLinkEstHeaderAndFooter\n");
        return 0;
    }
    
    uint8_t newlen;
    uint8_t buffer[DATA_LENGTH];
    memset(buffer, 0, sizeof(buffer));
 
    linkest_header_t *hdr=(linkest_header_t *)buffer; 
    uint8_t hdr_len = sizeof(linkest_header_t);
    uint8_t *payload_start = buffer + hdr_len; 

    memcpy(payload_start ,msg, len);
    linkest_footer_t *footer = (linkest_footer_t *)(payload_start + len);

     message_t *newmsg =(message_t *)buffer;

    uint8_t i, j, k;
    uint8_t maxEntries, newPrevSentIdx;
    rt_kprintf("[LI] Original len: %d\n", len);

    // 计算最大可容纳的邻居条目数
    maxEntries = (DATA_LENGTH - len - sizeof(linkest_header_t)) / sizeof(neighbor_stat_entry_t);

    if (maxEntries > NUM_ENTRIES_FLAG)
    {
        maxEntries = NUM_ENTRIES_FLAG;
    }
    rt_kprintf("[LI] Max payload: %d, maxEntries: %d\n", DATA_LENGTH, maxEntries);
    // 填充邻居条目
    j = 0;
    newPrevSentIdx = 0;
    for (i = 0; i < NEIGHBOR_TABLE_SIZE && j < maxEntries; i++)
    {
        k = (prevSentIdx + i + 1) % NEIGHBOR_TABLE_SIZE;
        if ((NeighborTable[k].flags & VALID_ENTRY) && (NeighborTable[k].flags & MATURE_ENTRY))
        {
            // 将邻居信息填入尾部
            footer->neighborList[j].ll_addr = NeighborTable[k].ll_addr;
            footer->neighborList[j].inquality = NeighborTable[k].inquality;

            newPrevSentIdx = k;
            j++;
        }
    }
    prevSentIdx = newPrevSentIdx;
    // 更新头部
    hdr->seq = linkEstSeq++;
    hdr->flags = 0;
    hdr->flags |= (NUM_ENTRIES_FLAG & j);
    // 返回新的数据包长度（原长度 + 头部 + 尾部）
    newlen = hdr_len + len + j * sizeof(neighbor_stat_entry_t);
    if (newlen > DATA_LENGTH) {
        rt_kprintf("ERROR: New len %u exceeds DATA_LENGTH %u\n", newlen, DATA_LENGTH);
        return 0;
    }
    // 用真 message_t 发，避免把裸缓冲强转 message_t*
    message_t out;
    memset(&out, 0, sizeof(out));
    memcpy(out.data, buffer, newlen);
    ctp_beacon_send(&out, newlen);
    sending = FALSE;
    return newlen; // 记得返回长度
}
