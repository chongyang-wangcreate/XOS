#include <stdio.h>
#include <string.h>
#include "xos_zone.h"

#define TEST_PAGES 4096

static int failures;
static xos_page_t descriptors[TEST_PAGES];
static uint8 allowed[TEST_PAGES];
static uint8 allocated[TEST_PAGES];
static xos_zone_t zone;
static xos_mem_section_t sections[XOS_MAX_MEM_SECTIONS];

typedef struct allocation{
    xos_page_t *page;
    int order;
}allocation_t;

static void check(int passed, const char *name)
{
    printf("%s: %s\n", passed ? "PASS" : "FAIL", name);
    failures += !passed;
}

static uint64 available_pages(const xos_memblock_regions_t *available,
                               uint64 start, uint64 end)
{
    uint64 pages = 0;
    uint32 index;
    for(index = 0; index < available->count; index++){
        const xos_memblock_region_t *region = &available->regions[index];
        uint64 overlap_start = start > region->base ? start : region->base;
        uint64 overlap_end = end < region->base + region->size ? end : region->base + region->size;
        if(overlap_start < overlap_end){
            pages += (overlap_end - overlap_start) >> PAGE_SHIFT;
        }
    }
    return pages;
}

static int ram_plan_valid(const xos_memblock_regions_t *banks,
                           const xos_memblock_regions_t *input, const xos_zone_plan_t *plan)
{
    uint64 total = 0;
    uint64 desc_end = 0;
    uint64 physical_end = 0;
    uint64 metadata_bytes = 0;
    uint64 metadata_capacity = 0;
    uint32 metadata_index;
    uint32 sections_seen = 0;
    int zone_id;
    uint64 ram_pages = 0;
    uint32 ram_index;
    if(!plan->ram_section_count || plan->ram_section_count > XOS_MAX_RAM_SECTIONS){
        return 0;
    }
    for(ram_index = 0; ram_index < plan->ram_section_count; ram_index++){
        const xos_mem_section_t *ram = &plan->ram_sections[ram_index];
        uint64 start = ram->start_pfn << PAGE_SHIFT;
        uint64 desc_start = V2P(ram->pages);
        uint64 desc_bytes = ram->nr_pages * sizeof(xos_page_t);
        int contained = 0;
        for(metadata_index = 0; metadata_index < plan->metadata_regions.count; metadata_index++){
            const xos_memblock_region_t *metadata = &plan->metadata_regions.regions[metadata_index];
            if(desc_start >= metadata->base && desc_start + desc_bytes <= metadata->base + metadata->size){
                contained = 1;
            }
        }
        if(!contained || !ram->nr_pages || start < physical_end || desc_start < desc_end ||
           ((uint64)ram->pages % _Alignof(xos_page_t)) ||
           available_pages(banks, start, start + (ram->nr_pages << PAGE_SHIFT)) != ram->nr_pages){
            return 0;
        }
        physical_end = start + (ram->nr_pages << PAGE_SHIFT);
        desc_end = desc_start + desc_bytes;
        ram_pages += ram->nr_pages;
    }
    if(ram_pages != plan->described_pages){
        return 0;
    }
    physical_end = 0;
    desc_end = 0;
    for(metadata_index = 0; metadata_index < plan->metadata_regions.count; metadata_index++){
        const xos_memblock_region_t *metadata = &plan->metadata_regions.regions[metadata_index];
        uint64 end = metadata->base + metadata->size;
        if(!metadata->size || (metadata->base & (XOS_PAGE_SIZE - 1)) ||
           (metadata->size & (XOS_PAGE_SIZE - 1)) ||
           (metadata_index && metadata->base < physical_end) ||
           available_pages(input, metadata->base, end) != (metadata->size >> PAGE_SHIFT) ||
           available_pages(&plan->available, metadata->base, end)){
            return 0;
        }
        metadata_bytes += metadata->size;
        metadata_capacity += metadata->size / sizeof(xos_page_t);
        physical_end = end;
    }
    physical_end = 0;
    for(zone_id = 0; zone_id < ZONE_MAX; zone_id++){
        const xos_zone_layout_t *layout = &plan->layouts[zone_id];
        uint64 section_pages = 0;
        uint32 section_index;
        for(section_index = 0; section_index < layout->section_count; section_index++){
            const xos_mem_section_t *section = &layout->sections[section_index];
            uint64 start = section->start_pfn << PAGE_SHIFT;
            uint64 desc_start = V2P(section->pages);
            uint64 end = desc_start + section->nr_pages * sizeof(xos_page_t);
            int contained = 0;
            for(metadata_index = 0; metadata_index < plan->metadata_regions.count; metadata_index++){
                const xos_memblock_region_t *metadata = &plan->metadata_regions.regions[metadata_index];
                if(desc_start >= metadata->base && end <= metadata->base + metadata->size){
                    contained = 1;
                }
            }
            if(!contained || desc_start < desc_end || start < physical_end ||
               !section->nr_pages || ((uint64)section->pages % _Alignof(xos_page_t)) ||
               xos_mem_sections_pfn_to_page(plan->ram_sections, plan->ram_section_count,
                                            section->start_pfn) != section->pages ||
               xos_mem_sections_pfn_to_page(plan->ram_sections, plan->ram_section_count,
                                            section->start_pfn + section->nr_pages - 1) !=
                                            section->pages + section->nr_pages - 1 ||
               available_pages(&plan->available, start,
                               start + (section->nr_pages << PAGE_SHIFT)) != section->nr_pages){
                return 0;
            }
            section_pages += section->nr_pages;
            desc_end = end;
            physical_end = start + (section->nr_pages << PAGE_SHIFT);
            sections_seen++;
        }
        if(layout->zone_id != zone_id || layout->start > layout->end ||
           layout->size != layout->end - layout->start + 1 ||
           !layout->available_pages || layout->available_pages !=
           available_pages(&plan->available, layout->start, layout->end + 1) ||
           section_pages != layout->available_pages ||
           (zone_id && layout->start <= plan->layouts[zone_id - 1].end)){
            return 0;
        }
        total += layout->available_pages;
    }
    return total == plan->managed_pages &&
           metadata_bytes == plan->metadata_bytes && metadata_capacity >= plan->described_pages &&
           plan->described_pages == available_pages(banks, LINEAR_PHYS_START, LINEAR_PHYS_LIMIT) &&
           sections_seen == plan->section_count && sections_seen <= XOS_MAX_MEM_SECTIONS &&
           total == available_pages(input, LINEAR_PHYS_START, LINEAR_PHYS_LIMIT) -
                    (plan->metadata_bytes >> PAGE_SHIFT) &&
           plan->layouts[ZONE_USER].end ==
           input->regions[input->count - 1].base + input->regions[input->count - 1].size - 1;
}

static int plan_valid(const xos_memblock_regions_t *input, const xos_zone_plan_t *plan)
{
    return ram_plan_valid(input, input, plan);
}

static void plan_tests(void)
{
    xos_memblock_regions_t input;
    xos_zone_plan_t plan;
    uint64 base = PHYS_MEM_START + 0x2000000;
    xos_memblock_regions_init(&input, base, PHYS_MEM_END + 1 - base);
    check(!xos_zone_plan_build(&input, &plan) && plan_valid(&input, &plan),
          "zone planner manages the complete RAM window minus descriptors");
    check(plan.metadata_regions.count == 1 &&
          plan.metadata_regions.regions[0].base == input.regions[0].base &&
          plan.metadata_regions.regions[0].size == plan.metadata_bytes &&
          plan.metadata_bytes != 0,
          "contiguous metadata records base and size in one region entry");
    xos_memblock_regions_reserve(&input, PHYS_MEM_START + 0x18000000, 0x100000);
    check(!xos_zone_plan_build(&input, &plan) && plan_valid(&input, &plan) &&
          plan.layouts[ZONE_KERNEL].available_pages <
          (plan.layouts[ZONE_KERNEL].size >> PAGE_SHIFT),
          "zone planner includes memory beyond DTB without counting holes");
    xos_memblock_regions_init(&input, base, 0x1000);
    input.regions[1].base = PHYS_MEM_START + 0x24000000;
    input.regions[1].size = 0x1c000000;
    input.count = 2;
    check(!xos_zone_plan_build(&input, &plan) && plan_valid(&input, &plan) &&
          plan.metadata_regions.regions[0].base == input.regions[1].base,
          "zone planner places descriptors in later RAM when first span is tiny");
    uint64 sparse_metadata = plan.metadata_bytes;
    input.regions[1].base = base + XOS_PAGE_SIZE;
    check(!xos_zone_plan_build(&input, &plan) && plan_valid(&input, &plan) &&
          plan.metadata_bytes == sparse_metadata &&
          plan.metadata_bytes >= plan.described_pages * sizeof(xos_page_t) &&
          plan.metadata_bytes - plan.described_pages * sizeof(xos_page_t) <
          XOS_PAGE_SIZE + sizeof(xos_page_t),
          "sparse metadata depends on actual pages, not physical hole size");
    uint32 region_index;
    input.count = XOS_MEMBLOCK_MAX_REGIONS;
    for(region_index = 0; region_index < input.count; region_index++){
        input.regions[region_index].base = PHYS_MEM_START + 0x2000000 + region_index * 0x400000UL;
        input.regions[region_index].size = 0x200000;
    }
    input.regions[0].base = PHYS_MEM_START;
    input.regions[0].size = 0x1000000;
    check(!xos_zone_plan_build(&input, &plan) && plan_valid(&input, &plan) &&
          plan.section_count <= XOS_MAX_MEM_SECTIONS &&
          plan.section_count >= input.count,
          "sparse planner handles maximum region count plus zone boundaries");
    xos_memblock_regions_init(&input, base, 4 * XOS_PAGE_SIZE);
    check(!xos_zone_plan_build(&input, &plan) && plan_valid(&input, &plan) &&
          plan.managed_pages == 3 && plan.metadata_bytes == XOS_PAGE_SIZE,
          "sparse planner supports minimum three-zone RAM after metadata");
    xos_memblock_regions_init(&input, base, 0x1000);
    check(xos_zone_plan_build(&input, &plan) < 0,
          "zone planner rejects RAM too small for metadata");
    check(xos_zone_plan_build(NULL, &plan) < 0 &&
          xos_zone_plan_build(&input, NULL) < 0,
          "zone planner rejects missing arguments");
    input.count = 0;
    check(xos_zone_plan_build(&input, &plan) < 0, "zone planner rejects empty RAM");
    input.count = XOS_MEMBLOCK_MAX_REGIONS + 1;
    check(xos_zone_plan_build(&input, &plan) < 0,
          "zone planner rejects oversized region table");
    input.count = 1;
    input.regions[0].base++;
    check(xos_zone_plan_build(&input, &plan) < 0,
          "zone planner rejects unaligned RAM");
    xos_memblock_regions_init(&input, base, 0x2000000);
    input.regions[1] = input.regions[0];
    input.count = 2;
    check(xos_zone_plan_build(&input, &plan) < 0,
          "zone planner rejects overlapping RAM");
    input.count = 1;
    input.regions[0].base = LINEAR_PHYS_LIMIT;
    check(xos_zone_plan_build(&input, &plan) < 0,
          "zone planner rejects RAM outside linear capacity");
    xos_memblock_regions_init(&input, PHYS_MEM_START, 0x180000000UL);
    check(!xos_zone_plan_build(&input, &plan) && plan_valid(&input, &plan) &&
          plan.layouts[ZONE_USER].start >= 0x100000000UL &&
          plan.layouts[ZONE_USER].end == 0x1bfffffffUL,
          "sparse planner manages 6 GiB RAM with user pages above 4 GiB");
    xos_memblock_regions_init(&input, LINEAR_PHYS_LIMIT - 0x2000000, 0x2000000);
    check(!xos_zone_plan_build(&input, &plan) && plan_valid(&input, &plan) &&
          plan.layouts[ZONE_USER].end == LINEAR_PHYS_LIMIT - 1,
          "sparse planner supports banks ending at exclusive linear capacity");
    input.regions[0].size += XOS_PAGE_SIZE;
    check(xos_zone_plan_build(&input, &plan) < 0,
          "sparse planner rejects bank crossing into image alias capacity");
}

static int buddy_fixture(void)
{
    xos_memblock_regions_t available;
    uint32 index;
    memset(&zone, 0, sizeof(zone));
    memset(allocated, 0, sizeof(allocated));
    zone.start_pfn = (PHYS_MEM_START >> PAGE_SHIFT) + 3;
    zone.end_pfn = zone.start_pfn + TEST_PAGES - 1;
    zone.z_pfn_cnt = TEST_PAGES - 27;
    zone.sections = sections;
    xos_memblock_regions_init(&available, (uint64)zone.start_pfn << PAGE_SHIFT,
                              TEST_PAGES * XOS_PAGE_SIZE);
    xos_memblock_regions_reserve(&available,
                                 ((uint64)zone.start_pfn + 7) << PAGE_SHIFT, 17 * XOS_PAGE_SIZE);
    xos_memblock_regions_reserve(&available,
                                 ((uint64)zone.start_pfn + 1023) << PAGE_SHIFT, 9 * XOS_PAGE_SIZE);
    xos_memblock_regions_reserve(&available,
                                 ((uint64)zone.start_pfn + 3071) << PAGE_SHIFT, XOS_PAGE_SIZE);
    zone.section_count = available.count;
    uint32 descriptor_index = 0;
    for(index = 0; index < available.count; index++){
        sections[index].start_pfn = available.regions[index].base >> PAGE_SHIFT;
        sections[index].nr_pages = available.regions[index].size >> PAGE_SHIFT;
        sections[index].pages = &descriptors[descriptor_index];
        descriptor_index += sections[index].nr_pages;
    }
    for(index = 0; index < TEST_PAGES; index++){
        uint64 pa = ((uint64)zone.start_pfn + index) << PAGE_SHIFT;
        allowed[index] = available_pages(&available, pa, pa + XOS_PAGE_SIZE) == 1;
    }
    return xos_buddy_init(&zone, ZONE_KERNEL, &available);
}

static int mark_allocation(xos_page_t *page, int order, int in_use)
{
    uint64 index = xos_zone_page_to_pfn(&zone, page) - zone.start_pfn;
    uint32 offset;
    if(index >= TEST_PAGES || (1UL << order) > TEST_PAGES - index ||
       ((zone.start_pfn + index) & ((1UL << order) - 1))){
        return 0;
    }
    for(offset = 0; offset < (1U << order); offset++){
        if(!allowed[index + offset] || allocated[index + offset] == in_use){
            return 0;
        }
        allocated[index + offset] = in_use;
    }
    return 1;
}

/*
 * 独立检查各阶空闲链表的页数、对齐、覆盖范围以及重复块，不能只看计数相等。
 */
static int buddy_valid(void)
{
    uint8 seen[TEST_PAGES] = {0};
    uint32 total = 0;
    uint32 index;
    int order;
    for(order = 0; order < MAX_ORDER; order++){
        dlist_t *head = &zone.free_area[order].free_list;
        dlist_t *cursor = head->next;
        uint32 nodes = 0;
        while(cursor != head){
            xos_page_t *page = list_entry(cursor, xos_page_t, list);
            uint64 start = xos_zone_page_to_pfn(&zone, page) - zone.start_pfn;
            uint32 offset;
            if(nodes++ >= TEST_PAGES || start >= TEST_PAGES ||
               (1UL << order) > TEST_PAGES - start ||
               ((zone.start_pfn + start) & ((1UL << order) - 1)) ||
               page->order != order || page->idle_flags ||
               cursor->next->prev != cursor || cursor->prev->next != cursor){
                return 0;
            }
            for(offset = 0; offset < (1U << order); offset++){
                if(seen[start + offset] || !allowed[start + offset] || allocated[start + offset]){
                    return 0;
                }
                seen[start + offset] = 1;
                total++;
            }
            cursor = cursor->next;
        }
        if(nodes != zone.free_area[order].node_nfree){
            return 0;
        }
    }
    for(index = 0; index < TEST_PAGES; index++){
        xos_page_t *page = xos_zone_pfn_to_page(&zone, zone.start_pfn + index);
        if(seen[index] != (allowed[index] && !allocated[index]) ||
           (allowed[index] ? page == NULL : page != NULL) ||
           (page && xos_zone_page_to_pfn(&zone, page) != zone.start_pfn + index)){
            return 0;
        }
    }
    return total == zone.free_pages;
}

static void buddy_tests(void)
{
    xos_page_t *pages[TEST_PAGES];
    xos_page_t *page;
    uint32 count = 0;
    uint32 initial;
    uint32 index;
    int valid;

    check(!buddy_fixture() && buddy_valid(),
          "buddy initializes unaligned PFN span with reserved holes");
    initial = zone.free_pages;
    check(initial == TEST_PAGES - 27, "buddy counts only usable pages");
    check(xos_get_page(NULL, 0) == NULL && xos_get_page(&zone, -1) == NULL &&
          xos_get_page(&zone, MAX_ORDER) == NULL,
          "buddy allocation rejects invalid zone or order");
    page = xos_get_page(&zone, MAX_ORDER - 1);
    check(page != NULL && mark_allocation(page, MAX_ORDER - 1, 1) && buddy_valid(),
          "buddy high-order allocation is physically aligned and avoids holes");
    check(page != NULL && mark_allocation(page, MAX_ORDER - 1, 0) &&
          !xos_free_pages(&zone, page, MAX_ORDER - 1) && buddy_valid(),
          "buddy high-order free restores page accounting");
    valid = 1;
    while((page = xos_get_page(&zone, 0)) != NULL && count < TEST_PAGES){
        valid = valid && mark_allocation(page, 0, 1);
        pages[count++] = page;
    }
    check(valid && count == initial && !zone.free_pages && buddy_valid(),
          "buddy exhausts all usable pages across every region without duplicates");
    valid = 1;
    for(index = count; index > 0; index--){
        page = pages[index - 1];
        valid = mark_allocation(page, 0, 0) && valid;
        if(xos_free_pages(&zone, page, 0) < 0){
            valid = 0;
        }
    }
    check(valid && zone.free_pages == initial && buddy_valid(),
          "buddy coalesces released pages without crossing reserved holes");
    page = xos_get_page(&zone, 0);
    mark_allocation(page, 0, 1);
    check(xos_free_pages(&zone, page, 1) < 0 && buddy_valid(),
          "buddy rejects mismatched free order without changing lists");
    page->ref_cnt = 2;
    check(xos_free_pages(&zone, page, 0) < 0 && buddy_valid(),
          "buddy refuses to free multiply referenced block");
    page->ref_cnt = 1;
    mark_allocation(page, 0, 0);
    xos_free_pages(&zone, page, 0);
    check(xos_free_pages(&zone, page, 0) < 0 && buddy_valid(),
          "buddy rejects duplicate free after merging");
    check(xos_zone_pfn_to_page(&zone, zone.start_pfn + 7) == NULL &&
          xos_free_pages(&zone, &descriptors[TEST_PAGES - 27], 0) < 0 && buddy_valid(),
          "sparse holes have no descriptor and unused metadata cannot be freed");
    check(xos_free_pages(&zone, &descriptors[TEST_PAGES], 0) < 0 && buddy_valid(),
          "buddy rejects foreign page descriptor");
}

static void buddy_random_test(void)
{
    allocation_t slots[128] = {0};
    uint32 seed = 0x12345678;
    uint32 step;
    uint32 index;
    uint32 initial;
    int valid = !buddy_fixture();
    initial = zone.free_pages;
    for(step = 0; step < 8192 && valid; step++){
        allocation_t *slot;
        seed = seed * 1664525U + 1013904223U;
        slot = &slots[(seed >> 16) % 128];
        if(slot->page != NULL){
            valid = mark_allocation(slot->page, slot->order, 0) &&
                    !xos_free_pages(&zone, slot->page, slot->order);
            slot->page = NULL;
        }else{
            seed = seed * 1664525U + 1013904223U;
            slot->order = (seed >> 16) % MAX_ORDER;
            slot->page = xos_get_page(&zone, slot->order);
            if(slot->page != NULL){
                valid = mark_allocation(slot->page, slot->order, 1);
            }
        }
        valid = valid && buddy_valid();
    }
    for(index = 0; index < 128; index++){
        if(slots[index].page != NULL){
            valid = mark_allocation(slots[index].page, slots[index].order, 0) && valid;
            if(xos_free_pages(&zone, slots[index].page, slots[index].order) < 0){
                valid = 0;
            }
        }
    }
    check(valid && zone.free_pages == initial && buddy_valid(),
          "buddy survives 8192 mixed-order allocations and frees with page model");
}

/*
 * 描述符总量超过任一 RAM 段时必须能分散预留，且每个描述符完整落在一段内。
 * 特意构造段尾不足一个描述符的输入，验证预留容量按段取整并能追加元数据页。
 */
static void fragmented_plan_tests(void)
{
    xos_memblock_regions_t input = {0};
    xos_zone_plan_t plan;
    uint32 index;
    input.count = XOS_MEMBLOCK_MAX_REGIONS;
    for(index = 0; index < input.count; index++){
        input.regions[index] = (xos_memblock_region_t){
            PHYS_MEM_START + index * 0x100000UL, 64 * XOS_PAGE_SIZE};
    }
    check(!xos_zone_plan_build(&input, &plan) && plan_valid(&input, &plan) &&
          plan.metadata_regions.count > 1 && plan.metadata_bytes > input.regions[0].size,
          "sparse metadata spans banks when no single bank can hold descriptors");
    input.count = 63;
    for(index = 0; index < input.count; index++){
        input.regions[index].size = 13 * XOS_PAGE_SIZE;
    }
    uint64 input_pages = input.count * 13;
    uint64 minimum = (input_pages * sizeof(xos_page_t) + XOS_PAGE_SIZE - 1) >> PAGE_SHIFT;
    check(!xos_zone_plan_build(&input, &plan) && plan_valid(&input, &plan) &&
          plan.metadata_bytes > minimum * XOS_PAGE_SIZE,
          "sparse metadata adds a page when fragmented descriptor tail space is insufficient");
    input.count = XOS_MEMBLOCK_MAX_REGIONS;
    for(index = 0; index < input.count; index++){
        input.regions[index].size = XOS_PAGE_SIZE;
    }
    check(!xos_zone_plan_build(&input, &plan) && plan_valid(&input, &plan) &&
          plan.metadata_regions.count > 1 && plan.managed_pages == input.count - 2,
          "sparse metadata supports RAM consisting only of isolated pages");
}

/*
 * 随机改变 bank 数量和各段页数，验证元数据扣除、段尾损耗及目录边界的组合。
 * 校验以输入区间及各描述符实际落点为依据，不假设元数据必须连续。
 */
static void fragmented_plan_random_test(void)
{
    xos_memblock_regions_t input = {0};
    xos_zone_plan_t plan;
    uint32 seed = 0x87654321;
    uint32 step;
    int valid = 1;
    for(step = 0; step < 512 && valid; step++){
        uint32 index;
        seed = seed * 1664525U + 1013904223U;
        input.count = 4 + (seed >> 16) % (XOS_MEMBLOCK_MAX_REGIONS - 3);
        for(index = 0; index < input.count; index++){
            seed = seed * 1664525U + 1013904223U;
            input.regions[index] = (xos_memblock_region_t){
                PHYS_MEM_START + index * 0x100000UL,
                (1UL + (seed >> 16) % 16) * XOS_PAGE_SIZE};
        }
        valid = !xos_zone_plan_build(&input, &plan) && plan_valid(&input, &plan);
        if(valid){
            uint64 descriptor_bytes = plan.described_pages * sizeof(xos_page_t);
            valid = plan.metadata_bytes >= descriptor_bytes &&
                    plan.metadata_bytes - descriptor_bytes < XOS_PAGE_SIZE +
                    plan.metadata_regions.count * sizeof(xos_page_t);
        }
    }
    check(valid, "sparse planner validates 512 randomized fragmented RAM layouts");
}

/*
 * 把规划中的元数据物理段映射到主机缓冲区，直接运行真实 buddy 初始化和分配。
 * 位图按原始 bank 的物理页面编号记录，独立验证分配不跨洞、不重复且完整恢复。
 */
static void fragmented_buddy_test(void)
{
    static _Alignas(xos_page_t) uint8 storage[128 * XOS_PAGE_SIZE];
    static xos_page_t *blocks[TEST_PAGES];
    static uint8 seen[TEST_PAGES];
    xos_memblock_regions_t input = {0};
    xos_zone_plan_t plan;
    uint32 index;
    int zone_id;
    uint64 total = 0;
    int valid;
    input.count = XOS_MEMBLOCK_MAX_REGIONS;
    for(index = 0; index < input.count; index++){
        input.regions[index] = (xos_memblock_region_t){
            PHYS_MEM_START + index * 0x100000UL, 64 * XOS_PAGE_SIZE};
    }
    memset(seen, 0, sizeof(seen));
    valid = !xos_zone_plan_build(&input, &plan) && plan_valid(&input, &plan) &&
            plan.metadata_bytes <= sizeof(storage);
    if(!valid){
        check(0, "fragmented metadata fixture fits host storage");
        return;
    }
    for(index = 0; index < plan.ram_section_count; index++){
        xos_mem_section_t *section = &plan.ram_sections[index];
        uint64 physical = V2P(section->pages);
        uint64 offset = 0;
        uint32 metadata_index;
        for(metadata_index = 0; metadata_index < plan.metadata_regions.count; metadata_index++){
            const xos_memblock_region_t *metadata = &plan.metadata_regions.regions[metadata_index];
            if(physical >= metadata->base && physical < metadata->base + metadata->size){
                section->pages = (xos_page_t *)(storage + offset + physical - metadata->base);
                break;
            }
            offset += metadata->size;
        }
    }
    for(index = 0; index < plan.section_count; index++){
        xos_mem_section_t *section = &plan.sections[index];
        section->pages = xos_mem_sections_pfn_to_page(plan.ram_sections,
                                                     plan.ram_section_count, section->start_pfn);
    }
    xos_ram_pages_init(&plan);
    for(zone_id = 0; zone_id < ZONE_MAX && valid; zone_id++){
        const xos_zone_layout_t *layout = &plan.layouts[zone_id];
        xos_zone_t local = {0};
        uint32 count = 0;
        uint32 allocated_pages = 0;
        int order;
        local.start_pfn = layout->start >> PAGE_SHIFT;
        local.end_pfn = layout->end >> PAGE_SHIFT;
        local.z_pfn_cnt = layout->available_pages;
        local.sections = layout->sections;
        local.section_count = layout->section_count;
        valid = !xos_buddy_init(&local, zone_id, &plan.available);
        for(order = MAX_ORDER - 1; order >= 0 && valid; order--){
            xos_page_t *page;
            while((page = xos_get_page(&local, order)) != NULL){
                uint64 physical = xos_zone_page_to_pfn(&local, page) << PAGE_SHIFT;
                uint32 offset;
                if(count == TEST_PAGES || (physical & ((XOS_PAGE_SIZE << order) - 1)) ||
                   available_pages(&plan.available, physical,
                                   physical + (XOS_PAGE_SIZE << order)) != (1UL << order)){
                    valid = 0;
                    break;
                }
                blocks[count++] = page;
                for(offset = 0; offset < (1U << order); offset++){
                    uint64 relative = physical - PHYS_MEM_START + offset * XOS_PAGE_SIZE;
                    uint64 bit = (relative / 0x100000UL) * 64 +
                                 ((relative % 0x100000UL) >> PAGE_SHIFT);
                    if(bit >= TEST_PAGES || (relative % 0x100000UL) >= 64 * XOS_PAGE_SIZE ||
                       seen[bit]){
                        valid = 0;
                        break;
                    }
                    seen[bit] = 1;
                }
                allocated_pages += 1U << order;
            }
        }
        valid = valid && !local.free_pages && allocated_pages == layout->available_pages;
        while(count){
            xos_page_t *page = blocks[--count];
            if(xos_free_pages(&local, page, page->order) < 0){
                valid = 0;
            }
        }
        valid = valid && local.free_pages == layout->available_pages;
        total += allocated_pages;
    }
    check(valid && total == plan.managed_pages,
          "buddy exhausts and restores all zones with physically scattered descriptor arrays");
    uint64 reserved = 0;
    for(index = 0; index < plan.ram_section_count; index++){
        const xos_mem_section_t *section = &plan.ram_sections[index];
        uint64 page_index;
        for(page_index = 0; page_index < section->nr_pages; page_index++){
            uint64 pa = (section->start_pfn + page_index) << PAGE_SHIFT;
            xos_page_t *page = &section->pages[page_index];
            if(!available_pages(&plan.available, pa, pa + XOS_PAGE_SIZE)){
                reserved++;
                valid = page->idle_flags == XOS_PAGE_RESERVED && page->zone_type == ZONE_RESERVED &&
                        page->order == -1 && page->ref_cnt == 0 && valid;
            }
        }
    }
    check(valid && reserved == plan.described_pages - plan.managed_pages,
          "scattered metadata descriptors remain reserved after buddy exhaustion and restore");
}

/*
 * 独立于转换函数按 fixture 的物理范围校验紧凑描述符，防止双向换算同时出错。
 * 物理相邻但分属两个 section 时，也不得仅凭描述符相邻就跨段合并。
 */
static void sparse_tests(void)
{
    uint32 index;
    uint32 compact_index = 0;
    int valid = !buddy_fixture();
    for(index = 0; index < TEST_PAGES; index++){
        xos_page_t *page = xos_zone_pfn_to_page(&zone, zone.start_pfn + index);
        if(allowed[index]){
            valid = valid && page == &descriptors[compact_index] &&
                    xos_zone_page_to_pfn(&zone, &descriptors[compact_index]) ==
                    zone.start_pfn + index;
            compact_index++;
        }else{
            valid = valid && page == NULL;
        }
    }
    check(valid && compact_index == zone.z_pfn_cnt,
          "sparse descriptor packing matches independent physical page model");
    check(xos_zone_pfn_to_page(NULL, 0) == NULL &&
          xos_zone_pfn_to_page(&zone, zone.start_pfn - 1) == NULL &&
          xos_zone_pfn_to_page(&zone, zone.end_pfn + 1) == NULL &&
          xos_zone_pfn_to_page(&zone, XOS_INVALID_PFN) == NULL &&
          xos_zone_page_to_pfn(&zone, NULL) == XOS_INVALID_PFN &&
          xos_zone_page_to_pfn(&zone, (xos_page_t *)((char *)descriptors + 1)) == XOS_INVALID_PFN,
          "sparse conversions reject holes, out-of-range and misaligned pointers");

    xos_memblock_regions_t available;
    memset(&zone, 0, sizeof(zone));
    zone.start_pfn = PHYS_MEM_START >> PAGE_SHIFT;
    zone.end_pfn = zone.start_pfn + 1;
    zone.z_pfn_cnt = 2;
    zone.sections = sections;
    zone.section_count = 2;
    sections[0] = (xos_mem_section_t){zone.start_pfn, 1, descriptors};
    sections[1] = (xos_mem_section_t){zone.start_pfn + 1, 1, descriptors + 1};
    xos_memblock_regions_init(&available, PHYS_MEM_START, 2 * XOS_PAGE_SIZE);
    valid = !xos_buddy_init(&zone, ZONE_KERNEL, &available);
    xos_page_t *first = xos_get_page(&zone, 0);
    xos_page_t *second = xos_get_page(&zone, 0);
    valid = valid && first && second;
    if(first && second){
        valid = !xos_free_pages(&zone, first, 0) &&
                !xos_free_pages(&zone, second, 0) && valid;
    }
    check(valid && zone.free_pages == 2 && xos_get_page(&zone, 1) == NULL &&
          zone.free_area[0].node_nfree == 2,
          "buddy never merges across adjacent section boundaries");
    sections[1].start_pfn = sections[0].start_pfn;
    check(xos_buddy_init(&zone, ZONE_KERNEL, &available) < 0,
          "sparse initialization rejects overlapping physical sections");
    sections[1].start_pfn++;
    sections[1].pages = descriptors;
    check(xos_buddy_init(&zone, ZONE_KERNEL, &available) < 0,
          "sparse initialization rejects overlapping descriptor storage");
    sections[1].pages = descriptors + 1;
    zone.z_pfn_cnt++;
    check(xos_buddy_init(&zone, ZONE_KERNEL, &available) < 0,
          "sparse initialization rejects inconsistent managed page count");
}

/*
 * 使用真实保留区规划，再把 RAM 描述符映射到主机数组。
 * 独立逐 PFN 判断可分配性，验证保留页有描述符却无法通过任何 zone 释放。
 */
static void reserved_ram_tests(void)
{
    xos_memblock_regions_t banks = {0};
    xos_memblock_regions_t available;
    xos_zone_plan_t plan;
    xos_zone_t zones[ZONE_MAX] = {0};
    uint64 base = PHYS_MEM_START;
    uint64 offset = 0;
    uint64 reserved = 0;
    uint32 index;
    int valid;
    int zone_id;
    xos_memblock_regions_init(&banks, base, 128 * XOS_PAGE_SIZE);
    xos_memblock_regions_add(&banks, base + 0x1000000, 64 * XOS_PAGE_SIZE);
    available = banks;
    xos_memblock_regions_reserve(&available, base, 16 * XOS_PAGE_SIZE);
    xos_memblock_regions_reserve(&available, base + 64 * XOS_PAGE_SIZE, 8 * XOS_PAGE_SIZE);
    xos_memblock_regions_reserve(&available, base + 0x1000000 + 60 * XOS_PAGE_SIZE, 4 * XOS_PAGE_SIZE);
    valid = !xos_zone_plan_build_ram(&banks, &available, &plan) &&
            ram_plan_valid(&banks, &available, &plan) &&
            plan.described_pages == 192 &&
            plan.managed_pages + (plan.metadata_bytes >> PAGE_SHIFT) == 164;
    check(valid, "RAM planner describes kernel/firmware reservations and metadata pages");
    if(!valid){
        return;
    }
    for(index = 0; index < plan.ram_section_count; index++){
        plan.ram_sections[index].pages = descriptors + offset;
        offset += plan.ram_sections[index].nr_pages;
    }
    for(index = 0; index < plan.section_count; index++){
        xos_mem_section_t *section = &plan.sections[index];
        section->pages = xos_mem_sections_pfn_to_page(plan.ram_sections,
                                                     plan.ram_section_count, section->start_pfn);
    }
    xos_ram_pages_init(&plan);
    for(zone_id = 0; zone_id < ZONE_MAX; zone_id++){
        const xos_zone_layout_t *layout = &plan.layouts[zone_id];
        xos_zone_t *local = &zones[zone_id];
        local->start_pfn = layout->start >> PAGE_SHIFT;
        local->end_pfn = layout->end >> PAGE_SHIFT;
        local->z_pfn_cnt = layout->available_pages;
        local->sections = layout->sections;
        local->section_count = layout->section_count;
        valid = !xos_buddy_init(local, zone_id, &plan.available) && valid;
    }
    for(index = 0; index < banks.count; index++){
        uint64 pfn = banks.regions[index].base >> PAGE_SHIFT;
        uint64 end = pfn + (banks.regions[index].size >> PAGE_SHIFT);
        for(; pfn < end; pfn++){
            xos_page_t *page = xos_mem_sections_pfn_to_page(plan.ram_sections, plan.ram_section_count, pfn);
            if(page == NULL || xos_mem_sections_page_to_pfn(plan.ram_sections,
                                                          plan.ram_section_count, page) != pfn){
                valid = 0;
                continue;
            }
            if(!available_pages(&plan.available, pfn << PAGE_SHIFT, (pfn + 1) << PAGE_SHIFT)){
                reserved++;
                valid = page->idle_flags == XOS_PAGE_RESERVED && page->zone_type == ZONE_RESERVED &&
                        page->order == -1 && page->ref_cnt == 0 && valid;
                for(zone_id = 0; zone_id < ZONE_MAX; zone_id++){
                    uint32 free_pages = zones[zone_id].free_pages;
                    valid = xos_free_pages(&zones[zone_id], page, 0) < 0 &&
                            zones[zone_id].free_pages == free_pages &&
                            xos_zone_pfn_to_page(&zones[zone_id], pfn) == NULL && valid;
                }
            }else{
                valid = page->idle_flags != XOS_PAGE_RESERVED && page->zone_type >= 0 &&
                        page->zone_type < ZONE_MAX && valid;
            }
        }
    }
    check(valid && reserved == plan.described_pages - plan.managed_pages,
          "reserved RAM round-trips and never belongs to buddy free lists");
    xos_page_t *metadata = xos_mem_sections_pfn_to_page(plan.ram_sections, plan.ram_section_count,
                                                       plan.metadata_regions.regions[0].base >> PAGE_SHIFT);
    check(metadata && metadata->idle_flags == XOS_PAGE_RESERVED,
          "descriptor storage itself has a reserved page descriptor");
    check(xos_mem_sections_pfn_to_page(plan.ram_sections, plan.ram_section_count,
                                     (base + 0x800000) >> PAGE_SHIFT) == NULL &&
          xos_mem_sections_pfn_to_page(plan.ram_sections, plan.ram_section_count,
                                     (base + 0x1040000) >> PAGE_SHIFT) == NULL &&
          xos_mem_sections_page_to_pfn(plan.ram_sections, plan.ram_section_count,
                                      (xos_page_t *)((uint8 *)descriptors + 1)) == XOS_INVALID_PFN,
          "RAM lookup rejects holes, end boundary and misaligned descriptor pointers");
    available = banks;
    available.regions[0].base = base + 0x800000;
    check(xos_zone_plan_build_ram(&banks, &available, &plan) < 0 &&
          xos_zone_plan_build_ram(NULL, &available, &plan) < 0,
          "RAM planner rejects available pages outside actual banks and missing banks");
    xos_memblock_regions_init(&available, base, XOS_PAGE_SIZE);
    check(xos_zone_plan_build_ram(&banks, &available, &plan) < 0,
          "RAM planner rejects insufficient allocatable storage for all RAM descriptors");
}

/* 混合多个 bank 与不同长度保留前缀，验证全 RAM 与可用 zone 的双目录边界。 */
static void reserved_plan_random_test(void)
{
    xos_memblock_regions_t banks = {0};
    xos_memblock_regions_t available;
    xos_zone_plan_t plan;
    uint32 seed = 0x4567abcd;
    uint32 step;
    int valid = 1;
    for(step = 0; step < 256 && valid; step++){
        uint32 index;
        seed = seed * 1664525U + 1013904223U;
        banks.count = 4 + (seed >> 16) % (XOS_MEMBLOCK_MAX_REGIONS - 3);
        for(index = 0; index < banks.count; index++){
            seed = seed * 1664525U + 1013904223U;
            banks.regions[index] = (xos_memblock_region_t){
                PHYS_MEM_START + index * 0x100000UL,
                (16UL + (seed >> 16) % 49) * XOS_PAGE_SIZE};
        }
        available = banks;
        for(index = 0; index < banks.count; index++){
            uint64 pages = banks.regions[index].size >> PAGE_SHIFT;
            seed = seed * 1664525U + 1013904223U;
            valid = !xos_memblock_regions_reserve(&available, banks.regions[index].base,
                                                  ((seed >> 16) % (pages - 3)) << PAGE_SHIFT) && valid;
        }
        valid = !xos_zone_plan_build_ram(&banks, &available, &plan) &&
                ram_plan_valid(&banks, &available, &plan) && valid;
    }
    check(valid, "RAM planner validates 256 randomized reserved bank layouts");
}

int main(void)
{
    plan_tests();
    fragmented_plan_tests();
    fragmented_plan_random_test();
    fragmented_buddy_test();
    buddy_tests();
    buddy_random_test();
    sparse_tests();
    reserved_ram_tests();
    reserved_plan_random_test();
    return failures ? 1 : 0;
}
