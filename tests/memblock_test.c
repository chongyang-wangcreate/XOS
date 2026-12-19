#include <stdio.h>
#include <string.h>
#include "memblock.h"
#include "device_tree.h"
#include "mem_layout.h"

static int failures;
static xos_dtb_desc_t dtb_info;
static xos_dtb_node_t dtb_nodes[4];
static uint8 blob[128];
static uint32 node_count;

typedef struct reservation_log{
    xos_memblock_region_t entries[16];
    uint32 count;
    int reject;
}reservation_log_t;

static void check(int passed, const char *name)
{
    printf("%s: %s\n", passed ? "PASS" : "FAIL", name);
    failures += !passed;
}

xos_dtb_desc_t *xos_dtb_get_info(void)
{
    return &dtb_info;
}

xos_dtb_node_t *xos_dtb_get_node(uint32 index)
{
    return index < node_count ? &dtb_nodes[index] : NULL;
}

static void put_be32(uint32 offset, uint32 value)
{
    blob[offset] = value >> 24;
    blob[offset + 1] = value >> 16;
    blob[offset + 2] = value >> 8;
    blob[offset + 3] = value;
}

static void put_reservation(uint32 offset, uint64 base, uint64 size)
{
    put_be32(offset, base >> 32);
    put_be32(offset + 4, base);
    put_be32(offset + 8, size >> 32);
    put_be32(offset + 12, size);
}

static void dtb_fixture(void)
{
    memset(blob, 0, sizeof(blob));
    memset(&dtb_info, 0, sizeof(dtb_info));
    memset(dtb_nodes, 0, sizeof(dtb_nodes));
    node_count = 0;
    dtb_info.valid = 1;
    dtb_info.load_phys = (uint64)blob - LINEAR_VA_OFFSET;
    dtb_info.total_size = sizeof(blob);
    put_be32(0, FDT_MAGIC);
    put_be32(4, sizeof(blob));
    put_be32(16, 40);
}

static int record_reservation(uint64 base, uint64 size, void *context)
{
    reservation_log_t *log = context;
    if(log->reject || log->count == 16){
        return -1;
    }
    log->entries[log->count].base = base;
    log->entries[log->count].size = size;
    log->count++;
    return 0;
}

static int subtract_reservation(uint64 base, uint64 size, void *context)
{
    return xos_memblock_regions_reserve(context, base, size);
}

static int region_is(const xos_memblock_regions_t *available, uint32 index,
                     uint64 base, uint64 size)
{
    return index < available->count && available->regions[index].base == base &&
           available->regions[index].size == size;
}

static void region_tests(void)
{
    xos_memblock_regions_t available = {0};
    xos_memblock_regions_t before;
    uint32 index;

    check(xos_memblock_regions_init(NULL, 0, 0) < 0,
          "memblock rejects missing output");
    check(!xos_memblock_regions_init(&available, 0x1001, 0x9fff) &&
          available.count == 1 && region_is(&available, 0, 0x2000, 0x9000),
          "memblock keeps only complete RAM pages");
    check(!xos_memblock_regions_init(&available, 0x1001, 0xffe) && !available.count,
          "memblock ignores sub-page RAM");
    check(xos_memblock_regions_init(&available, ~0UL - 15, 32) < 0 &&
          !available.count, "memblock rejects RAM overflow");
    check(!xos_memblock_regions_init(&available, ~0UL - 15, 15) && !available.count,
          "memblock handles alignment near address limit");
    xos_memblock_regions_init(&available, 0x1000, 0x9000);
    check(!xos_memblock_regions_reserve(&available, 0x4001, 1) &&
          available.count == 2 && region_is(&available, 0, 0x1000, 0x3000) &&
          region_is(&available, 1, 0x5000, 0x5000),
          "memblock splits RAM and excludes partially reserved page");
    check(!xos_memblock_regions_reserve(&available, 0, 0x2001) &&
          region_is(&available, 0, 0x3000, 0x1000),
          "memblock advances start past overlapping reservation");
    check(!xos_memblock_regions_reserve(&available, 0x8000, 0x8000) &&
          region_is(&available, 1, 0x5000, 0x3000),
          "memblock trims reserved tail");
    before = available;
    check(!xos_memblock_regions_reserve(&available, 0x4000, 0x1000) &&
          !xos_memblock_regions_reserve(&available, 0xa000, 0x1000) &&
          !xos_memblock_regions_reserve(&available, 0, 0x3000) &&
          !xos_memblock_regions_reserve(&available, 0x3000, 0) &&
          !memcmp(&available, &before, sizeof(before)),
          "memblock duplicate, adjacent and empty reservations are harmless");
    check(xos_memblock_regions_reserve(&available, ~0UL - 1, 4) < 0 &&
          !memcmp(&available, &before, sizeof(before)),
          "memblock reservation overflow preserves state");
    check(!xos_memblock_regions_reserve(&available, 0x3000, 0x4000) &&
          available.count == 1 && region_is(&available, 0, 0x7000, 0x1000),
          "memblock subtracts a reservation spanning multiple regions");
    check(!xos_memblock_regions_reserve(&available, 0, ~0UL) && !available.count,
          "memblock handles reservation through address limit");

    xos_memblock_regions_init(&available, 0, 0x100000);
    for(index = 0; index < XOS_MEMBLOCK_MAX_REGIONS - 1; index++){
        xos_memblock_regions_reserve(&available, (index * 2 + 1) * 0x1000UL, 0x1000);
    }
    before = available;
    check(available.count == XOS_MEMBLOCK_MAX_REGIONS &&
          xos_memblock_regions_reserve(&available, 0x7f000, 0x1000) < 0 &&
          !memcmp(&available, &before, sizeof(before)),
          "memblock region capacity failure is transactional");
    check(!xos_memblock_regions_reserve(&available, 0xff000, 0x1000) &&
          available.count == XOS_MEMBLOCK_MAX_REGIONS,
          "memblock can trim a full region table");
    check(!xos_memblock_regions_reserve(&available, 0, 0x1000) &&
          !xos_memblock_regions_reserve(&available, 0x7f000, 0x1000) &&
          available.count == XOS_MEMBLOCK_MAX_REGIONS,
          "memblock reuses capacity after removing a region");
}

/*
 * 用逐页参考模型检查反复扣除后的结果，覆盖区间交叉、顺序变化和重复保留。
 */
static void region_model_test(void)
{
    xos_memblock_regions_t available;
    uint8 expected[256];
    uint8 actual[256];
    uint32 seed = 0x12345678;
    uint32 round;
    int valid = 1;

    for(round = 0; round < 64 && valid; round++){
        uint32 step;
        memset(expected, 1, sizeof(expected));
        xos_memblock_regions_init(&available, 0, sizeof(expected) * 0x1000UL);
        for(step = 0; step < 128 && valid; step++){
            uint64 base;
            uint64 size;
            uint32 page;
            uint32 index;
            seed = seed * 1664525U + 1013904223U;
            base = seed % 0x120000UL;
            seed = seed * 1664525U + 1013904223U;
            size = seed % 0x9000UL;
            if(xos_memblock_regions_reserve(&available, base, size) < 0){
                valid = 0;
                break;
            }
            memset(actual, 0, sizeof(actual));
            for(page = 0; page < sizeof(expected); page++){
                if(size && page * 0x1000UL < base + size &&
                   (page + 1) * 0x1000UL > base){
                    expected[page] = 0;
                }
            }
            for(index = 0; index < available.count; index++){
                const xos_memblock_region_t *region = &available.regions[index];
                uint64 end = region->base + region->size;
                if(!region->size || (region->base & 0xfff) ||
                   (region->size & 0xfff) || end > sizeof(actual) * 0x1000UL ||
                   (index && available.regions[index - 1].base +
                             available.regions[index - 1].size >= region->base)){
                    valid = 0;
                    break;
                }
                for(page = region->base / 0x1000; page < end / 0x1000; page++){
                    actual[page] = 1;
                }
            }
            valid = valid && !memcmp(actual, expected, sizeof(actual));
        }
    }
    check(valid, "memblock matches page model across 8192 randomized reservations");
}

static void dtb_tests(void)
{
    reservation_log_t log = {0};
    xos_memblock_regions_t available;
    uint64 end;

    dtb_fixture();
    check(!xos_dtb_for_each_reserved(record_reservation, &log) && log.count == 1 &&
          log.entries[0].base == dtb_info.load_phys &&
          log.entries[0].size == sizeof(blob), "DTB blob reserves itself");
    put_reservation(40, 0x100004000UL, 0x2000);
    node_count = 4;
    strcpy(dtb_nodes[0].path, "/reserved-memory/test@6000");
    dtb_nodes[0].enabled = 1;
    dtb_nodes[0].nr_regs = 2;
    dtb_nodes[0].regs[0].start = 0x6000;
    dtb_nodes[0].regs[0].size = 0x1000;
    dtb_nodes[0].regs[1].start = 0x8000;
    dtb_nodes[0].regs[1].size = 0x1000;
    strcpy(dtb_nodes[1].path, "/reserved-memory/disabled");
    strcpy(dtb_nodes[2].path, "/reserved-memory/test@6000/child");
    dtb_nodes[2].enabled = 1;
    strcpy(dtb_nodes[3].path, "/reserved-memory");
    dtb_nodes[3].enabled = 1;
    memset(&log, 0, sizeof(log));
    check(!xos_dtb_for_each_reserved(record_reservation, &log) && log.count == 4 &&
          log.entries[1].base == 0x100004000UL && log.entries[1].size == 0x2000 &&
          log.entries[2].base == 0x6000 && log.entries[3].base == 0x8000,
          "DTB enumerates big-endian 64-bit map and enabled direct child regs");
    xos_memblock_regions_init(&available, 0x1000, 0x9000);
    check(!xos_dtb_for_each_reserved(subtract_reservation, &available) &&
          available.count == 3 && region_is(&available, 0, 0x1000, 0x5000) &&
          region_is(&available, 1, 0x7000, 0x1000) &&
          region_is(&available, 2, 0x9000, 0x1000),
          "DTB reservations integrate with multi-region subtraction");
    end = 0xa000;
    check(!xos_dtb_limit_usable(0x1000, &end) && end == 0x6000,
          "DTB legacy limit retains first continuous interval");
    end = 0xa000;
    check(xos_dtb_limit_usable(0x6000, &end) < 0 && end == 0xa000,
          "DTB legacy limit rejects reserved start without changing output");
    dtb_nodes[0].nr_regs = 0;
    check(xos_dtb_for_each_reserved(record_reservation, &log) < 0,
          "DTB rejects unsupported dynamic reservation");
    dtb_nodes[0].nr_regs = XOS_DTB_MAX_REGS + 1;
    check(xos_dtb_for_each_reserved(record_reservation, &log) < 0,
          "DTB rejects excessive reg count");

    dtb_fixture();
    log.reject = 1;
    check(xos_dtb_for_each_reserved(record_reservation, &log) < 0,
          "DTB propagates reservation callback failure");
    log.reject = 0;
    check(xos_dtb_for_each_reserved(NULL, &log) < 0 &&
          xos_dtb_limit_usable(0, NULL) < 0,
          "DTB reservation interfaces reject null arguments");
    dtb_info.valid = 0;
    check(xos_dtb_for_each_reserved(record_reservation, &log) < 0,
          "DTB rejects unparsed blob");
    dtb_fixture();
    put_be32(0, 0);
    check(xos_dtb_for_each_reserved(record_reservation, &log) < 0,
          "DTB rejects wrong magic");
    dtb_fixture();
    put_be32(4, 64);
    check(xos_dtb_for_each_reserved(record_reservation, &log) < 0,
          "DTB rejects inconsistent total size");
    dtb_fixture();
    put_be32(16, 41);
    check(xos_dtb_for_each_reserved(record_reservation, &log) < 0,
          "DTB rejects unaligned reservation map");
    put_be32(16, 32);
    check(xos_dtb_for_each_reserved(record_reservation, &log) < 0,
          "DTB rejects reservation map inside header");
    put_be32(16, 136);
    check(xos_dtb_for_each_reserved(record_reservation, &log) < 0,
          "DTB rejects reservation map beyond blob");
    put_be32(16, 120);
    check(xos_dtb_for_each_reserved(record_reservation, &log) < 0,
          "DTB rejects truncated reservation entry");
    dtb_fixture();
    dtb_info.total_size = 56;
    put_be32(4, 56);
    put_reservation(40, 0x4000, 0x1000);
    end = 0xa000;
    check(xos_dtb_limit_usable(0x1000, &end) < 0 && end == 0xa000,
          "DTB missing terminator does not commit partial limit");
    dtb_fixture();
    put_reservation(40, ~0UL - 1, 4);
    check(xos_dtb_for_each_reserved(record_reservation, &log) < 0,
          "DTB rejects overflowing reserved address");
    dtb_fixture();
    put_reservation(40, 0x4000, 0);
    memset(&log, 0, sizeof(log));
    check(!xos_dtb_for_each_reserved(record_reservation, &log) && log.count == 1,
          "DTB skips empty reservations but still finds terminator");
}

int main(void)
{
    region_tests();
    region_model_test();
    dtb_tests();
    return failures ? 1 : 0;
}
