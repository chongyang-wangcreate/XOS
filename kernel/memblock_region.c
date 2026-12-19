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
#include "memblock.h"

/*
 * 将一个 RAM bank 向内按页对齐后并入有序目录，重叠及相邻区间只计一次。
 * 先在临时目录中完成合并，超出容量时不提交，避免留下缺少部分 RAM 的结果。
 */
int xos_memblock_regions_add(xos_memblock_regions_t *regions,
                            uint64 base, uint64 size)
{
    xos_memblock_regions_t result = {0};
    uint64 end;
    uint32 index;
    int inserted = 0;
    if(regions == NULL || regions->count > XOS_MEMBLOCK_MAX_REGIONS ||
       size > ~0UL - base){
        return -1;
    }
    end = ALIGN_DOWN(base + size, XOS_MEMBLOCK_ALIGN);
    if(base > ~0UL - (XOS_MEMBLOCK_ALIGN - 1)){
        return 0;
    }
    base = ALIGN_UP(base, XOS_MEMBLOCK_ALIGN);
    if(base >= end){
        return 0;
    }
    for(index = 0; index < regions->count; index++){
        xos_memblock_region_t region = regions->regions[index];
        uint64 region_end = region.base + region.size;
        if(!region.size || region.size > ~0UL - region.base ||
           (region.base & (XOS_MEMBLOCK_ALIGN - 1)) ||
           (region.size & (XOS_MEMBLOCK_ALIGN - 1)) ||
           (index && region.base < regions->regions[index - 1].base +
                                      regions->regions[index - 1].size)){
            return -1;
        }
        if(region_end < base){
            result.regions[result.count++] = region;
        }else if(region.base > end){
            if(!inserted){
                if(result.count == XOS_MEMBLOCK_MAX_REGIONS){
                    return -1;
                }
                result.regions[result.count++] = (xos_memblock_region_t){base, end - base};
                inserted = 1;
            }
            if(result.count == XOS_MEMBLOCK_MAX_REGIONS){
                return -1;
            }
            result.regions[result.count++] = region;
        }else{
            if(region.base < base){
                base = region.base;
            }
            if(region_end > end){
                end = region_end;
            }
        }
    }
    if(!inserted){
        if(result.count == XOS_MEMBLOCK_MAX_REGIONS){
            return -1;
        }
        result.regions[result.count++] = (xos_memblock_region_t){base, end - base};
    }
    *regions = result;
    return 0;
}

/*
 * 可用区间始终按地址递增排列，采用左闭右开边界，并仅包含完整页面。
 * 此处只记录物理范围，不访问范围内的内存，也不依赖启动期动态分配器。
 */
int xos_memblock_regions_init(xos_memblock_regions_t *available,
                             uint64 base, uint64 size)
{
    uint64 end;
    uint64 start;

    if(available == NULL){
        return -1;
    }
    available->count = 0;
    if(size > (~0UL - base)){
        return -1;
    }
    end = ALIGN_DOWN(base + size, XOS_MEMBLOCK_ALIGN);
    if(base > (~0UL - (XOS_MEMBLOCK_ALIGN - 1))){
        return 0;
    }
    start = ALIGN_UP(base, XOS_MEMBLOCK_ALIGN);
    if(start < end){
        available->regions[0].base = start;
        available->regions[0].size = end - start;
        available->count = 1;
    }
    return 0;
}

/*
 * 从所有可用区间中扣除保留范围；部分覆盖的页面也必须整页排除。
 * 一次连续保留最多将一个区间拆成两段，先检查容量，失败时不修改列表。
 */
int xos_memblock_regions_reserve(xos_memblock_regions_t *available,
                                uint64 reserved_base, uint64 reserved_size)
{
    uint64 reserved_end;
    uint32 index;

    if(available == NULL || available->count > XOS_MEMBLOCK_MAX_REGIONS){
        return -1;
    }
    if(!reserved_size){
        return 0;
    }
    if(reserved_size > (~0UL - reserved_base)){
        return -1;
    }
    reserved_end = reserved_base + reserved_size;
    if(available->count == XOS_MEMBLOCK_MAX_REGIONS){
        for(index = 0; index < available->count; index++){
            xos_memblock_region_t *region = &available->regions[index];
            uint64 end = region->base + region->size;
            if(reserved_base > region->base && reserved_end < end &&
               ALIGN_DOWN(reserved_base, XOS_MEMBLOCK_ALIGN) > region->base &&
               ALIGN_UP(reserved_end, XOS_MEMBLOCK_ALIGN) < end){
                return -1;
            }
        }
    }
    index = 0;
    while(index < available->count){
        xos_memblock_region_t *region = &available->regions[index];
        uint64 start = region->base;
        uint64 end = start + region->size;
        uint64 exclude_start;
        uint64 exclude_end;
        uint32 move_index;

        if(reserved_base >= end || reserved_end <= start){
            index++;
            continue;
        }
        exclude_start = reserved_base > start ? ALIGN_DOWN(reserved_base, XOS_MEMBLOCK_ALIGN) : start;
        exclude_end = reserved_end < end ?
                      ALIGN_UP(reserved_end, XOS_MEMBLOCK_ALIGN) : end;
        if(exclude_start > start && exclude_end < end){
            for(move_index = available->count; move_index > index + 1; move_index--){
                available->regions[move_index] = available->regions[move_index - 1];
            }
            region->size = exclude_start - start;
            available->regions[index + 1].base = exclude_end;
            available->regions[index + 1].size = end - exclude_end;
            available->count++;
            index += 2;
        }else if(exclude_start > start){
            region->size = exclude_start - start;
            index++;
        }else if(exclude_end < end){
            region->base = exclude_end;
            region->size = end - exclude_end;
            index++;
        }else{
            for(move_index = index; move_index + 1 < available->count; move_index++){
                available->regions[move_index] = available->regions[move_index + 1];
            }
            available->count--;
        }
    }
    return 0;
}
