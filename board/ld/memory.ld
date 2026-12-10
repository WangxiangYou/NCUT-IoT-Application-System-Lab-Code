/*
 * SPDX-FileCopyrightText: 2021 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
/**
 *                    ESP32-C3 Linker Script Memory Layout
 * This file describes the memory layout (memory blocks) by virtual memory addresses.
 * This linker script is passed through the C preprocessor to include configuration options.
 * Please use preprocessor features sparingly!
 * Restrict to simple macros with numeric values, and/or #if/#endif blocks.
 */
/*
 * Automatically generated file. DO NOT EDIT.
 * Espressif IoT Development Framework (ESP-IDF) Configuration Header
 */
       
/* List of deprecated options */
/*
 * SPDX-FileCopyrightText: 2021 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
/* CPU instruction prefetch padding size for flash mmap scenario 
 * 针对闪存映射场景（flash mmap scenario）的CPU指令预取填充大小（CPU instruction prefetch padding size）*/
_esp_flash_mmap_prefetch_pad_size = 16;
/* CPU instruction prefetch padding size for memory protection scenario */
_esp_memprot_prefetch_pad_size = 16;
/* Memory alignment size for PMS PMS的内存对齐大小*/
_esp_memprot_align_size = 512;
_esp_mmu_block_size = (0x10000);
/**
 * physical memory is mapped twice to the vritual address (IRAM and DRAM). 物理内存被映射到虚拟地址两次
 * `I_D_SRAM_OFFSET` is the offset between the two locations of the same physical memory
 */
MEMORY
{
  /**
   *  All these values assume the flash cache is on, and have the blocks this uses subtracted from the length
   *  of the various regions. The 'data access port' dram/drom regions map to the same iram/irom regions but
   *  are connected to the data port of the CPU and eg allow byte-wise access.
   */
  /* IRAM for PRO CPU. 0x40800000 -- 0x4087 FFFF 共512KB是C6的 HP Memory的地址映射 
   *  0x6E610 大约是441.6 KB*/
  iram0_0_seg (RX) : org = 0x40800000, len = 0x4086E610-0x40800000
  /* Flash mapped instruction data */
  irom_seg (RX) : org = 0x42000020, len = 0x1000000-0x20  /* len = 0x1000000-0x20=16MB */
  /**
   * (0x20 offset above is a convenience for the app binary image generation.
   * Flash cache has 64KB pages. The .bin file which is flashed to the chip
   * has a 0x18 byte file header, and each segment has a 0x08 byte segment
   * header. Setting this offset makes it simple to meet the flash cache MMU's
   * constraint that (paddr % 64KB == vaddr % 64KB).)
   */
  /**
   * Shared data RAM, excluding memory reserved for ROM bss/data/stack.
   * Enabling Bluetooth & Trace Memory features in menuconfig will decrease the amount of RAM available.
   * 这是共享数据RAM的一部分，但排除了为ROM的bss、data和stack保留的内存  70.48 KB = 0x4087 FFFF-0x4086E610
   * 如果在menuconfig中启用Bluetooth和Trace Memory功能，可用的RAM数量将会减少，减少多少？
   */
  dram0_0_seg (RW) : org =0x40800000 , len = 0x4086E610-0x40800000
  /* Flash mapped constant data */
  drom_seg (R) : org = 0x42000020, len = 0x1000000-0x20
  /* (See iram0_2_seg for meaning of 0x20 offset in the above.) */
  /**
   * RTC fast memory (executable). Persists over deep sleep.
   */
  lp_ram_seg(RW) : org = 0x50000000, len = 0x4000 - 24  /* 技术参考手册中，LP Memory 16Kb  =  0x4000 - 24 */
  
}
_static_data_end = _bss_end;  /* 将_static_data_end设置为_bss_end意味着静态数据段的结束地址紧跟在BSS段的后面 */
/* Heap ends at top of dram0_0_seg   堆（Heap）的结束地址位于dram0_0_seg段的顶部*/
_heap_end = 0x40000000;
_data_seg_org = ORIGIN(rtc_data_seg);
/**
 *  The lines below define location alias for .rtc.data section
 *  As C3 only has RTC fast memory, this is not configurable like on other targets
 */
REGION_ALIAS("rtc_iram_seg", lp_ram_seg );
REGION_ALIAS("rtc_data_seg", rtc_iram_seg );
REGION_ALIAS("rtc_slow_seg", rtc_iram_seg );
REGION_ALIAS("rtc_data_location", rtc_iram_seg );

REGION_ALIAS("default_code_seg", irom_seg);
REGION_ALIAS("default_rodata_seg", drom_seg);
/**
 *  If rodata default segment is placed in `drom0_0_seg`, then flash's first rodata section must
 *  also be first in the segment.
 *  ASSERT 语句用于在链接时执行条件检查。如果条件不满足（即结果为假），链接器将报错并停止链接过程。
*/
    ASSERT(_flash_rodata_dummy_start == ORIGIN(default_rodata_seg),
        ".flash_rodata_dummy section must be placed at the beginning of the rodata segment.")
  