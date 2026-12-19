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

#include "types.h"
#include "xos_zone.h"

#if 0
/*
 * 旧平坦模型保留区：页描述符按整个 zone 的 PFN 跨度连续存放。
 * 本段不参与编译，供对照旧数组索引、空洞标记和伙伴合并流程。
 */
static int page_index_in_zone(const xos_zone_t *zone, const xos_page_t *page,
                              uint32 *index)
{
    uint64 address = (uint64)page;
    uint64 base = (uint64)zone->z_vmempage;
    uint64 bytes = (uint64)zone->z_pfn_cnt * sizeof(xos_page_t);
    if(address < base || address - base >= bytes ||
       (address - base) % sizeof(xos_page_t)){
        return -1;
    }
    *index = (address - base) / sizeof(xos_page_t);
    return 0;
}

/*
 * 调用者持有 zone 锁；按绝对 PFN 判断对齐，确保高阶页物理连续且自然对齐。
 * 先使被释放块头失效，再合并空闲伙伴，防止旧块头被再次当作独立分配释放。
 */
int xos_free_pages(xos_zone_t *zone, xos_page_t *page, int order)
{
    uint32 index;
    uint64 pfn;
    if(zone == NULL || page == NULL || order < 0 || order >= MAX_ORDER ||
       page_index_in_zone(zone, page, &index) < 0 ||
       page->idle_flags != 1 || page->order != order ||
       page->ref_cnt < 0 || page->ref_cnt > 1){
        return -1;
    }
    pfn = zone->start_pfn + index;
    if((pfn & ((1UL << order) - 1)) ||
       (1UL << order) > zone->z_pfn_cnt - index){
        return -1;
    }
    zone->free_pages += 1U << order;
    page->order = -1;
    page->idle_flags = 0;
    page->ref_cnt = 0;
    while(order < MAX_ORDER - 1){
        uint64 buddy_pfn = pfn ^ (1UL << order);
        xos_page_t *buddy;
        if(buddy_pfn < zone->start_pfn || buddy_pfn > zone->end_pfn){
            break;
        }
        buddy = zone->z_vmempage + (buddy_pfn - zone->start_pfn);
        if(buddy->order != order || buddy->idle_flags != 0){
            break;
        }
        list_del(&buddy->list);
        zone->free_area[order].node_nfree--;
        buddy->order = -1;
        if(buddy_pfn < pfn){
            pfn = buddy_pfn;
        }
        order++;
    }
    page = zone->z_vmempage + (pfn - zone->start_pfn);
    page->order = order;
    page->idle_flags = 0;
    page->ref_cnt = 0;
    list_add_back(&page->list, &zone->free_area[order].free_list);
    zone->free_area[order].node_nfree++;
    return 0;
}

/*
 * 分配和释放共用外层 zone 锁；只拆分已在空闲链表中的连续物理块。
 * 空洞描述符从不进入这些链表，因此拆分和合并均不会跨过保留区域。
 */
xos_page_t *xos_get_page(xos_zone_t *zone, int order)
{
    int high_order;
    xos_page_t *page;
    if(zone == NULL || zone->z_vmempage == NULL || !zone->z_pfn_cnt ||
       order < 0 || order >= MAX_ORDER){
        return NULL;
    }
    for(high_order = order; high_order < MAX_ORDER; high_order++){
        dlist_t *head = &zone->free_area[high_order].free_list;
        if(head->next != head){
            break;
        }
    }
    if(high_order == MAX_ORDER){
        return NULL;
    }
    page = list_entry(zone->free_area[high_order].free_list.next, xos_page_t, list);
    list_del(&page->list);
    zone->free_area[high_order].node_nfree--;
    while(high_order > order){
        xos_page_t *buddy;
        high_order--;
        buddy = page + (1U << high_order);
        buddy->order = high_order;
        buddy->idle_flags = 0;
        buddy->ref_cnt = 0;
        list_add_back(&buddy->list, &zone->free_area[high_order].free_list);
        zone->free_area[high_order].node_nfree++;
    }
    page->order = order;
    page->idle_flags = 1;
    page->ref_cnt = 1;
    zone->free_pages -= 1U << order;
    return page;
}

/*
 * 全部描述符先标记为不可分配，只把 available 与本 zone 的交集切块入链。
 * 切块同时受可用区间边界和物理页号对齐约束，不能把空洞误当成连续内存。
 */
int xos_buddy_init(xos_zone_t *zone, int zone_id,
                   const xos_memblock_regions_t *available)
{
    uint32 index;
    uint32 region_index;
    int order;
    if(zone == NULL || zone->z_vmempage == NULL || !zone->z_pfn_cnt ||
       available == NULL || available->count > XOS_MEMBLOCK_MAX_REGIONS ||
       zone_id < 0 || zone_id >= ZONE_MAX ||
       zone->end_pfn < zone->start_pfn ||
       zone->end_pfn - zone->start_pfn + 1 != zone->z_pfn_cnt){
        return -1;
    }
    for(region_index = 0; region_index < available->count; region_index++){
        const xos_memblock_region_t *region = &available->regions[region_index];
        if(!region->size || (region->base & (XOS_PAGE_SIZE - 1)) ||
           (region->size & (XOS_PAGE_SIZE - 1)) ||
           region->size > (~0UL - region->base) ||
           (region_index && region->base < available->regions[region_index - 1].base +
                                            available->regions[region_index - 1].size)){
            return -1;
        }
    }
    zone->free_pages = 0;
    zone->z_vm_cnt = 0;
    for(order = 0; order < MAX_ORDER; order++){
        list_init(&zone->free_area[order].free_list);
        zone->free_area[order].order = order;
        zone->free_area[order].node_nfree = 0;
    }
    for(index = 0; index < zone->z_pfn_cnt; index++){
        xos_page_t *page = &zone->z_vmempage[index];
        *page = (xos_page_t){0};
        page->order = -1;
        page->idle_flags = XOS_PAGE_RESERVED;
        page->zone_type = zone_id;
        list_init(&page->list);
    }
    for(region_index = 0; region_index < available->count; region_index++){
        const xos_memblock_region_t *region = &available->regions[region_index];
        uint64 pfn = region->base >> PAGE_SHIFT;
        uint64 end_pfn = (region->base + region->size) >> PAGE_SHIFT;
        if(pfn < zone->start_pfn){
            pfn = zone->start_pfn;
        }
        if(end_pfn > (uint64)zone->end_pfn + 1){
            end_pfn = (uint64)zone->end_pfn + 1;
        }
        while(pfn < end_pfn){
            xos_page_t *page;
            uint32 block_pages;
            order = MAX_ORDER - 1;
            while(order && ((pfn & ((1UL << order) - 1)) ||
                            (1UL << order) > end_pfn - pfn)){
                order--;
            }
            block_pages = 1U << order;
            for(index = 0; index < block_pages; index++){
                zone->z_vmempage[pfn - zone->start_pfn + index].idle_flags = 0;
            }
            page = zone->z_vmempage + (pfn - zone->start_pfn);
            page->order = order;
            list_add_back(&page->list, &zone->free_area[order].free_list);
            zone->free_area[order].node_nfree++;
            zone->free_pages += block_pages;
            pfn += block_pages;
        }
    }
    zone->z_vm_cnt = zone->free_pages;
    return 0;
}
#endif

/*
 * sparse：描述符先定位所属 section，再用段内偏移恢复真实 PFN。
 * 用整数地址检查外来描述符，不能对不属于同一数组的指针做减法。
 * section 目录启动后只读，地址换算无需额外获取 zone 锁。
 */
const xos_mem_section_t *xos_zone_page_section(const xos_zone_t *zone,
                                             const xos_page_t *page)
{
    uint64 address = (uint64)page;
    uint32 index;
    if(zone == NULL || page == NULL || zone->sections == NULL){
        return NULL;
    }
    for(index = 0; index < zone->section_count; index++){
        const xos_mem_section_t *section = &zone->sections[index];
        uint64 base = (uint64)section->pages;
        if(address >= base && address - base < section->nr_pages * sizeof(xos_page_t) &&
           !((address - base) % sizeof(xos_page_t))){
            return section;
        }
    }
    return NULL;
}

/* RAM 与 zone 目录共用转换规则；验证数组归属后才计算段内偏移。 */
uint64 xos_mem_sections_page_to_pfn(const xos_mem_section_t *sections,
                                   uint32 count, const xos_page_t *page)
{
    xos_zone_t view = {0};
    view.sections = sections;
    view.section_count = count;
    return xos_zone_page_to_pfn(&view, page);
}

/*
 * section 内的数组下标才等于物理页偏移，不能把紧凑排列的不同数组相减。
 * 非法描述符返回哨兵页号，调用者必须在用作实际物理地址前保证转换有效。
 */
uint64 xos_zone_page_to_pfn(const xos_zone_t *zone, const xos_page_t *page)
{
    const xos_mem_section_t *section = xos_zone_page_section(zone, page);
    if(section == NULL){
        return XOS_INVALID_PFN;
    }
    return section->start_pfn + ((uint64)page - (uint64)section->pages) / sizeof(xos_page_t);
}

/*
 * PFN 目录有序，二分查找后仍须验证段尾，空洞及元数据页返回 NULL。
 */
xos_page_t *xos_zone_pfn_to_page(const xos_zone_t *zone, uint64 pfn)
{
    if(zone == NULL){
        return NULL;
    }
    return xos_mem_sections_pfn_to_page(zone->sections, zone->section_count, pfn);
}

xos_page_t *xos_mem_sections_pfn_to_page(const xos_mem_section_t *sections,
                                       uint32 count, uint64 pfn)
{
    uint32 low = 0;
    uint32 high = count;
    if(sections == NULL){
        return NULL;
    }
    while(low < high){
        uint32 middle = low + (high - low) / 2;
        const xos_mem_section_t *section = &sections[middle];
        if(pfn < section->start_pfn){
            high = middle;
        }else if(pfn - section->start_pfn >= section->nr_pages){
            low = middle + 1;
        }else{
            return section->pages + (pfn - section->start_pfn);
        }
    }
    return NULL;
}

/*
 * 先把全部实际 RAM 描述符初始化为 reserved，再由 buddy 初始化可分配子区间。
 * 保留页没有所属分配 zone，order=-1、引用为零，不能作为已分配块释放。
 * 此时元数据已映射；只写描述符，不访问其描述的固件或 no-map 页面内容。
 */
void xos_ram_pages_init(const xos_zone_plan_t *plan)
{
    uint32 section_index;
    for(section_index = 0; section_index < plan->ram_section_count; section_index++){
        const xos_mem_section_t *section = &plan->ram_sections[section_index];
        uint64 index;
        for(index = 0; index < section->nr_pages; index++){
            xos_page_t *page = &section->pages[index];
            *page = (xos_page_t){0};
            page->order = -1;
            page->idle_flags = XOS_PAGE_RESERVED;
            page->zone_type = ZONE_RESERVED;
            list_init(&page->list);
        }
    }
}

/*
 * 调用者持有 zone 锁；按绝对 PFN 判断对齐，确保高阶页物理连续且自然对齐。
 * 先使被释放块头失效，再合并空闲伙伴，防止旧块头被再次当作独立分配释放。
 */
int xos_free_pages(xos_zone_t *zone, xos_page_t *page, int order)
{
    const xos_mem_section_t *section;
    uint64 pfn;
    if(zone == NULL || page == NULL || order < 0 || order >= MAX_ORDER ||
       (section = xos_zone_page_section(zone, page)) == NULL ||
       page->idle_flags != 1 || page->order != order ||
       page->ref_cnt < 0 || page->ref_cnt > 1){
        return -1;
    }
    pfn = xos_zone_page_to_pfn(zone, page);
    if((pfn & ((1UL << order) - 1)) ||
       (1UL << order) > section->nr_pages - (pfn - section->start_pfn)){
        return -1;
    }
    zone->free_pages += 1U << order;
    page->order = -1;
    page->idle_flags = 0;
    page->ref_cnt = 0;
    while(order < MAX_ORDER - 1){
        uint64 buddy_pfn = pfn ^ (1UL << order);
        xos_page_t *buddy;
        if(buddy_pfn < section->start_pfn ||
           buddy_pfn - section->start_pfn >= section->nr_pages){
            break;
        }
        buddy = section->pages + (buddy_pfn - section->start_pfn);
        if(buddy->order != order || buddy->idle_flags != 0){
            break;
        }
        list_del(&buddy->list);
        zone->free_area[order].node_nfree--;
        buddy->order = -1;
        if(buddy_pfn < pfn){
            pfn = buddy_pfn;
        }
        order++;
    }
    page = section->pages + (pfn - section->start_pfn);
    page->order = order;
    page->idle_flags = 0;
    page->ref_cnt = 0;
    list_add_back(&page->list, &zone->free_area[order].free_list);
    zone->free_area[order].node_nfree++;
    return 0;
}

/*
 * 分配和释放共用外层 zone 锁；只拆分已在空闲链表中的连续物理块。
 * 每个块完全位于一个 section 内，段内指针偏移才代表连续物理页。
 */
xos_page_t *xos_get_page(xos_zone_t *zone, int order)
{
    int high_order;
    xos_page_t *page;
    if(zone == NULL || zone->sections == NULL || !zone->section_count ||
       order < 0 || order >= MAX_ORDER){
        return NULL;
    }
    for(high_order = order; high_order < MAX_ORDER; high_order++){
        dlist_t *head = &zone->free_area[high_order].free_list;
        if(head->next != head){
            break;
        }
    }
    if(high_order == MAX_ORDER){
        return NULL;
    }
    page = list_entry(zone->free_area[high_order].free_list.next, xos_page_t, list);
    list_del(&page->list);
    zone->free_area[high_order].node_nfree--;
    while(high_order > order){
        xos_page_t *buddy;
        high_order--;
        buddy = page + (1U << high_order);
        buddy->order = high_order;
        buddy->idle_flags = 0;
        buddy->ref_cnt = 0;
        list_add_back(&buddy->list, &zone->free_area[high_order].free_list);
        zone->free_area[high_order].node_nfree++;
    }
    page->order = order;
    page->idle_flags = 1;
    page->ref_cnt = 1;
    zone->free_pages -= 1U << order;
    return page;
}

/*
 * 先验证 section 全部落在可用区间内，再初始化描述符和空闲链表。
 * 一个 section 对应一个连续段；初始化及后续合并都不能跨段借用描述符。
 * 物理区间和描述符存储均不得重叠；全部验证完成前不修改页状态，避免部分初始化。
 */
int xos_buddy_init(xos_zone_t *zone, int zone_id,
                   const xos_memblock_regions_t *available)
{
    uint32 section_index;
    uint64 total = 0;
    int order;
    if(zone == NULL || zone->sections == NULL || !zone->section_count ||
       zone->section_count > XOS_MAX_MEM_SECTIONS || available == NULL ||
       !available->count || available->count > XOS_MEMBLOCK_MAX_REGIONS ||
       zone_id < 0 || zone_id >= ZONE_MAX){
        return -1;
    }
    for(section_index = 0; section_index < available->count; section_index++){
        const xos_memblock_region_t *region = &available->regions[section_index];
        if(!region->size || (region->base & (XOS_PAGE_SIZE - 1)) ||
           (region->size & (XOS_PAGE_SIZE - 1)) ||
           region->size > (~0UL - region->base) ||
           (section_index && region->base < available->regions[section_index - 1].base +
                                            available->regions[section_index - 1].size)){
            return -1;
        }
    }
    for(section_index = 0; section_index < zone->section_count; section_index++){
        const xos_mem_section_t *section = &zone->sections[section_index];
        uint32 region_index;
        uint32 previous;
        int contained = 0;
        if(section->pages == NULL || ((uint64)section->pages % _Alignof(xos_page_t)) ||
           !section->nr_pages ||
           section->start_pfn < zone->start_pfn || section->start_pfn > zone->end_pfn ||
           section->nr_pages > (uint64)zone->end_pfn + 1 - section->start_pfn ||
           (section_index && section->start_pfn < zone->sections[section_index - 1].start_pfn +
                                                               zone->sections[section_index - 1].nr_pages)){
            return -1;
        }
        uint64 address = (uint64)section->pages;
        uint64 bytes = section->nr_pages * sizeof(xos_page_t);
        if(bytes > ~0UL - address){
            return -1;
        }
        for(previous = 0; previous < section_index; previous++){
            const xos_mem_section_t *other = &zone->sections[previous];
            uint64 other_address = (uint64)other->pages;
            if(address < other_address + other->nr_pages * sizeof(xos_page_t) &&
               other_address < address + bytes){
                return -1;
            }
        }
        for(region_index = 0; region_index < available->count; region_index++){
            const xos_memblock_region_t *region = &available->regions[region_index];
            uint64 first = region->base >> PAGE_SHIFT;
            uint64 count = region->size >> PAGE_SHIFT;
            if(section->start_pfn >= first && section->start_pfn - first < count &&
               section->nr_pages <= count - (section->start_pfn - first)){
                contained = 1;
                break;
            }
        }
        if(!contained){
            return -1;
        }
        total += section->nr_pages;
    }
    if(total != zone->z_pfn_cnt){
        return -1;
    }
    zone->free_pages = 0;
    zone->z_vm_cnt = 0;
    for(order = 0; order < MAX_ORDER; order++){
        list_init(&zone->free_area[order].free_list);
        zone->free_area[order].order = order;
        zone->free_area[order].node_nfree = 0;
    }
    for(section_index = 0; section_index < zone->section_count; section_index++){
        const xos_mem_section_t *section = &zone->sections[section_index];
        uint64 index;
        uint64 pfn = section->start_pfn;
        uint64 end_pfn = pfn + section->nr_pages;
        for(index = 0; index < section->nr_pages; index++){
            xos_page_t *page = &section->pages[index];
            *page = (xos_page_t){0};
            page->order = -1;
            page->zone_type = zone_id;
            list_init(&page->list);
        }
        while(pfn < end_pfn){
            xos_page_t *page = section->pages + (pfn - section->start_pfn);
            order = MAX_ORDER - 1;
            while(order && ((pfn & ((1UL << order) - 1)) ||
                            (1UL << order) > end_pfn - pfn)){
                order--;
            }
            page->order = order;
            list_add_back(&page->list, &zone->free_area[order].free_list);
            zone->free_area[order].node_nfree++;
            zone->free_pages += 1U << order;
            pfn += 1UL << order;
        }
    }
    zone->z_vm_cnt = zone->free_pages;
    return 0;
}
