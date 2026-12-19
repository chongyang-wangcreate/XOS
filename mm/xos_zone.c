/********************************************************
    
    development start:2024
    All rights reserved
    author :wangchongyang
    email:rockywang599@gmail.com

    This program is free software; you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation; either version 2 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.
    
    Copyright (c) 2024 - 2025 wangchongyang

********************************************************/

#include "types.h"
#include "xos_zone.h"
#include "printk.h"

xos_zone_t zone_normal = {0};
xos_zone_t zone_user = {0};
xos_zone_t zone_dma = {0};
int g_zone_layout_set_done;

static xos_zone_plan_t zone_plan;
static int page_descriptors_ready;

/*
 * 全 RAM 目录允许反查保留页；不读取外来指针中的字段，避免非法解引用。
 * 规划完成不代表描述符已经可访问，只有初始化全部成功后才公开查询接口。
 */
uint64 xos_page_to_pfn(const xos_page_t *page)
{
    if(!page_descriptors_ready){
        return XOS_INVALID_PFN;
    }
    return xos_mem_sections_page_to_pfn(zone_plan.ram_sections,
                                       zone_plan.ram_section_count, page);
}

xos_page_t *xos_pfn_to_page(uint64 pfn)
{
    if(!page_descriptors_ready){
        return NULL;
    }
    return xos_mem_sections_pfn_to_page(zone_plan.ram_sections,
                                       zone_plan.ram_section_count, pfn);
}

const xos_zone_plan_t *xos_get_zone_plan(void)
{
    return g_zone_layout_set_done ? &zone_plan : NULL;
}

const xos_zone_layout_t *xos_get_zone_layouts(int *count)
{
    if(count != NULL){
        *count = g_zone_layout_set_done ? ZONE_MAX : 0;
    }
    return g_zone_layout_set_done ? zone_plan.layouts : NULL;
}

int xos_zone_set(void)
{
    xos_memblock_info_t *memblock = xos_memblock_get_info();
    g_zone_layout_set_done = 0;
    page_descriptors_ready = 0;
    if(memblock == NULL || !memblock->vaild ||
       xos_zone_plan_build_ram(&memblock->memory_banks, &memblock->available, &zone_plan) < 0){
        printk(PT_ERROR, "cannot build multi-region zone layout\n");
        return -1;
    }
    g_zone_layout_set_done = 1;
    return 0;
}

/*
 * 页描述符的物理存储已由启动映射阶段映射完成，此处才能访问并初始化数组。
 * 先将全部实际 RAM 标记为 reserved，再由各 zone 初始化其可分配子区间。
 */
int xos_zone_init(void)
{
    xos_zone_t *zones[ZONE_MAX] = {&zone_dma, &zone_normal, &zone_user};
    int zone_id;
    if(!g_zone_layout_set_done){
        return -1;
    }
    page_descriptors_ready = 0;
    xos_ram_pages_init(&zone_plan);
    for(zone_id = 0; zone_id < ZONE_MAX; zone_id++){
        xos_zone_t *zone = zones[zone_id];
        const xos_zone_layout_t *layout = &zone_plan.layouts[zone_id];
#if 0
        /*
         * 旧平坦模型按物理跨度建立整段数组，空洞也有描述符。
         */
        zone->z_pfn_cnt = layout->size >> PAGE_SHIFT;
        zone->z_vmempage = layout->page_array;
#else
        /*
         * sparse 的计数只包含实际管理页；section 目录引用启动规划的只读存储。
         * 元数据已完成映射，绑定后伙伴初始化才能安全访问各段描述符。
         */
        zone->z_pfn_cnt = layout->available_pages;
        zone->sections = layout->sections;
        zone->section_count = layout->section_count;
#endif
        zone->start_pfn = layout->start >> PAGE_SHIFT;
        zone->end_pfn = layout->end >> PAGE_SHIFT;
        xos_spinlock_init(&zone->slock);
        if(xos_buddy_init(zone, zone_id, &zone_plan.available) < 0 ||
           zone->free_pages != layout->available_pages){
            printk(PT_ERROR, "zone %s page count mismatch\n", layout->name);
            return -1;
        }
        printk(PT_WARRING, "zone %s: 0x%lx - 0x%lx pages=%u span=%u\n",
               layout->name, layout->start, layout->end + 1,
               zone->free_pages, zone->end_pfn - zone->start_pfn + 1);
    }
    printk(PT_WARRING, "buddy managed=0x%lx metadata=0x%lx regions=%u\n",
           zone_plan.managed_pages << PAGE_SHIFT, zone_plan.metadata_bytes,
           zone_plan.available.count);
    printk(PT_WARRING, "sparse sections=%u descriptors=%lu bytes=0x%lx\n",
           zone_plan.section_count, zone_plan.described_pages,
           zone_plan.described_pages * sizeof(xos_page_t));
    printk(PT_WARRING, "sparse metadata_regions=%u\n", zone_plan.metadata_regions.count);
    printk(PT_WARRING, "sparse ram_sections=%u reserved_pages=%lu\n",
           zone_plan.ram_section_count, zone_plan.described_pages - zone_plan.managed_pages);
    page_descriptors_ready = 1;
    return 0;
}

uint64 xos_zone_linear_map_start(void)
{
    return zone_plan.layouts[ZONE_DMA].start;
}

uint64 xos_zone_linear_map_end(void)
{
    return zone_plan.layouts[ZONE_KERNEL].end;
}

#ifdef CONFIG_SMP_TEST
/*
 * 按真实 PFN 扫描 RAM，而非按 zone 跨度猜测保留状态。
 * 不访问物理页内容，no-map/固件页只检查其描述符；伙伴耗尽测试后仍须保持 reserved。
 */
static int ram_pages_selftest(void)
{
    uint64 reserved = 0;
    uint64 described = 0;
    uint32 available_index = 0;
    uint32 section_index;
    for(section_index = 0; section_index < zone_plan.ram_section_count; section_index++){
        const xos_mem_section_t *section = &zone_plan.ram_sections[section_index];
        uint64 index;
        if(xos_pfn_to_page(section->start_pfn) != section->pages ||
           xos_page_to_pfn(section->pages + section->nr_pages - 1) !=
           section->start_pfn + section->nr_pages - 1){
            return -1;
        }
        if(section_index && section->start_pfn >
           zone_plan.ram_sections[section_index - 1].start_pfn +
           zone_plan.ram_sections[section_index - 1].nr_pages &&
           xos_pfn_to_page(section->start_pfn - 1) != NULL){
            return -1;
        }
        for(index = 0; index < section->nr_pages; index++){
            uint64 pa = (section->start_pfn + index) << PAGE_SHIFT;
            const xos_page_t *page = &section->pages[index];
            int allocatable;
            while(available_index < zone_plan.available.count &&
                  pa >= zone_plan.available.regions[available_index].base +
                        zone_plan.available.regions[available_index].size){
                available_index++;
            }
            allocatable = available_index < zone_plan.available.count &&
                          pa >= zone_plan.available.regions[available_index].base;
            if(!allocatable){
                if(page->idle_flags != XOS_PAGE_RESERVED || page->zone_type != ZONE_RESERVED ||
                   page->order != -1 || page->ref_cnt != 0){
                    return -1;
                }
                reserved++;
            }else if(page->idle_flags == XOS_PAGE_RESERVED ||
                     page->zone_type < 0 || page->zone_type >= ZONE_MAX){
                return -1;
            }
            described++;
        }
    }
    if(described != zone_plan.described_pages || reserved != described - zone_plan.managed_pages){
        return -1;
    }
    printk(PT_WARRING, "[RAM-TEST] PASS described=%lu reserved=%lu\n", described, reserved);
    return 0;
}

/*
 * 在缓存与多核启动前耗尽再归还每个 zone，验证所有区间确实参与分配。
 * 自检只使用描述符，不触碰用户页内容，且在结束前恢复全部空闲链表。
 */
int xos_zone_selftest(void)
{
    xos_zone_t *zones[ZONE_MAX] = {&zone_dma, &zone_normal, &zone_user};
    uint64 total_pages = 0;
    uint64 highest_pa = 0;
    int zone_id;
    for(zone_id = 0; zone_id < ZONE_MAX; zone_id++){
        xos_zone_t *zone = zones[zone_id];
        dlist_t allocated;
        uint32 initial_pages = zone->free_pages;
        uint32 allocated_pages = 0;
        int order;
        int valid = 1;
        list_init(&allocated);
        for(order = MAX_ORDER - 1; order >= 0; order--){
            xos_page_t *page;
            while((page = xos_get_page(zone, order)) != NULL){
#if 0
                uint64 pa = ((page - zone->z_vmempage) + zone->start_pfn) << PAGE_SHIFT;
#else
                uint64 pa = xos_zone_page_to_pfn(zone, page) << PAGE_SHIFT;
#endif
                uint64 bytes = XOS_PAGE_SIZE << order;
                uint32 index;
                int contained = 0;
                for(index = 0; index < zone_plan.available.count; index++){
                    const xos_memblock_region_t *region = &zone_plan.available.regions[index];
                    if(pa >= region->base && pa + bytes <= region->base + region->size){
                        contained = 1;
                        break;
                    }
                }
                if(!contained || (pa & (bytes - 1))){
                    valid = 0;
                }
                if(pa + bytes - 1 > highest_pa){
                    highest_pa = pa + bytes - 1;
                }
                allocated_pages += 1U << order;
                list_add_back(&page->list, &allocated);
            }
        }
        valid = valid && !zone->free_pages && allocated_pages == initial_pages;
        while(allocated.next != &allocated){
            xos_page_t *page = list_entry(allocated.next, xos_page_t, list);
            list_del(&page->list);
            if(xos_free_pages(zone, page, page->order) < 0){
                valid = 0;
            }
        }
        if(!valid || zone->free_pages != initial_pages){
            printk(PT_ERROR, "[BUDDY-TEST] FAIL zone=%d\n", zone_id);
            return -1;
        }
        total_pages += initial_pages;
    }
    if(total_pages != zone_plan.managed_pages || ram_pages_selftest() < 0){
        return -1;
    }
    printk(PT_WARRING, "[BUDDY-TEST] PASS pages=%lu regions=%u highest=0x%lx\n",
           total_pages, zone_plan.available.count, highest_pa);
    return 0;
}
#endif
