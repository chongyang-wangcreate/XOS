#ifndef __XOS_ZONE_H__
#define __XOS_ZONE_H__



#include "types.h"
#include "list.h"
#include "mem_layout.h"
#include "spinlock.h"
#include "xos_page.h"
#include "memblock.h"

#define	MAX_ORDER	11

enum {
    ZONE_DMA,
    ZONE_KERNEL,
    ZONE_USER,
    ZONE_MAX
};


typedef struct free_area_struct {
	dlist_t	   free_list;
    uint32_t   order;
	uint32_t   node_nfree;
}free_area_t;

/*
 * RAM section 描述连续 PFN 与连续描述符，包含保留页；zone section
 * 只引用其中可分配且属于同一 zone 的子数组。目录在启动后保持不变，
 * 空洞没有描述符，伙伴块不得跨 zone section 合并。
 */
/*
 * 可用段边界、元数据存储段边界以及 zone 分界都可能切开 section。
 * 最多 R 个可用段与 R 个元数据段共同产生 2R-1 段，再加两个 zone 分界。
 */
#define XOS_MAX_MEM_SECTIONS (2 * XOS_MEMBLOCK_MAX_REGIONS + ZONE_MAX - 2)
#define XOS_MAX_RAM_SECTIONS (2 * XOS_MEMBLOCK_MAX_REGIONS - 1)
#define XOS_PAGE_RESERVED 2
#define ZONE_RESERVED (-1)
#define XOS_INVALID_PFN (~0UL)
typedef struct xos_mem_section {
    uint64 start_pfn;
    uint64 nr_pages;
    xos_page_t *pages;
} xos_mem_section_t;

typedef struct zone_struct {
    uint32_t 	free_pages;  //统计当前空闲页数量
    uint32_t    z_vm_cnt;
    uint32_t    z_pfn_cnt;
    uint32_t    start_pfn;
    uint32_t    end_pfn;
#if 0
    /*
     * 旧平坦模型：整个 zone 跨度共用一个描述符数组，包含物理空洞。
     * 保留用于对照，不参与当前 sparse 模型编译。
     */
    xos_page_t* 	z_vmempage;
#else
    const xos_mem_section_t *sections;
    uint32 section_count;
#endif
    free_area_t	free_area[MAX_ORDER];
    xos_spinlock_t slock;
}xos_zone_t;

extern xos_zone_t zone_normal;
extern xos_zone_t zone_user;
extern xos_zone_t zone_dma;

#define XOS_ZONE_COUNT  ZONE_MAX

typedef struct xos_zone_layout{
    int zone_id;
    const char *name;
    uint64 start;
    uint64 end;
    uint64 size;
    uint64 available_pages;
#if 0
    xos_page_t *page_array;
    xos_page_t *page_array_end;
#else
    const xos_mem_section_t *sections;
    uint32 section_count;
#endif

}xos_zone_layout_t;

typedef struct xos_zone_plan{
    xos_zone_layout_t layouts[ZONE_MAX];
    xos_memblock_regions_t available;
#if 0
    xos_memblock_region_t metadata;
#else
    /*
     * 每段元数据均按物理页预留，描述符只能在段内连续存放。
     * metadata_bytes 是各段大小总和，不能用首地址加总大小推导连续物理范围。
     */
    xos_memblock_regions_t metadata_regions;
    uint64 metadata_bytes;
#endif
    uint64 managed_pages;
    /* RAM 目录包含保留页，zone 目录只引用其中可分配的子区间。 */
    uint64 described_pages;
    xos_mem_section_t ram_sections[XOS_MAX_RAM_SECTIONS];
    uint32 ram_section_count;
    xos_mem_section_t sections[XOS_MAX_MEM_SECTIONS];
    uint32 section_count;
}xos_zone_plan_t;

#if 0
#define XOS_PAGE_RESERVED 2
#endif

int xos_zone_plan_build(const xos_memblock_regions_t *available,
                        xos_zone_plan_t *plan);
int xos_zone_plan_build_ram(const xos_memblock_regions_t *banks,
                           const xos_memblock_regions_t *available,
                           xos_zone_plan_t *plan);
void xos_ram_pages_init(const xos_zone_plan_t *plan);
xos_page_t *xos_mem_sections_pfn_to_page(const xos_mem_section_t *sections,
                                       uint32 count, uint64 pfn);
uint64 xos_mem_sections_page_to_pfn(const xos_mem_section_t *sections,
                                   uint32 count, const xos_page_t *page);
xos_page_t *xos_pfn_to_page(uint64 pfn);
int xos_buddy_init(xos_zone_t *zone, int zone_id,
                   const xos_memblock_regions_t *available);
const xos_zone_plan_t *xos_get_zone_plan(void);
const xos_mem_section_t *xos_zone_page_section(const xos_zone_t *zone,
                                             const xos_page_t *page);
xos_page_t *xos_zone_pfn_to_page(const xos_zone_t *zone, uint64 pfn);
uint64 xos_zone_page_to_pfn(const xos_zone_t *zone, const xos_page_t *page);
uint64 xos_page_to_pfn(const xos_page_t *page);
//#define MEM_PAGE_SIZE      (60*1024*1024)

extern xos_zone_t zone_normal;
extern xos_zone_t zone_user;
extern xos_zone_t zone_dma;

/*
 * 旧模型以 zone 起始页号加数组偏移换算；sparse 必须通过 section 查找。
 * 原宏（包括原用户页反向换算写法）仅留作历史对照，不能单独启用。
 */
#if 0
#define XOS_PAGE_TO_PFN(page) (page - zone_normal.z_vmempage + zone_normal.start_pfn)
#define XOS_PFN_TO_PAGE(pfn)  (zone_normal.z_vmempage +pfn -zone_normal.start_pfn)
#define XOS_USER_PAGE_TO_PFN(page) (page - zone_user.z_vmempage + zone_user.start_pfn)
#define XOS_PFN_TO_USER_PAGE(pfn)  (zone_user.z_vmempage + pfn)
#else
#define XOS_PAGE_TO_PFN(page) xos_page_to_pfn(page)
#define XOS_PFN_TO_PAGE(pfn) xos_zone_pfn_to_page(&zone_normal, (pfn))
#define XOS_USER_PAGE_TO_PFN(page) xos_zone_page_to_pfn(&zone_user, (page))
#define XOS_PFN_TO_USER_PAGE(pfn) xos_zone_pfn_to_page(&zone_user, (pfn))
#endif

#define	XOS_PHY_TO_PFN(paddr)	((unsigned long)((paddr) >> PAGE_SHIFT))

#define XOS_PAGE_TO_PHY(page) (XOS_PAGE_TO_PFN(page)<<PAGE_SHIFT)
#define PHY_TO_VIRT(phy) P2V(phy)


#define XOS_USER_PAGE_TO_phy(page) (XOS_USER_PAGE_TO_PFN(page)<<PAGE_SHIFT)

//extern void xos_zone_init(uint64 virt_start, uint64 virt_end,uint32_t phy_mm_start,uint32_t phy_mm_end);
extern xos_page_t *xos_get_page(xos_zone_t *zone,int order);
extern int  xos_free_pages(xos_zone_t *zone,xos_page_t *page,int order);
extern void mem_init();
extern int xos_zone_init(void);
int xos_zone_selftest(void);
extern const xos_zone_layout_t *xos_get_zone_layouts(int *count);
extern uint64 xos_zone_linear_map_start(void);
extern uint64 xos_zone_linear_map_end(void);
extern int xos_zone_set();

#endif
