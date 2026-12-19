#ifndef __XOS_MEMBLOCK_H__
#define __XOS_MEMBLOCK_H__

#include "types.h"
typedef struct xos_memblock_region{
    uint64 base;
    uint64 size;
}xos_memblock_region_t;

#define XOS_MEMBLOCK_MAX_REGIONS 64
#define XOS_MEMBLOCK_ALIGN 0x1000UL

typedef struct xos_memblock_regions{
    xos_memblock_region_t regions[XOS_MEMBLOCK_MAX_REGIONS];
    uint32 count;
}xos_memblock_regions_t;

typedef struct xos_memblock_info{
    /*
     * memory 为兼容视图，包含 bank 间空洞；memory_banks 才是真实 RAM 并集。
     * available 在此基础上扣除了内核、DTB 和固件保留页，供 sparse 布局规划使用。
     */
    xos_memblock_region_t memory;
    xos_memblock_region_t reserved;
    xos_memblock_region_t usable;
    xos_memblock_regions_t memory_banks;
    xos_memblock_regions_t available;
    int vaild;
}xos_memblock_info_t;

extern int xos_memblock_init(void);
extern  xos_memblock_info_t *xos_memblock_get_info(void);
int xos_memblock_regions_init(xos_memblock_regions_t *available,
                             uint64 base, uint64 size);
int xos_memblock_regions_add(xos_memblock_regions_t *regions,
                            uint64 base, uint64 size);
int xos_dtb_collect_memory(uint64 base, uint64 size,
                           xos_memblock_regions_t *banks);
int xos_memblock_regions_reserve(xos_memblock_regions_t *available,
                                uint64 base, uint64 size);
#endif
