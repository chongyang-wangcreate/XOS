/********************************************************
    
    development started:2026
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

/*
    2026.10 重新优化zone 管理，替换原来的平坦模型
*/
#include "types.h"
#include "string.h"
#include "xos_zone.h"

#if 0
/*
 * 旧平坦模型完整保留。
 * 保留平坦 PFN 描述符数组以兼容已有地址换算，但只将真实可用页面计入配额。
 * 描述符必须存放在某一段连续可用内存中，先按整个跨度估算上界并扣除，
 * 再按可用页数划分 DMA、内核和用户区域，避免保留区导致某一类区域被掏空。
 */
int xos_zone_plan_build(const xos_memblock_regions_t *available,
                        xos_zone_plan_t *plan)
{
    static const char *names[ZONE_MAX] = {"dma", "kernel", "user"};
    uint64 span_start;
    uint64 span_end = 0;
    uint64 metadata_size;
    uint64 desc_cursor;
    uint64 cursor;
    uint64 quotas[ZONE_MAX];
    uint64 pages = 0;
    uint32 index;
    uint32 region_index = 0;
    int zone_id;
    int found = 0;

    if(available == NULL || plan == NULL || !available->count ||
       available->count > XOS_MEMBLOCK_MAX_REGIONS){
        return -1;
    }
    *plan = (xos_zone_plan_t){0};
    for(index = 0; index < available->count; index++){
        const xos_memblock_region_t *region = &available->regions[index];
        if(!region->size || (region->base & (XOS_PAGE_SIZE - 1)) ||
           (region->size & (XOS_PAGE_SIZE - 1)) ||
           region->base < PHYS_MEM_START || region->base > PHYS_MEM_END ||
           region->size - 1 > PHYS_MEM_END - region->base ||
           (index && region->base < span_end)){
            return -1;
        }
        span_end = region->base + region->size;
    }
    span_start = available->regions[0].base;
    metadata_size = ALIGN_UP(((span_end - span_start) >> PAGE_SHIFT) *
                             sizeof(xos_page_t), XOS_PAGE_SIZE) + ZONE_MAX * XOS_PAGE_SIZE;
    for(index = 0; index < available->count; index++){
        if(available->regions[index].size >= metadata_size){
            plan->metadata.base = available->regions[index].base;
            plan->metadata.size = metadata_size;
            found = 1;
            break;
        }
    }
    if(!found){
        return -1;
    }
    plan->available = *available;
    if(xos_memblock_regions_reserve(&plan->available, plan->metadata.base,
                                    plan->metadata.size) < 0){
        return -1;
    }
    for(index = 0; index < plan->available.count; index++){
        pages += plan->available.regions[index].size >> PAGE_SHIFT;
    }
    if(pages < ZONE_MAX){
        return -1;
    }
    quotas[ZONE_DMA] = pages >> 5;
    if(!quotas[ZONE_DMA]){
        quotas[ZONE_DMA] = 1;
    }
    quotas[ZONE_KERNEL] = ((pages - quotas[ZONE_DMA]) * 3) / 5;
    quotas[ZONE_USER] = pages - quotas[ZONE_DMA] - quotas[ZONE_KERNEL];
    cursor = plan->available.regions[0].base;
    desc_cursor = plan->metadata.base;
    for(zone_id = 0; zone_id < ZONE_MAX; zone_id++){
        xos_zone_layout_t *layout = &plan->layouts[zone_id];
        uint64 remaining = quotas[zone_id];
        uint64 desc_size;

        layout->zone_id = zone_id;
        layout->name = names[zone_id];
        layout->start = cursor;
        layout->available_pages = remaining;
        while(remaining){
            const xos_memblock_region_t *region =
                &plan->available.regions[region_index];
            uint64 end = region->base + region->size;
            uint64 take = (end - cursor) >> PAGE_SHIFT;
            if(take > remaining){
                take = remaining;
            }
            cursor += take << PAGE_SHIFT;
            remaining -= take;
            layout->end = cursor - 1;
            if(cursor == end){
                region_index++;
                if(region_index < plan->available.count){
                    cursor = plan->available.regions[region_index].base;
                }
            }
        }
        layout->size = layout->end - layout->start + 1;
        desc_size = ALIGN_UP((layout->size >> PAGE_SHIFT) * sizeof(xos_page_t),
                             XOS_PAGE_SIZE);
        if(desc_size > plan->metadata.base + plan->metadata.size - desc_cursor){
            return -1;
        }
        layout->page_array = P2V(desc_cursor);
        desc_cursor += desc_size;
        layout->page_array_end = P2V(desc_cursor);
    }
    plan->managed_pages = pages;
    return 0;
}
#endif

#if 0
/*
 * 旧连续元数据 sparse 方案保留对照，不参与编译。
 * 只为实际可分配页建立 sparse section，物理空洞不消耗页描述符。
 * 元数据仍放在一个连续区间，先扣除其自身占用，再按可用页数划分 zone。
 */
int xos_zone_plan_build(const xos_memblock_regions_t *available,
                        xos_zone_plan_t *plan)
{
    static const char *names[ZONE_MAX] = {"dma", "kernel", "user"};
    uint64 span_end = 0;
    uint64 metadata_size;
    uint64 desc_cursor;
    uint64 cursor;
    uint64 quotas[ZONE_MAX];
    uint64 pages = 0;
    uint32 index;
    uint32 region_index = 0;
    int zone_id;
    int found = 0;

    if(available == NULL || plan == NULL || !available->count ||
       available->count > XOS_MEMBLOCK_MAX_REGIONS){
        return -1;
    }
    *plan = (xos_zone_plan_t){0};
    for(index = 0; index < available->count; index++){
        const xos_memblock_region_t *region = &available->regions[index];
        if(!region->size || (region->base & (XOS_PAGE_SIZE - 1)) ||
           (region->size & (XOS_PAGE_SIZE - 1)) ||
           region->base < LINEAR_PHYS_START || region->base >= LINEAR_PHYS_LIMIT ||
           region->size > LINEAR_PHYS_LIMIT - region->base ||
           (index && region->base < span_end)){
            return -1;
        }
        span_end = region->base + region->size;
        pages += region->size >> PAGE_SHIFT;
    }
    /*
     * m 个元数据页只需描述剩下的 N-m 页：m*PAGE >= (N-m)*sizeof(page)。
     * 各 section 紧密排列，不逐段页对齐，因此只需一次向上取整。
     */
    metadata_size = ((pages * sizeof(xos_page_t) + XOS_PAGE_SIZE +
                     sizeof(xos_page_t) - 1) /
                    (XOS_PAGE_SIZE + sizeof(xos_page_t))) << PAGE_SHIFT;
    for(index = 0; index < available->count; index++){
        if(available->regions[index].size >= metadata_size){
            plan->metadata.base = available->regions[index].base;
            plan->metadata.size = metadata_size;
            found = 1;
            break;
        }
    }
    if(!found){
        return -1;
    }
    /*
     * 从实际可用区间移除元数据，后续配额和 section 均不能再次覆盖这些页。
     * 当前要求单段容纳元数据；找不到足够连续空间时明确失败，不丢弃其余 RAM。
     */
    plan->available = *available;
    if(xos_memblock_regions_reserve(&plan->available, plan->metadata.base,
                                    plan->metadata.size) < 0){
        return -1;
    }
    pages = 0;
    for(index = 0; index < plan->available.count; index++){
        pages += plan->available.regions[index].size >> PAGE_SHIFT;
    }
    if(pages < ZONE_MAX){
        return -1;
    }
    quotas[ZONE_DMA] = pages >> 5;
    if(!quotas[ZONE_DMA]){
        quotas[ZONE_DMA] = 1;
    }
    quotas[ZONE_KERNEL] = ((pages - quotas[ZONE_DMA]) * 3) / 5;
    quotas[ZONE_USER] = pages - quotas[ZONE_DMA] - quotas[ZONE_KERNEL];
    cursor = plan->available.regions[0].base;
    desc_cursor = plan->metadata.base;
    /*
     * zone 配额按真实页面消耗；碰到空洞跳到下一可用区间。
     * 每遇可用区间边界或 zone 分界就建立新 section，避免一个描述符数组跨洞。
     */
    for(zone_id = 0; zone_id < ZONE_MAX; zone_id++){
        xos_zone_layout_t *layout = &plan->layouts[zone_id];
        uint64 remaining = quotas[zone_id];

        layout->zone_id = zone_id;
        layout->name = names[zone_id];
        layout->start = cursor;
        layout->available_pages = remaining;
        layout->sections = &plan->sections[plan->section_count];
        while(remaining){
            const xos_memblock_region_t *region =
                &plan->available.regions[region_index];
            uint64 end = region->base + region->size;
            uint64 take = (end - cursor) >> PAGE_SHIFT;
            if(take > remaining){
                take = remaining;
            }
            if(plan->section_count >= XOS_MAX_MEM_SECTIONS ||
               take * sizeof(xos_page_t) >
               plan->metadata.base + plan->metadata.size - desc_cursor){
                return -1;
            }
            xos_mem_section_t *section = &plan->sections[plan->section_count++];
            section->start_pfn = cursor >> PAGE_SHIFT;
            section->nr_pages = take;
            section->pages = P2V(desc_cursor);
            desc_cursor += take * sizeof(xos_page_t);
            layout->section_count++;
            cursor += take << PAGE_SHIFT;
            remaining -= take;
            layout->end = cursor - 1;
            if(cursor == end){
                region_index++;
                if(region_index < plan->available.count){
                    cursor = plan->available.regions[region_index].base;
                }
            }
        }
        layout->size = layout->end - layout->start + 1;
    }
    plan->managed_pages = pages;
    return 0;
}
#endif

/*
 * 优先寻找能容纳全部元数据的连续段，保持普通启动的布局和紧凑程度。
 * 找不到时从各可用段前缀预留；只削短或删除区间，不增加 available 目录容量。
 * 单个描述符不能横跨物理空洞，因此容量必须逐段取整，不能只比较总字节数。
 */
static int reserve_metadata(const xos_memblock_regions_t *input,
                             uint64 pages, uint64 *capacity,
                             xos_zone_plan_t *plan)
{
    uint64 remaining = pages << PAGE_SHIFT;
    uint32 index;
    uint32 first = 0;
    memset(&plan->metadata_regions,0,sizeof(xos_memblock_regions_t));
    plan->available = *input;
    plan->metadata_bytes = remaining;
    *capacity = 0;
    for(index = 0; index < input->count; index++){
        if(input->regions[index].size >= remaining){
            first = index;
            break;
        }
    }
    for(index = first; index < input->count && remaining; index++){
        const xos_memblock_region_t *region = &input->regions[index];
        uint64 bytes = region->size < remaining ? region->size : remaining;
        xos_memblock_region_t *metadata_region =
            &plan->metadata_regions.regions[plan->metadata_regions.count];
        /*
         * base 和 size 属于同一条元数据区间记录，完整填写后再增加计数。
         * 分别递增会产生不完整区间，使后续 RAM 描述符布局无法建立。
         */
        metadata_region->base = region->base;
        metadata_region->size = bytes;
        plan->metadata_regions.count++;
        if(xos_memblock_regions_reserve(&plan->available, region->base, bytes) < 0){
            return -1;
        }
        *capacity += bytes / sizeof(xos_page_t);
        remaining -= bytes;
    }
    return remaining ? -1 : 0;
}

/*
 * 先验证真实 RAM 目录，再预留描述符存储。首次按连续布局估算元数据页数；
 * 分散存储时可能有段尾不足一个描述符的空间，逐次增加预留页直到容量足够。
 * 所有元数据页均从 available 排除，元数据自身没有 page 描述符。
 * 失败只留下不可发布的启动规划，调用者不得使用失败结果初始化分配器。
 */
#if 0
/* 上一版只为可分配页建立描述符，保留作对照。 */
int xos_zone_plan_build(const xos_memblock_regions_t *available,
                        xos_zone_plan_t *plan)
{
    static const char *names[ZONE_MAX] = {"dma", "kernel", "user"};
    uint64 span_end = 0;
    uint64 pages = 0;
    uint64 metadata_pages;
    uint64 capacity;
    uint64 cursor;
    uint64 desc_cursor;
    uint64 quotas[ZONE_MAX];
    uint32 index;
    uint32 region_index = 0;
    uint32 metadata_index = 0;
    int zone_id;

    if(available == NULL || plan == NULL || !available->count ||
       available->count > XOS_MEMBLOCK_MAX_REGIONS){
        return -1;
    }
    *plan = (xos_zone_plan_t){0};
    for(index = 0; index < available->count; index++){
        const xos_memblock_region_t *region = &available->regions[index];
        if(!region->size || (region->base & (XOS_PAGE_SIZE - 1)) ||
           (region->size & (XOS_PAGE_SIZE - 1)) ||
           region->base < LINEAR_PHYS_START || region->base >= LINEAR_PHYS_LIMIT ||
           region->size > LINEAR_PHYS_LIMIT - region->base ||
           (index && region->base < span_end)){
            return -1;
        }
        span_end = region->base + region->size;
        pages += region->size >> PAGE_SHIFT;
    }
    metadata_pages = (pages * sizeof(xos_page_t) + XOS_PAGE_SIZE +
                      sizeof(xos_page_t) - 1) /
                     (XOS_PAGE_SIZE + sizeof(xos_page_t));
    for(;; metadata_pages++){
        if(metadata_pages >= pages || pages - metadata_pages < ZONE_MAX ||
           reserve_metadata(available, metadata_pages, &capacity, plan) < 0){
            return -1;
        }
        if(capacity >= pages - metadata_pages){
            break;
        }
    }
    pages -= metadata_pages;
    quotas[ZONE_DMA] = pages >> 5;
    if(!quotas[ZONE_DMA]){
        quotas[ZONE_DMA] = 1;
    }
    quotas[ZONE_KERNEL] = ((pages - quotas[ZONE_DMA]) * 3) / 5;
    quotas[ZONE_USER] = pages - quotas[ZONE_DMA] - quotas[ZONE_KERNEL];
    cursor = plan->available.regions[0].base;
    desc_cursor = plan->metadata_regions.regions[0].base;

    /*
     * 物理页游标与描述符存储游标独立前进；任一游标遇到空洞都切出新 section。
     * 只有 section 内的描述符数组才对应连续 PFN，伙伴算法无需跨数组运算。
     * 描述符存储可以来自与被描述物理页不同的 bank，先统一映射再访问。
     */
    for(zone_id = 0; zone_id < ZONE_MAX; zone_id++){
        xos_zone_layout_t *layout = &plan->layouts[zone_id];
        uint64 remaining = quotas[zone_id];
        layout->zone_id = zone_id;
        layout->name = names[zone_id];
        layout->start = cursor;
        layout->available_pages = remaining;
        layout->sections = &plan->sections[plan->section_count];
        while(remaining){
            const xos_memblock_region_t *region = &plan->available.regions[region_index];
            const xos_memblock_region_t *metadata = &plan->metadata_regions.regions[metadata_index];
            uint64 end = region->base + region->size;
            uint64 metadata_end = metadata->base + metadata->size;
            uint64 descriptor_slots = (metadata_end - desc_cursor) / sizeof(xos_page_t);
            uint64 take = (end - cursor) >> PAGE_SHIFT;
            if(!descriptor_slots){
                metadata_index++;
                if(metadata_index >= plan->metadata_regions.count){
                    return -1;
                }
                desc_cursor = plan->metadata_regions.regions[metadata_index].base;
                continue;
            }
            if(take > remaining){
                take = remaining;
            }
            if(take > descriptor_slots){
                take = descriptor_slots;
            }
            if(plan->section_count >= XOS_MAX_MEM_SECTIONS){
                return -1;
            }
            xos_mem_section_t *section = &plan->sections[plan->section_count++];
            section->start_pfn = cursor >> PAGE_SHIFT;
            section->nr_pages = take;
            section->pages = P2V(desc_cursor);
            desc_cursor += take * sizeof(xos_page_t);
            layout->section_count++;
            cursor += take << PAGE_SHIFT;
            remaining -= take;
            layout->end = cursor - 1;
            if(cursor == end){
                region_index++;
                if(region_index < plan->available.count){
                    cursor = plan->available.regions[region_index].base;
                }
            }
        }
        layout->size = layout->end - layout->start + 1;
    }
    plan->managed_pages = pages;
    return 0;
}
#endif

/* 统计经过排序、对齐和物理范围检查的区间页数。 */
static int count_region_pages(const xos_memblock_regions_t *regions, uint64 *page_count)
{
    uint64 previous_end = 0;
    uint32 index;
    if(regions == NULL || !regions->count || regions->count > XOS_MEMBLOCK_MAX_REGIONS){
        return -1;
    }
    *page_count = 0;
    for(index = 0; index < regions->count; index++){
        const xos_memblock_region_t *region = &regions->regions[index];
        if(!region->size || (region->base & (XOS_PAGE_SIZE - 1)) ||
           (region->size & (XOS_PAGE_SIZE - 1)) || region->base < LINEAR_PHYS_START ||
           region->base >= LINEAR_PHYS_LIMIT || region->size > LINEAR_PHYS_LIMIT - region->base ||
           (index && region->base < previous_end)){
            return -1;
        }
        previous_end = region->base + region->size;
        *page_count += region->size >> PAGE_SHIFT;
    }
    return 0;
}

/* 每个可用区间必须完整落在一个真实 RAM bank 中，不能跨物理空洞。 */
static int validate_available_banks(const xos_memblock_regions_t *banks,
                                    const xos_memblock_regions_t *available)
{
    uint32 bank_index = 0;
    uint32 available_index;
    for(available_index = 0; available_index < available->count; available_index++){
        const xos_memblock_region_t *available_region =
            &available->regions[available_index];
        uint64 available_end = available_region->base + available_region->size;
        while(bank_index < banks->count &&
              banks->regions[bank_index].base + banks->regions[bank_index].size <=
              available_region->base){
            bank_index++;
        }
        if(bank_index >= banks->count ||
           available_region->base < banks->regions[bank_index].base ||
           available_end > banks->regions[bank_index].base + banks->regions[bank_index].size){
            return -1;
        }
    }
    return 0;
}

/* RAM 描述符连续存放于单个元数据段内，绝不让一个 section 跨物理空洞。 */
static int build_ram_sections(const xos_memblock_regions_t *banks,
                              xos_zone_plan_t *plan)
{
    uint64 next_pfn;
    uint64 remaining_pages;
    uint64 section_pages;
    xos_mem_section_t *section;
    uint32 metadata_index = 0;
    uint32 bank_index;
    uint64 metadata_end;
    uint64 remaining_desc_capacity;
    const xos_memblock_region_t *metadata;
    uint64 descriptor_pa = plan->metadata_regions.regions[0].base;

    for(bank_index = 0; bank_index < banks->count; bank_index++){
         next_pfn = banks->regions[bank_index].base >> PAGE_SHIFT;
         remaining_pages = banks->regions[bank_index].size >> PAGE_SHIFT;
        while(remaining_pages){
             metadata = &plan->metadata_regions.regions[metadata_index];
             metadata_end = metadata->base + metadata->size;
             remaining_desc_capacity = (metadata_end - descriptor_pa) / sizeof(xos_page_t);

            if(!remaining_desc_capacity){
                metadata_index++;
                if(metadata_index >= plan->metadata_regions.count){
                    return -1;
                }
                descriptor_pa = plan->metadata_regions.regions[metadata_index].base;
                continue;
            }
            if(plan->ram_section_count >= XOS_MAX_RAM_SECTIONS){
                return -1;
            }
            section_pages = remaining_pages < remaining_desc_capacity ?
                            remaining_pages : remaining_desc_capacity;
            section = &plan->ram_sections[plan->ram_section_count++];
            section->start_pfn = next_pfn;
            section->nr_pages = section_pages;
            section->pages = P2V(descriptor_pa);
            descriptor_pa += section_pages * sizeof(xos_page_t);
            next_pfn += section_pages;
            remaining_pages -= section_pages;
        }
    }
    return 0;
}

/* 配额只按扣除元数据后的可分配页数计算，保持既有 DMA/内核/用户比例。 */
static void calculate_zone_quotas(uint64 managed_pages, uint64 quotas[ZONE_MAX])
{
    quotas[ZONE_DMA] = managed_pages >> 5;
    if(!quotas[ZONE_DMA]){
        quotas[ZONE_DMA] = 1;
    }
    quotas[ZONE_KERNEL] = ((managed_pages - quotas[ZONE_DMA]) * 3) / 5;
    quotas[ZONE_USER] = managed_pages - quotas[ZONE_DMA] - quotas[ZONE_KERNEL];
}

/* 把可用 RAM 切成 zone section；边界同时服从 bank 和 RAM 描述符 section。 */
static int build_zone_sections(xos_zone_plan_t *plan,
                               const uint64 quotas[ZONE_MAX])
{
    static const char *zone_names[ZONE_MAX] = {"dma", "kernel", "user"};
    uint32 available_index = 0;
    uint32 ram_section_index = 0;
    uint64 physical_cursor = plan->available.regions[0].base;
    int zone_id;
    for(zone_id = 0; zone_id < ZONE_MAX; zone_id++){
        xos_zone_layout_t *layout = &plan->layouts[zone_id];
        uint64 remaining_pages = quotas[zone_id];
        layout->zone_id = zone_id;
        layout->name = zone_names[zone_id];
        layout->start = physical_cursor;
        layout->available_pages = remaining_pages;
        layout->sections = &plan->sections[plan->section_count];
        while(remaining_pages){
            const xos_memblock_region_t *available_region;
            const xos_mem_section_t *ram_section;
            uint64 current_pfn = physical_cursor >> PAGE_SHIFT;
            uint64 available_end;
            uint64 ram_section_end;
            uint64 section_pages;
            xos_mem_section_t *zone_section;
            while(ram_section_index < plan->ram_section_count &&
                  current_pfn >= plan->ram_sections[ram_section_index].start_pfn +
                                 plan->ram_sections[ram_section_index].nr_pages){
                ram_section_index++;
            }
            if(available_index >= plan->available.count ||
               ram_section_index >= plan->ram_section_count ||
               plan->section_count >= XOS_MAX_MEM_SECTIONS){
                return -1;
            }
            available_region = &plan->available.regions[available_index];
            ram_section = &plan->ram_sections[ram_section_index];
            available_end = available_region->base + available_region->size;
            ram_section_end = ram_section->start_pfn + ram_section->nr_pages;
            if(physical_cursor < available_region->base || physical_cursor >= available_end ||
               current_pfn < ram_section->start_pfn || current_pfn >= ram_section_end){
                return -1;
            }
            section_pages = (available_end - physical_cursor) >> PAGE_SHIFT;
            if(section_pages > ram_section_end - current_pfn){
                section_pages = ram_section_end - current_pfn;
            }
            if(section_pages > remaining_pages){
                section_pages = remaining_pages;
            }
            zone_section = &plan->sections[plan->section_count++];
            zone_section->start_pfn = current_pfn;
            zone_section->nr_pages = section_pages;
            zone_section->pages = ram_section->pages +
                                  (current_pfn - ram_section->start_pfn);
            layout->section_count++;
            physical_cursor += section_pages << PAGE_SHIFT;
            remaining_pages -= section_pages;
            layout->end = physical_cursor - 1;
            if(physical_cursor == available_end){
                available_index++;
                if(available_index < plan->available.count){
                    physical_cursor = plan->available.regions[available_index].base;
                }
            }
        }
        layout->size = layout->end - layout->start + 1;
    }
    return 0;
}

/*
 * RAM 目录覆盖实际 bank，包括内核、DTB、固件保留区和元数据自身。
 * 描述符容量按全部 RAM 页计算，不再因扣除元数据而减少；空洞仍不占描述符。
 * zone 目录只是 RAM 描述符的可分配子视图，不为同一个 PFN 创建第二份 page。
 */
int xos_zone_plan_build_ram(const xos_memblock_regions_t *banks,
                           const xos_memblock_regions_t *available,
                           xos_zone_plan_t *plan)
{
    uint64 ram_page_count;
    uint64 available_page_count;
    uint64 metadata_page_count;
    uint64 metadata_descriptor_capacity;
    uint64 quotas[ZONE_MAX];
    if(plan == NULL || count_region_pages(banks, &ram_page_count) < 0 ||
       count_region_pages(available, &available_page_count) < 0){
        return -1;
    }
    memset(plan,0,sizeof(*plan));
    if(validate_available_banks(banks, available) < 0){
        return -1;
    }
    metadata_page_count = (ram_page_count * sizeof(xos_page_t) + XOS_PAGE_SIZE - 1) >> PAGE_SHIFT;
    /*判断元数据是否超过可用page,
      扣除元数据后剩下的页数必须至少够 ZONE_MAX 个 zone 每个分一页,
    */
    for(;; metadata_page_count++){
        if(metadata_page_count >= available_page_count ||
           available_page_count - metadata_page_count < ZONE_MAX ||
           reserve_metadata(available, metadata_page_count,
                            &metadata_descriptor_capacity, plan) < 0){
            return -1;
        }
        if(metadata_descriptor_capacity >= ram_page_count){
            break;
        }
    }
    if(build_ram_sections(banks, plan) < 0){
        return -1;
    }
    plan->described_pages = ram_page_count;
    plan->managed_pages = available_page_count - metadata_page_count;
    calculate_zone_quotas(plan->managed_pages, quotas);
    if(build_zone_sections(plan, quotas) < 0){
        return -1;
    }
    return 0;
}

/* 无额外保留区的调用者以 available 作为完整 RAM 目录。*/
int xos_zone_plan_build(const xos_memblock_regions_t *available, xos_zone_plan_t *plan)
{
    return xos_zone_plan_build_ram(available, available, plan);
}
