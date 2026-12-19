#include <stdio.h>
#include <string.h>
#include "device_tree.h"
#include "memblock.h"

#define TEST_TUPLES (XOS_MEMBLOCK_MAX_REGIONS + 1)
static xos_dtb_desc_t info;
static xos_dtb_node_t nodes[4];
static uint8 regs[4][TEST_TUPLES * 16 + 1];
static uint32 lengths[4];
static uint32 node_count;
static int failures;

static void check(int passed, const char *name)
{
    printf("%s: %s\n", passed ? "PASS" : "FAIL", name);
    failures += !passed;
}

xos_dtb_desc_t *xos_dtb_get_info(void)
{
    return &info;
}

xos_dtb_node_t *xos_dtb_get_node(uint32 index)
{
    return index < node_count ? &nodes[index] : NULL;
}

const void *xos_dtb_get_property(const xos_dtb_node_t *node,
                                const char *name, uint32 *length)
{
    uint32 index = node - nodes;
    if(strcmp(name, "reg") || !lengths[index]){
        *length = 0;
        return NULL;
    }
    *length = lengths[index];
    /*
     * 属性故意偏移一个字节，验证收集器不会依赖 64 位或 32 位对齐读取。
     */
    return regs[index] + 1;
}

static void put_cells(uint8 *data, uint64 value, uint32 cells)
{
    uint32 index;
    for(index = 0; index < cells * 4; index++){
        data[cells * 4 - index - 1] = value >> (index * 8);
    }
}

static void tuple(uint32 node, uint32 index, uint64 base, uint64 size)
{
    uint32 bytes = (info.address_cells + info.size_cells) * 4;
    uint8 *data = regs[node] + 1 + index * bytes;
    put_cells(data, base, info.address_cells);
    put_cells(data + info.address_cells * 4, size, info.size_cells);
    lengths[node] = (index + 1) * bytes;
}

static void fixture(void)
{
    uint32 index;
    memset(&info, 0, sizeof(info));
    memset(nodes, 0, sizeof(nodes));
    memset(regs, 0, sizeof(regs));
    memset(lengths, 0, sizeof(lengths));
    info.valid = 1;
    info.address_cells = 2;
    info.size_cells = 2;
    node_count = 1;
    for(index = 0; index < 4; index++){
        nodes[index].enabled = 1;
        nodes[index].level = 1;
        strcpy(nodes[index].device_type, "memory");
    }
    tuple(0, 0, 0x1000, 0x3000);
}

/*
 * 每个拒绝路径都检查输出未变化，防止半成品 bank 列表进入启动分配器。
 */
static int rejects_unchanged(void)
{
    xos_memblock_regions_t output;
    xos_memblock_regions_t before;
    memset(&output, 0xa5, sizeof(output));
    before = output;
    return xos_dtb_collect_memory(0x1000, 0x1000000, &output) < 0 &&
           !memcmp(&output, &before, sizeof(output));
}

static void memory_tests(void)
{
    xos_memblock_regions_t banks;
    uint32 index;
    uint32 address_cells;
    uint32 size_cells;
    fixture();
    check(!xos_dtb_collect_memory(0x1000, 0x10000, &banks) && banks.count == 1 &&
          banks.regions[0].base == 0x1000 && banks.regions[0].size == 0x3000,
          "DT memory collects an unaligned raw reg property");
    tuple(0, 1, 0x9000, 0x3000);
    node_count = 2;
    tuple(1, 0, 0x5000, 0x2000);
    check(!xos_dtb_collect_memory(0x1000, 0x10000, &banks) && banks.count == 3 &&
          banks.regions[1].base == 0x5000 && banks.regions[2].base == 0x9000,
          "DT memory sorts multiple nodes and multiple tuples without filling holes");
    check(!xos_memblock_regions_reserve(&banks, 0x6001, 0x4000) && banks.count == 3 &&
          banks.regions[0].base == 0x1000 && banks.regions[0].size == 0x3000 &&
          banks.regions[1].base == 0x5000 && banks.regions[1].size == 0x1000 &&
          banks.regions[2].base == 0xb000 && banks.regions[2].size == 0x1000,
          "DT RAM reservation crosses bank gap and excludes partial pages in both banks");
    tuple(1, 1, 0x3000, 0x7000);
    check(!xos_dtb_collect_memory(0x1000, 0x10000, &banks) && banks.count == 1 &&
          banks.regions[0].size == 0xb000,
          "DT memory unions duplicate, overlapping and adjacent RAM banks");
    nodes[1].enabled = 0;
    lengths[1] = 1;
    check(!xos_dtb_collect_memory(0x1000, 0x10000, &banks) && banks.count == 2,
          "DT memory ignores disabled malformed memory devices");
    nodes[1].enabled = 1;
    nodes[1].level = 2;
    check(!xos_dtb_collect_memory(0x1000, 0x10000, &banks) && banks.count == 2,
          "DT memory ignores nested devices with bus-relative addresses");
    nodes[1].level = 1;
    strcpy(nodes[1].device_type, "other");
    check(!xos_dtb_collect_memory(0x1000, 0x10000, &banks) && banks.count == 2,
          "DT memory ignores unrelated root devices");
    fixture();
    tuple(0, 0, 0x801, 0x10800);
    check(!xos_dtb_collect_memory(0x1800, 0x9000, &banks) && banks.count == 1 &&
          banks.regions[0].base == 0x2000 && banks.regions[0].size == 0x8000,
          "DT memory clips platform window then keeps only whole pages");
    fixture();
    tuple(0, 1, 0x100000000UL, 0x4000);
    check(!xos_dtb_collect_memory(0x100000000UL, 0x10000, &banks) &&
          banks.regions[0].base == 0x100000000UL,
          "DT memory decodes 64-bit bank addresses without truncation");
    for(address_cells = 1; address_cells <= 2; address_cells++){
        for(size_cells = 1; size_cells <= 2; size_cells++){
            fixture();
            info.address_cells = address_cells;
            info.size_cells = size_cells;
            tuple(0, 0, 0x2000, 0x4000);
            check(!xos_dtb_collect_memory(0x1000, 0x10000, &banks) &&
                  banks.regions[0].base == 0x2000 && banks.regions[0].size == 0x4000,
                  "DT memory accepts supported address/size cell combination");
        }
    }
    fixture();
    for(index = 0; index < TEST_TUPLES; index++){
        tuple(0, index, 0x1000 + index * 0x3000, 0x1000);
    }
    lengths[0] -= 16;
    check(!xos_dtb_collect_memory(0x1000, 0x1000000, &banks) &&
          banks.count == XOS_MEMBLOCK_MAX_REGIONS,
          "DT memory reads all banks beyond generic device regs capacity");
    lengths[0] += 16;
    check(rejects_unchanged(), "DT memory rejects bank capacity overflow atomically");
    fixture();
    lengths[0]--;
    check(rejects_unchanged(), "DT memory rejects truncated reg tuple");
    lengths[0] = 0;
    check(rejects_unchanged(), "DT memory rejects missing or empty reg");
    fixture();
    tuple(0, 1, 0x9000, 0);
    check(rejects_unchanged(), "DT memory rejects zero-sized bank after valid tuple");
    tuple(0, 1, ~0UL - 0x1000, 0x2000);
    check(rejects_unchanged(), "DT memory rejects overflowing bank even outside platform window");
    fixture();
    tuple(0, 0, 0x100000000UL, 0x4000);
    check(rejects_unchanged(), "DT memory rejects RAM entirely outside platform window");
    tuple(0, 0, 0x1001, 1);
    check(rejects_unchanged(), "DT memory rejects RAM without a complete page");
    fixture();
    nodes[0].enabled = 0;
    check(rejects_unchanged(), "DT memory rejects absent enabled memory");
    fixture();
    info.address_cells = 3;
    check(rejects_unchanged(), "DT memory rejects unsupported address cell width");
    info.address_cells = 2;
    info.size_cells = 0;
    check(rejects_unchanged(), "DT memory rejects unsupported size cell width");
    fixture();
    info.valid = 0;
    check(rejects_unchanged(), "DT memory rejects invalid DT state");
    fixture();
    check(xos_dtb_collect_memory(0, 0x10000, NULL) < 0 &&
          xos_dtb_collect_memory(0, 0, &banks) < 0 &&
          xos_dtb_collect_memory(~0UL, 2, &banks) < 0,
          "DT memory rejects invalid output and platform window");
}

/*
 * 用逐页位图独立验证区间并集，检查任意插入顺序及边界对齐不会填入空洞。
 */
static void union_tests(void)
{
    xos_memblock_regions_t regions = {0};
    xos_memblock_regions_t before;
    uint8 expected[128] = {0};
    uint32 seed = 0x23456789;
    uint32 step;
    int valid = 1;
    for(step = 0; step < 512 && valid; step++){
        uint32 index;
        seed = seed * 1664525U + 1013904223U;
        uint64 base = (seed >> 8) % (126 * XOS_MEMBLOCK_ALIGN);
        seed = seed * 1664525U + 1013904223U;
        uint64 size = (seed >> 8) % (128 * XOS_MEMBLOCK_ALIGN - base);
        valid = !xos_memblock_regions_add(&regions, base, size);
        for(index = 0; index < 128; index++){
            uint64 start = index * XOS_MEMBLOCK_ALIGN;
            uint32 region_index;
            int present = 0;
            if(start >= base && start + XOS_MEMBLOCK_ALIGN <= base + size){
                expected[index] = 1;
            }
            for(region_index = 0; region_index < regions.count; region_index++){
                const xos_memblock_region_t *region = &regions.regions[region_index];
                present += start >= region->base && start < region->base + region->size;
                if(region_index && region->base <= regions.regions[region_index - 1].base +
                                                     regions.regions[region_index - 1].size){
                    valid = 0;
                }
            }
            valid = valid && present == expected[index];
        }
    }
    check(valid, "RAM union matches independent page model across 512 insertions");
    regions.count = XOS_MEMBLOCK_MAX_REGIONS;
    for(step = 0; step < regions.count; step++){
        regions.regions[step] = (xos_memblock_region_t){step * 0x3000UL, 0x1000};
    }
    before = regions;
    check(xos_memblock_regions_add(&regions, 0x1000000, 0x1000) < 0 &&
          !memcmp(&regions, &before, sizeof(before)),
          "RAM union leaves full directory unchanged on capacity failure");
    check(!xos_memblock_regions_add(&regions, 0, 0xc0000) && regions.count == 1,
          "RAM union can merge a full directory without extra capacity");
    before = regions;
    check(xos_memblock_regions_add(&regions, ~0UL, 2) < 0 &&
          !memcmp(&regions, &before, sizeof(before)) &&
          xos_memblock_regions_add(NULL, 0, 0x1000) < 0,
          "RAM union rejects overflow and missing directory");
}

int main(void)
{
    memory_tests();
    union_tests();
    return failures ? 1 : 0;
}
