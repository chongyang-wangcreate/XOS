/********************************************************
    
    development started:2025
    author :wangchongyang
    email:rockywang599@gmail.com

    Copyright (c)  wangchongyang

    This program is free software; you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation; either version 2 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

********************************************************/

#include "types.h"
#include "string.h"
#include "printk.h"
#include "mem_layout.h"
#include "device_tree.h"
#include "memblock.h"
static xos_memblock_info_t g_memblock_info;

static int reserve_dtb_region(uint64 base, uint64 size, void *context)
{
    return xos_memblock_regions_reserve(context, base, size);
}

xos_memblock_info_t *xos_memblock_get_info(void)
{
    return &g_memblock_info;
}

/*
 * 先在临时结果中扣除全部保留区，防止解析失败后留下可被误用的半成品。
 * available 保留所有剩余区间；usable 仅作为旧接口的首段视图，不代表实际管理总量。
 */
int xos_memblock_init(void)
{
    xos_memblock_info_t info;
    uint64 mem_start;
    uint64 mem_end;
    uint64 reserved_start;
    uint64 reserved_end;
    uint64 available_size = 0;
    uint32 index;
    memset(&g_memblock_info ,0,sizeof(g_memblock_info));
    memset(&info, 0, sizeof(info));
    /*
     * 设备树决定实际 RAM 容量；只按当前可表示的线性物理范围裁剪。
     * PHYS_MEM_SIZE 保留平台默认布局含义，不再决定分配器管理的总量。
     */
    if(xos_dtb_collect_memory(LINEAR_PHYS_START, LINEAR_PHYS_LIMIT - LINEAR_PHYS_START,
                             &info.memory_banks) < 0){
        printk(PT_ERROR,"invalid or excessive device tree RAM banks\n");
        return -1;
    }
    /*
     * memory 仅保留整体跨度供旧接口查看，不能用于重建可用内存。
     * 分配器始终从真实 bank 目录扣除保留区，两个 bank 之间的空洞不会被填入。
     */
    mem_start = info.memory_banks.regions[0].base;
    xos_memblock_region_t *last = &info.memory_banks.regions[info.memory_banks.count - 1];
    mem_end = last->base + last->size - 1;
    info.memory.base = mem_start;
    info.memory.size = mem_end - mem_start + 1;

    reserved_start = RESERVED_MEM_START;
    reserved_end   = RESERVED_MEM_END;

    if(reserved_start < mem_start){
        reserved_start = mem_start;
    }

    if(reserved_end > mem_end){
        reserved_end = mem_end;
    }
    if(reserved_end >= reserved_start){
        info.reserved.base = reserved_start;
        info.reserved.size = reserved_end - reserved_start + 1;
    }
    info.available = info.memory_banks;
    /*更新info.available*/
    if(xos_memblock_regions_reserve(&info.available, info.reserved.base,
                                   info.reserved.size) < 0 ||
       xos_dtb_for_each_reserved(reserve_dtb_region, &info.available) < 0){
        printk(PT_ERROR, "invalid or excessive device tree memory reservations\n");
        return -1;
    }
    if(!info.available.count){
        printk(PT_ERROR, "no usable physical memory after reservations\n");
        return -1;
    }
    info.usable = info.available.regions[0];
    for(index = 0; index < info.memory_banks.count; index++){
        const xos_memblock_region_t *bank = &info.memory_banks.regions[index];
        printk(PT_WARRING, "memblock bank[%u]: 0x%lx - 0x%lx\n",
               index, bank->base, bank->base + bank->size);
    }
    for(index = 0; index < info.available.count; index++){
        xos_memblock_region_t *region = &info.available.regions[index];
        available_size += region->size;
        printk(PT_WARRING, "memblock available[%u]: 0x%lx - 0x%lx\n",
               index, region->base, region->base + region->size);
    }
    printk(PT_WARRING, "memblock available=0x%lx first span=0x%lx\n",
           available_size, info.usable.size);
    info.vaild = 1;
    /*更新memblock_info*/
    g_memblock_info = info;
    return 0;

}
