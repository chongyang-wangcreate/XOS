/********************************************************
    
    development start: 2023
    All rights reserved
    author :wangchongyang
    email:rockywang599@gmail.com

    Copyright (c) 2023 - 2028 wangchongyang

    it under the terms of the GNU General Public License as published by
    the Free Software Foundation; either version 2 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

********************************************************/


#include "types.h"
#include "mmu.h"
#include "string.h"
#include "printk.h"
#include "spinlock.h"
#include "setup_map.h"
#include "mem_layout.h"
#include "xos_page.h"
#include "mmu.h"
#include "error.h"
#include "xos_mutex.h"
#include "uart.h"
#include "boot_mem.h"
#include "xos_zone.h"
/*
      pgd     pud      pmd      pte     phy_offset
    ------ |------- |------- |--------|------------|
     9b    |  9b    |   9b   |   9b   |   12b      |
*/

#define PGDIR_OFFSET    39
#define PGDIR_SIZE      (1UL << PGDIR_OFFSET)
#define PGDIR_MASK      (~(PGDIR_SIZE-1))
#define PUD_OFFSET      30
#define PUDIR_SIZE     (1<<PUD_OFFSET)
#define PUDIR_MASK      (~(PUDIR_SIZE-1))
#define PMD_OFFSET      21
#define PMD_SIZE        (1<<PMD_OFFSET)
#define PMDIR_MASK      (~(PMD_SIZE-1))
#define PAGE_SIZE       (1<< 12)
#define PTE_ADDR_MASK (~((1UL << PAGE_SHIFT) - 1))


extern uint64_t _load_addr_start;
extern uint64_t kernel_end_phys;
extern uint64 *kernel_pgtbl_tmp;
extern void map_mem_maps(uint64 *kern_pgd);
void xos_map_blocks(void *pgd,const xos_map_desc_t *maps,int nr_cnt);


extern uint64 l1_kernel_pgt[];  
extern uint64 l2_kernel_pgt0[];
extern uint64 l2_kernel_pgt1[];
extern uint64 l1_user_pgt[];
extern void replace_boot_mapping(uint64 *entry, uint64 descriptor);

int boot_mem_3level_maps (pgd_t *pgdir, void *va, uint64 size, unsigned long pa, uint64 prot);
/*
48 位有效地址情况
    映射时需要继续深入搞清几个问题
    每一个pgd 目录项寻址范围时512G
    每一个pud 目录项能寻址 1G
    每一个pmd 目录项能寻址 2M
    每一个pte 目录项能寻址 4K

    48bit 虚拟地址
39 位有效地址情况：
    每一个pgd 目录项寻址范围时1G ,总共512 条目
    每一个pmd 目录项能寻址 2M，总共512 条目
    每一个pte 目录项能寻址 4K  总共512 条目
*/
extern void boot_puts (char *s);
extern int xos_3level_maps (pgd_t *pgdir, void *va, uint64 size, uint64 pa, uint64 ap);


int pte_map(pmd_t *pmd_p, u64 vaddr, u64 end, u64 paddr, u64 attr)
{
    pmd_t *pmd = pmd_p;
    pte_t *pte;
    u64 idx;
    u64 virt_pte_next;
    if(!*pmd){
        
        //地址不存在需要申请
        
    }else{
            
         pte = (pte_t *)((*pmd) & PTE_ADDR_MASK);  //4k align   pte 物理地址，未使能MMU 之前可以这么用
         
    }
    //get pte index
    idx = PTE_IDX(vaddr);
    pte += idx;

    for (virt_pte_next = vaddr; virt_pte_next != end; pte++) 
    {
        virt_pte_next = (virt_pte_next + PAGE_SIZE) & PTE_ADDR_MASK;  //步长4K
        virt_pte_next = virt_pte_next < end ? virt_pte_next : end;
        
        *pte = ((paddr >> PAGE_SHIFT) << PAGE_SHIFT) |PT_ENTRY_TABLE | PT_ENTRY_VALID | attr ;
        paddr += virt_pte_next - vaddr;
        vaddr = virt_pte_next;
    }
    return 0;
}

int pmd_map(pud_t *pud_p, u64 vaddr, u64 end, u64 paddr, u64 attr)
{
    pud_t *pud = pud_p;
    pmd_t *pmd;
    u64 idx;
    u64 virt_pmd_next;
    if(!*pud)
    {
        //地址不存在需要申请
    }else{
         pmd = (pmd_t *)((*pud) & PTE_ADDR_MASK);  //4k align
    }
//  idx = (vaddr >> PMD_OFFSET)&PMDIR_MASK;
    idx = PMD_IDX(vaddr);
    pmd += idx;

    for(virt_pmd_next = vaddr;virt_pmd_next < end;pmd++)
    {
        
        virt_pmd_next = (virt_pmd_next + PMD_SIZE) & PMDIR_MASK; //步长2M
        virt_pmd_next = virt_pmd_next < end ? virt_pmd_next : end;
        pte_map(pmd, vaddr, virt_pmd_next, paddr, attr);

        paddr += virt_pmd_next- vaddr;
        vaddr = virt_pmd_next;
            
    }
    return 0;
}


int pud_map(pgd_t *pgd_p, u64 vaddr, u64 end, u64 paddr, u64 attr)
{
    pgd_t *pgd = pgd_p;
    pud_t *pud;
    u64 idx;
    u64 virt_pud_next;
//    virt_pud_end = ALIGN_UP(vaddr + size, PAGE_SIZE);
    if(!*pgd)
{
        /*
            pud is not exist
        */
        //     u64 pud_paddr = alloc(PAGE_SIZE);
    }else{
         pud = (pud_t *)((*pgd) & PTE_ADDR_MASK);
         }
    
    idx = PUD_IDX(vaddr); //PUD_IDX
    pud += idx;
    
    for(virt_pud_next = vaddr;virt_pud_next < end;pud++)
    {
       
       virt_pud_next = (virt_pud_next + PUDIR_SIZE) & PUDIR_MASK; //步长1G
       virt_pud_next = virt_pud_next < end ? virt_pud_next : end;
       pmd_map(pud, vaddr, virt_pud_next, paddr,attr);
       
        paddr += virt_pud_next - vaddr; //下一次pgd 映射起始物理地址
        vaddr = virt_pud_next; //下一次pgd 映射起始虚拟地址
         
    }
    return 0;
}

int pgd_map(pgd_t *pgd_p,u64 vaddr,u64 paddr,u64 size,u64 attr)
{
    u64 idx;
    u64 virt_next, virt_end;
    pgd_t *pgd = pgd_p;
    
    idx = PGD_IDX(vaddr);

    /*
        根据偏移获取具体的页目录项
    */
    pgd += idx;

    virt_end = ALIGN_UP(vaddr + size, PAGE_SIZE);
    /*
        如果单次映射小于512G则循环一次
        如果大于512G 则循环多次
    */
    for (virt_next = vaddr; virt_next != virt_end; pgd++)
    {
        virt_next = (virt_next + PGDIR_SIZE) & PGDIR_MASK;
        virt_next = virt_next < virt_end ? virt_next : virt_end;
        /*
            virt_next 地址512 对齐，低39bit 清0
        */
        pud_map(pgd, vaddr, virt_next, paddr, attr);

        paddr += virt_next - vaddr; //下一次pgd 映射起始物理地址
        vaddr = virt_next; //下一次pgd 映射起始虚拟地址
    }
    return 0;
}


static inline void flush_tlb (void)
{
    asm volatile("dsb ishst\n\ttlbi vmalle1\n\tdsb ish\n\tisb" ::: "memory");
}

static inline int pt_entry_is_table(uint64_t entry)
{
    return ((entry & (PT_ENTRY_TABLE | PT_ENTRY_VALID)) == (PT_ENTRY_TABLE | PT_ENTRY_VALID));

}

static inline int pt_entry_is_valid(uint64_t entry)
{
    return ((entry & PT_ENTRY_VALID) == PT_ENTRY_VALID);
}

static inline int linear_addr_valid(const void *ptr)
{

    return (uint64_t)ptr >= LINEAR_MAP_VIRT_START &&
           (uint64_t)ptr < LINEAR_MAP_VIRT_END;
}

int xos_pages_map(pgd_t *pgdir, void *va, uint64 size, unsigned long pa, uint64 prot)
{
    xos_3level_maps(pgdir, va,size, pa,  prot);
    return 0;
}

int map_page(pgd_t *pgdir, void *va, uint64 size, unsigned long pa, uint64 prot)
{
    //增加以4k位步长的循环
    return xos_3level_one_pagemap(pgdir, va, pa,  prot);
}

void map_mem(pgd_t *pgdir,const xos_map_desc_t *maps,int nr_cnt)
{
    int i;
    if(pgdir == NULL || maps == NULL || nr_cnt <= 0){
         xos_uart_puts("map_mem  NULL\n\r");
        return ;
    }
    /*for(i = 0; i < nr_cnt ;i++){
         if(((maps[i].virt | maps[i].phys | maps[i].size) & (PMD_SIZE -1)) == 0){
            xos_map_blocks(pgdir,&maps[i],1);
         }else{
            boot_mem_3level_maps(pgdir,(void*)maps[i].virt,maps[i].size,
            maps[i].phys,maps[i].attr);
         }
    }*/
    for(i = 0; i < nr_cnt ;i++){
        boot_mem_3level_maps(pgdir,(void*)maps[i].virt,maps[i].size,
            maps[i].phys,maps[i].attr);
    }
    flush_tlb();
}


/*
    后续增加flags 判断是user 还是kernel
    normal mem maps
*/

int xos_linear_maps(uint64 phy_start, uint64 phy_end)
{
    /*
     * 扩大 RAM 管理后，仍须在建立页表前检查别名范围，防止 PA 加偏移进入镜像区。
     * 端点采用包含式，倒置或超过线性区容量的请求必须在修改页表前拒绝。
     */
    if(phy_start < LINEAR_PHYS_START || phy_start > phy_end ||
       phy_end >= LINEAR_PHYS_LIMIT){
        return -1;
    }
    uint64 map_size = phy_end - phy_start + 1;
    int ret;
   // pgd_t *pgdir = P2V(kernel_pgtbl_tmp);
    pgd_t *pgdir = l1_kernel_pgt;

    put_hex((uint64)pgdir);

    void *map_vaddr_star = P2V(phy_start);

    uint64  prot = PG_RW_EL1 | ATTR_UXN | ATTR_PXN;
    
    ret = boot_mem_3level_maps(pgdir, map_vaddr_star,map_size, phy_start,prot);
//    xos_3level_maps(pgdir, map_vaddr_star,map_size, phy_start,prot);
    flush_tlb ();
    return ret;
}


/*
extern char _load_addr_start_virt[];
extern char kernel_end_phys_virt[];
void all_phys_linear_map()
{
    uint64_t p_start = (uint64_t)_load_addr_start_virt - VA_KERNEL_START;  // 转为物理地址
    uint64_t p_end   = (uint64_t)kernel_end_phys_virt - VA_KERNEL_START;  // 如果 kernel_end_phys 已经是物理地址，则直接使用
    xos_linear_maps(p_start, p_end);

 
    xos_linear_maps(PHY_MEM_PAGE_START, PHY_MEM_PAGE_END);

}*/
extern uint8_t _zone_metadata_start[];
extern uint8_t _zone_metadata_end[];
extern char _load_addr_start_virt[];
extern char kernel_end_phys_virt[];

extern char __text[];
extern char _etext[];
extern char _srodata[];
extern char _erodata[];
extern char _sdata[];
extern char _edata[];
extern char __init_begin[];
extern char __init_end[];
extern char __bss_start[];
extern char __bss_end[];

#define KERNEL_TEXT_PROT      (PG_RO_EL1 | ATTR_UXN)
#define KERNEL_RODATA_PROT    (PG_RO_EL1 | ATTR_UXN | ATTR_PXN)
#define KERNEL_DATA_PROT      (PG_RW_EL1 | ATTR_UXN | ATTR_PXN)

static int xos_kernel_section_map(pgd_t *pgdir, char *start, char *end, uint64 prot)
{
    uint64 vstart = ALIGN_DOWN((uint64)start, PAGE_SIZE);
    uint64 vend = ALIGN_UP((uint64)end, PAGE_SIZE);

    if (vend <= vstart) {
        return 0;
    }

    return boot_mem_3level_maps(pgdir, (void *)vstart, vend - vstart,
                                KERNEL_IMAGE_V2P(vstart), prot);
}

int xos_kernel_map(void)
{
    int ret;
    pgd_t *image_pgdir = (pgd_t *)boot_alloc_virt(PAGE_SIZE);
    pgd_t *linear_pgdir = (pgd_t *)boot_alloc_virt(PAGE_SIZE);
    pmd_t *linear_pmd = (pmd_t *)boot_alloc_virt(PAGE_SIZE);
    printk(PT_DEBUG, "image_pgdir_addr=%lx\n",(unsigned long)image_pgdir);
    printk(PT_DEBUG, "linear_pgdir_addr=%lx\n",(unsigned long)linear_pgdir);
    printk(PT_DEBUG, "linear_pmd_addr=%lx\n",(unsigned long)linear_pmd);
    unsigned long image_index = PGD_IDX((uint64)__text);

    void (*replace_mapping)(uint64 *, uint64) =
        (void (*)(uint64 *, uint64))KERNEL_IMAGE_V2P(replace_boot_mapping);
    memset(image_pgdir, 0, PAGE_SIZE);
    memset(linear_pgdir, 0, PAGE_SIZE);
    ret = xos_kernel_section_map(image_pgdir, __text, _etext,KERNEL_TEXT_PROT);
    if (ret < 0){
        return ret;
    } 
    ret = xos_kernel_section_map(image_pgdir, _srodata, _erodata,KERNEL_RODATA_PROT);
    if (ret < 0){
       return ret;
    }

    /*
     * Keep the linker guard pages between .data, .bss and the reserved
     * kernel area unmapped. Mapping one continuous range to kernel_end would
     * turn those guard pages into ordinary writable pages.
    */
    ret = xos_kernel_section_map(image_pgdir, _sdata, _edata,KERNEL_DATA_PROT);
    if (ret < 0){
        return ret;
    } 
    ret = xos_kernel_section_map(image_pgdir, __bss_start, __bss_end,KERNEL_DATA_PROT);
    if (ret < 0){
        return ret;
    } 
    ret = xos_kernel_section_map(image_pgdir, __init_begin, __init_end,KERNEL_DATA_PROT);
    if (ret < 0) {
        return ret;
    }
    printk(PT_DEBUG, "kernel map finish FFFFFFFFFFF\n");
    replace_mapping((uint64 *)(KERNEL_IMAGE_V2P(l1_kernel_pgt) + image_index * sizeof(pgd_t)),
                    image_pgdir[image_index]);

    flush_tlb();
    printk(PT_ERROR, "Kernel section map finish\n");
    return 0;
}  

/*
 * 描述符存储可位于任意可用段，先映射它，再映射 DMA/内核实际可用区间。
 * zone 的首尾只是包含空洞的描述跨度，不能直接将整个跨度当作 RAM 映射。
 */
int all_phys_linear_map(void)
{
    const xos_zone_plan_t *plan = xos_get_zone_plan();
    uint32 metadata_index;
    int zone_id;
    uint64_t meta_start = KERNEL_IMAGE_V2P(_zone_metadata_start);
    uint64_t meta_end = KERNEL_IMAGE_V2P(_zone_metadata_end) - 1;
    if(plan == NULL || xos_linear_maps(meta_start, meta_end) < 0){
        return -1;
    }
    /*
     * 描述符可分散在多个物理段。必须在 buddy 初始化访问任何 page 之前，
     * 为全部元数据建立映射；不能将首尾跨度映射成包含空洞的连续 RAM。
     */
    for(metadata_index = 0; metadata_index < plan->metadata_regions.count; metadata_index++){
        const xos_memblock_region_t *metadata = &plan->metadata_regions.regions[metadata_index];
        if(xos_linear_maps(metadata->base, metadata->base + metadata->size - 1) < 0){
            return -1;
        }
    }
    for(zone_id = 0; zone_id < ZONE_MAX; zone_id++){
        const xos_zone_layout_t *layout = &plan->layouts[zone_id];
        uint32 index;
        if(zone_id == ZONE_USER){
            continue;
        }
        for(index = 0; index < plan->available.count; index++){
            const xos_memblock_region_t *region = &plan->available.regions[index];
            uint64 start = region->base > layout->start ? region->base : layout->start;
            uint64 end = region->base + region->size;
            if(end > layout->end + 1){
                end = layout->end + 1;
            }
            if(start < end && xos_linear_maps(start, end - 1) < 0){
                return -1;
            }
        }
    }
    printk(PT_WARRING, "Multi-region linear mapping complete\n");
    return 0;
}

pmd_t* get_pmd(pgd_t *pgdir, void *va)
{
    int pgdidx;
    uint64	*level2;
    uint64 virt = (uint64)va;

    pgdidx = PGD_IDX(virt); 
   
    
    level2 = (uint64 *)(pgdir[pgdidx] & PG_4k_ADDR_MASK);

    return level2;

}

pte_t *get_pte(pmd_t *pmd,void *va)
{
    
    int		pmdidx;
    uint64	*level3;
    uint64 virt = (uint64)va;
    
    pmdidx = PMD_IDX(virt);
    level3 = (uint64 *)(pmd[pmdidx] & PG_4k_ADDR_MASK);
    return level3;
}



/*
    set 2 level page

    PGD   (Page Global Directory)                    bit[39:30]      level1

    PMD   (Page Middle Directory)                    bit[30:21]     level2

    属性配置查阅了大量资料,为方便大家查看 mmu.c mmu.h 文件中做了大量注释

*/

void xos_2level_maps(uint64 *pgd,uint64 virt, uint64 phy, uint len, uint64 mm_attr)
{
    int idx;
    int pmdidx;
    uint64 pte;  //pte 由pteaddr,和相应的标志位组成
    pmd_t *pmd_base;
   
    for (idx = 0; idx < len; idx = idx + 0x200000) {
        pmd_base = get_pmd((pgd_t*)pgd, (void*)virt);
        pte = phy & PMD_MASK;

        pte |= ACCESS_FLAG | SH_IN_SH | PG_RW_EL1 | NON_SECURE_PA | PT_ENTRY_NEXT_BLOCK | PT_ENTRY_VALID |mm_attr;

        pmdidx = PMD_IDX(virt);
        pmd_base[pmdidx] = pte;

        virt = virt + 0x200000;
        phy = phy + 0x200000;
    }

}
void xos_map_blocks(void *pgd,const xos_map_desc_t *maps,int nr_cnt)
{
    int i;
    for(i = 0; i < nr_cnt ;i++){
        xos_uart_puts("xos_map_blocks\n");
        xos_2level_maps((uint64*)pgd,maps[i].virt,maps[i].phys,
                                         maps[i].size,
                                         maps[i].attr);
        
    }
}
/*
    通过va 找到对应的pa
*/
int find_pte_phy(pgd_t *pgdir, void *va,uint64 *phy_addr)
{
        char *start;
        pgd_t *pgd;
        pmd_t *pmd_array_base;
        pmd_t *pmd;
        pte_t *pte_array_base;
        pte_t *pte;
        
        start = (char*) ALIGN_DOWN(va, PTE_ENTRY_SIZE);

        pgd = &pgdir[PGD_IDX((uint64)start)];
        if(*pgd & (PT_ENTRY_TABLE | PT_ENTRY_VALID)){
            pmd_array_base = (pmd_t*) P2V((*pgd) & PG_4k_ADDR_MASK);
        }else{
            return -EFAULT;
        }
        pmd = &pmd_array_base[PMD_IDX(start)]; /*根据虚拟地址找到对应的pmd 项地址*/
        if(*pmd &(PT_ENTRY_TABLE | PT_ENTRY_VALID)){
            pte_array_base = (pte_t*) P2V((*pmd) & PG_4k_ADDR_MASK);
        }else{
            return -EFAULT;
        }

        pte =  &pte_array_base[PTE_IDX(start)];
        
        if((*pte&PG_4k_ADDR_MASK) == 0){
             return -EFAULT;
        }
        *phy_addr = (*pte&PG_4k_ADDR_MASK);
        return 0;
}

/*
    20240302 我们当前需要创建三级页表，三级足够了
    202603.29 需要增加flag 判断，页表映射不完善，zone 系统没设置完不能使用buddy 子系统
    所以需要增加判断 zone_init_done = 0 这时候需要使用boot_mem 分配物理地址空间
    
*/

int xos_3level_maps (pgd_t *pgdir, void *va, uint64 size, unsigned long pa, uint64 prot)
{
    char *start, *last;
    pgd_t *pgd;
    pmd_t *pmd_array_base;
    pmd_t *pmd;
    pte_t *pte_array_base;
    pte_t *pte;
    int step_val =0;
    start = (char*) ALIGN_DOWN(va, PTE_ENTRY_SIZE);
    last = (char*) ALIGN_DOWN((uint64)va + size - 1, PTE_ENTRY_SIZE);
    /*
        for 循环每次va pa 都移动4k 步长，
    */
    for(;step_val < size ; step_val += PTE_ENTRY_SIZE){
        
        pgd = &pgdir[PGD_IDX((uint64)start)];  /*开始本来想直接使用*pgdir[PGD_IDX(uint64)va]&PG_4k_ADDR_MASK，太长了不美观*/
        
        if(*pgd & (PT_ENTRY_TABLE | PT_ENTRY_VALID)){ /*判断一级页表页表项项是否有效*/
            pmd_array_base = (pmd_t*) P2V((*pgd) & PG_4k_ADDR_MASK);
        }else{
            /*
                无效 申请页表空间，并将页表基地址放入pmd 对应的页表项中
            */
            pmd_array_base = (pmd_t*)xos_get_free_page(0,0);

            memset(pmd_array_base, 0, PTE_ENTRY_SIZE);
            /*
                二级某个页表创建完毕，并且将页表基地址加入到一级页表(我们也成为页目录)某个目录项中

            */
            *pgd = LINEAR_V2P_UL(pmd_array_base) | PT_ENTRY_TABLE | PT_ENTRY_VALID;  
        }
        /*
            二级页表空间在上面已经申请完毕，下面开始初始化二级页表pmd
        */
        pmd = &pmd_array_base[PMD_IDX(start)]; /*根据虚拟地址找到对应的pmd 项地址*/
        if (*pmd & (PT_ENTRY_TABLE | PT_ENTRY_VALID)) /*判断二级页表页表项是否有效*/
        {
            pte_array_base = (pte_t*) P2V((*pmd) & PG_4k_ADDR_MASK);
        }else{
            pte_array_base = (pte_t*) xos_get_free_page(0,0);
            
            printk(PT_DEBUG,"%s:%d,pte_array_phy_base=%lx\n\r",__FUNCTION__,__LINE__,V2P(pte_array_base));
            memset(pte_array_base, 0, PTE_ENTRY_SIZE);

            *pmd = LINEAR_V2P_UL(pte_array_base) | PT_ENTRY_TABLE | PT_ENTRY_VALID;
        }
        
        pte =  &pte_array_base[PTE_IDX(start)];     /*pte_array_base 三级页表基地址，偏移找到具体三级页表项*/
        /*
            配置相应的三级页表项
        */
        *pte = pa | ACCESS_FLAG | SH_IN_SH | prot | NON_SECURE_PA | PT_ATTRINDX(MT_NORMAL) | PT_ENTRY_PAGE | PT_ENTRY_VALID;

        if (start == last) {
            break;
        }

        start += PTE_ENTRY_SIZE;
        pa += PTE_ENTRY_SIZE;
    }
   
    return 0;

}



int boot_mem_3level_maps (pgd_t *pgdir, void *va, uint64 size, unsigned long pa, uint64 prot)
{
    char *start, *last;
    pgd_t *pgd;
    pmd_t *pmd_array_base;
    pmd_t *pmd;
    pte_t *pte_array_base;
    pte_t *pte;
    uint64 step_val = 0;
    start = (char*) ALIGN_DOWN(va, PTE_ENTRY_SIZE);
    last = (char*) ALIGN_DOWN((uint64)va + size - 1, PTE_ENTRY_SIZE);
    /*
        for 循环每次va pa 都移动4k 步长，
    */
   
    for(;step_val < size ; step_val += PTE_ENTRY_SIZE){
        
        pgd = &pgdir[PGD_IDX((uint64)start)];  /*开始本来想直接使用*pgdir[PGD_IDX(uint64)va]&PG_4k_ADDR_MASK，太长了不美观*/
        if(pt_entry_is_table(*pgd)){ /*判断一级页表页表项项是否有效*/
            pmd_array_base = (pmd_t*) P2V((*pgd) & PG_4k_ADDR_MASK);
        }else if(pt_entry_is_valid(*pgd)){
            printk(PT_WARRING,"%s:%d,pgd block entry=%lx for va=%lx\n\r",__FUNCTION__,__LINE__,(unsigned long)*pgd,
         (unsigned long )start);
          return -1;
        }else{
            /*
                无效 申请页表空间，并将页表基地址放入pmd 对应的页表项中
            */
            pmd_array_base = (pmd_t*)boot_alloc_virt(4096);
            memset(pmd_array_base, 0, PTE_ENTRY_SIZE);
            /*
                二级某个页表创建完毕，并且将页表基地址加入到一级页表(我们也成为页目录)某个目录项中

            */
            *pgd = LINEAR_V2P_UL(pmd_array_base) | PT_ENTRY_TABLE | PT_ENTRY_VALID;  
        }
        /*
            二级页表空间在上面已经申请完毕，下面开始初始化二级页表pmd
        */
        pmd = &pmd_array_base[PMD_IDX(start)]; /*根据虚拟地址找到对应的pmd 项地址*/
        /*
         * 完整且对齐的 2 MiB 区域使用块映射，避免管理接近 1 GiB 内存时
         * 耗尽启动页表池；已有三级页表仍保留，局部映射不会扩大到保留空洞。
         * 修改有效块的属性必须执行 break-before-make，不能直接覆写活动页表。
         */
        if(!pt_entry_is_table(*pmd) &&
           !(((uint64)start | pa) & (PMD_ENTRY_SIZE - 1)) &&
           size - step_val >= PMD_ENTRY_SIZE){
            uint64 entry = pa | ACCESS_FLAG | SH_IN_SH | prot | NON_SECURE_PA |
                           PT_ATTRINDX(MT_NORMAL) | PT_ENTRY_VALID;
            if(pt_entry_is_valid(*pmd)){
                if((*pmd & PG_4k_ADDR_MASK & PMD_MASK) != pa){
                    return -1;
                }
                if(*pmd != entry){
                    ((void (*)(uint64 *, uint64))KERNEL_IMAGE_V2P(replace_boot_mapping))(
                        (uint64 *)V2P(pmd), entry);
                }
            }else{
                *pmd = entry;
            }
            start += PMD_ENTRY_SIZE;
            pa += PMD_ENTRY_SIZE;
            step_val += PMD_ENTRY_SIZE - PTE_ENTRY_SIZE;
            continue;
        }
        if (pt_entry_is_table(*pmd)) /*判断二级页表页表项是否有效*/
        {
            pte_array_base = (pte_t*) P2V((*pmd) & PG_4k_ADDR_MASK);
        }else if(pt_entry_is_valid(*pmd)){
            /*页表项有效且属于block映射*/
            uint64 block_start = *pmd & PG_4k_ADDR_MASK & PMD_MASK;
            uint64 block_flags = *pmd & ~PG_4k_ADDR_MASK;
            int page_index;

            if(block_start != (pa & PMD_MASK)){
                return -1;
            }
            pte_array_base = (pte_t *)boot_alloc_virt(PAGE_SIZE);
            for(page_index = 0; page_index < PTE_ENTRY_NUMS; page_index++){
                pte_array_base[page_index] = (block_start + page_index * PAGE_SIZE) |
                                             block_flags | PT_ENTRY_PAGE;
            }
            /*覆盖原pmd目录项，更改原BLOCK 属性为 TABLE*/
            ((void (*)(uint64 *, uint64))KERNEL_IMAGE_V2P(replace_boot_mapping))(
                (uint64 *)V2P(pmd), V2P(pte_array_base) | PT_ENTRY_TABLE | PT_ENTRY_VALID);
        }else{
            pte_array_base = (pte_t*) boot_alloc_virt(4096);
            
           // printk(PT_DEBUG,"%s:%d,pte_array_phy_base=%lx\n\r",__FUNCTION__,__LINE__,V2P(pte_array_base));
            memset(pte_array_base, 0, PTE_ENTRY_SIZE);

            *pmd = LINEAR_V2P_UL(pte_array_base) | PT_ENTRY_TABLE | PT_ENTRY_VALID;
        }
        
        pte =  &pte_array_base[PTE_IDX(start)];     /*pte_array_base 三级页表基地址，偏移找到具体三级页表项*/
        /*
            配置相应的三级页表项
        */
        *pte = pa | ACCESS_FLAG | SH_IN_SH | prot | NON_SECURE_PA | PT_ATTRINDX(MT_NORMAL) | PT_ENTRY_PAGE | PT_ENTRY_VALID;

        if (start == last) {
            break;
        }

        start += PTE_ENTRY_SIZE;
        pa += PTE_ENTRY_SIZE;
    }
   
    return 0;

}


int xos_3level_one_pagemap (pgd_t *pgdir, void *va,  unsigned long pa, uint64 prot)
{
    char *start;
//    char *last;
    pgd_t *pgd;
    pmd_t *pmd_array_base;
    pmd_t *pmd;
    pte_t *pte_array_base;
    pte_t *pte;
    printk(PT_DEBUG,"%s:%d\n\r",__FUNCTION__,__LINE__);
    start = va;
    {
        pgd = &pgdir[PGD_IDX((uint64)start)];  /*开始本来想直接使用*pgdir[PGD_IDX(uint64)va]&PG_4k_ADDR_MASK，太长了不美观*/
        
        if(pt_entry_is_table(*pgd)){ /*判断一级页表页表项项是否有效*/
            pmd_array_base = (pmd_t*) P2V((*pgd) & PG_4k_ADDR_MASK);
        }else if(pt_entry_is_valid(*pgd)){

          printk(PT_DEBUG,"%s:%d,pgd block entry=%lx for va=%lx\n\r",__FUNCTION__,__LINE__,(unsigned long)*pgd,(unsigned long )start);
          return -1;
        }else{
            /*
                无效 申请页表空间，并将页表基地址放入pmd 对应的页表项中
            */
            pmd_array_base = (pmd_t*)xos_get_free_page(0,0);
            if(!pmd_array_base || !linear_addr_valid(pmd_array_base)){

                return -1;
            }
            printk(PT_DEBUG,"%s:%d,pmd_array_base=%lx\n\r",__FUNCTION__,__LINE__,(unsigned long)pmd_array_base);

            memset(pmd_array_base, 0, PTE_ENTRY_SIZE);
            /*
                二级某个页表创建完毕，并且将页表基地址加入到一级页表(我们也成为页目录)某个目录项中

            */
            *pgd = LINEAR_V2P_UL(pmd_array_base) | PT_ENTRY_TABLE | PT_ENTRY_VALID;  
        }
        /*
            二级页表空间在上面已经申请完毕，下面开始初始化二级页表pmd
        */
        pmd = &pmd_array_base[PMD_IDX(start)]; /*根据虚拟地址找到对应的pmd 项地址*/
        if (pt_entry_is_table(*pmd)) /*判断二级页表页表项是否有效*/
        {
            pte_array_base = (pte_t*) P2V((*pmd) & PG_4k_ADDR_MASK);
        }else if(pt_entry_is_valid(*pmd)){
            printk(PT_DEBUG,"%s:%d,pgd block entry=%lx for va=%lx\n\r",__FUNCTION__,__LINE__,(unsigned long)*pgd,
            (unsigned long )start);
            return -1;
        }else{
            pte_array_base = (pte_t*) xos_get_free_page(0,0);
            if(!pte_array_base || !linear_addr_valid(pte_array_base)){
                return -1;
            }
            printk(PT_DEBUG,"%s:%d,pte_array_phy_base=%lx\n\r",__FUNCTION__,__LINE__,V2P(pte_array_base));
            memset(pte_array_base, 0, PTE_ENTRY_SIZE);

            *pmd = LINEAR_V2P_UL(pte_array_base) | PT_ENTRY_TABLE | PT_ENTRY_VALID;
        }
        
        pte =  &pte_array_base[PTE_IDX(start)];     /*pte_array_base 三级页表基地址，偏移找到具体三级页表项*/

        /*
            配置相应的三级页表项
        */
        *pte = pa | ACCESS_FLAG | SH_IN_SH | prot | NON_SECURE_PA | PT_ATTRINDX(MT_NORMAL) | PT_ENTRY_PAGE | PT_ENTRY_VALID;
    }
    return 0;

}


int is_pmd_empty(pmd_t *pmd)
{
    // 只需要检查当前的 pmd 项是否有效
    if (*pmd & PT_ENTRY_VALID) {
        return 0;  // 该 pmd 项有效
    }
    return 1;  // 该 pmd 项无效
}


int xos_3level_onepage_umap(pgd_t *pgdir, void *va)
{
    char *start = va;
    pgd_t *pgd;
    pmd_t *pmd_array_base;
    pmd_t *pmd;
    pte_t *pte_array_base;
    pte_t *pte;

    // 访问一级页表
    pgd = &pgdir[PGD_IDX((uint64)start)];
    if (*pgd & (PT_ENTRY_TABLE | PT_ENTRY_VALID)) {
        pmd_array_base = (pmd_t*)P2V(*pgd & PG_4k_ADDR_MASK);  // 获取二级页表基址
    } else {
        return -1;  // 一级页表无效，无法解除映射
    }

    // 访问二级页表
    pmd = &pmd_array_base[PMD_IDX(start)];
    if (*pmd & (PT_ENTRY_TABLE | PT_ENTRY_VALID)) {
        pte_array_base = (pte_t*)P2V(*pmd & PG_4k_ADDR_MASK);  // 获取三级页表基址
    } else {
        return -1;  // 二级页表无效，无法解除映射
    }

    // 访问三级页表
    pte = &pte_array_base[PTE_IDX(start)];
    if (*pte & PT_ENTRY_VALID) {
        *pte = 0;  // 将页表项清零或设置为无效
    } else {
        return -1;  // 三级页表项无效，无法解除映射
    }

    // 清空二级页表项
    if (is_pmd_empty(pmd)) {
        *pgd = 0;  // 清空一级页表项
        xos_free_page(pmd_array_base);  // 释放二级页表
    }

    return 0;
}



void complete_last_page_map(pte_t *pte,uint64 phys,uint64 prot)
{
    
}
pte_t * copy_create_3level_page(pgd_t *pgdir, void *va)
{

    char *start;
    pgd_t *pgd;
    pmd_t *pmd_array_base;
    pmd_t *pmd;
    pte_t *pte_array_base;
    pte_t *pte;
    start = va;
    pgd = &pgdir[PGD_IDX((uint64)start)];  
    if(*pgd & (PT_ENTRY_TABLE | PT_ENTRY_VALID)){ /*判断一级页表页表项项是否有效*/
            pmd_array_base = (pmd_t*) P2V((*pgd) & PG_4k_ADDR_MASK);
     }else{
            /*
                无效 申请页表空间，并将页表基地址放入pmd 对应的页表项中
            */
            pmd_array_base = (pmd_t*)xos_get_free_page(0,0);
            printk(PT_DEBUG,"%s:%d,pmd_array_base=%lx\n\r",__FUNCTION__,__LINE__,(unsigned long)pmd_array_base);

            memset(pmd_array_base, 0, PTE_ENTRY_SIZE);
            /*
                二级某个页表创建完毕，并且将页表基地址加入到一级页表(我们也成为页目录)某个目录项中

            */
            *pgd = LINEAR_V2P_UL(pmd_array_base) | PT_ENTRY_TABLE | PT_ENTRY_VALID;  
     }
    pmd = &pmd_array_base[PMD_IDX(start)]; /*根据虚拟地址找到对应的pmd 项地址*/
    if (*pmd & (PT_ENTRY_TABLE | PT_ENTRY_VALID)) /*判断二级页表页表项是否有效*/
    {
        pte_array_base = (pte_t*) P2V((*pmd) & PG_4k_ADDR_MASK);
    }else{
        pte_array_base = (pte_t*) xos_get_free_page(0,0);
        printk(PT_DEBUG,"%s:%d,pte_array_phy_base=%lx\n\r",__FUNCTION__,__LINE__,V2P(pte_array_base));
        memset(pte_array_base, 0, PTE_ENTRY_SIZE);

        *pmd = LINEAR_V2P_UL(pte_array_base) | PT_ENTRY_TABLE | PT_ENTRY_VALID;
    }
    
    pte =  &pte_array_base[PTE_IDX(start)];     /*pte_array_base 三级页表基地址，偏移找到具体三级页表项*/
    return pte;
}

#if LEVEL_4
int xos_4level_maps (pgd_t *pgdir, void *va, uint size, uint pa, uint64 ap)
{
    char *a, *last;
    pgd_t *pgd;
    pud_t *pud_array_base;
    pud_t *pud;
    pmd_t *pmd_array_base;
    pmd_t *pmd;
    pte_t *pte_array_base;
    pte_t *pte;
    int step_val =0;
    
    a = (char*) align_down(va, PTE_ENTRY_SIZE);
    last = (char*) align_down((uint64)va + size - 1, PTE_ENTRY_SIZE);
    /*
        for 循环每次va pa 都移动4k 步长，
    */
    
    for(;step_val < size ; step_val += PTE_ENTRY_SIZE){
        pgd = &pgdir[PGD_IDX((uint64)a)];  /*开始本来想直接使用*pgdir[PGD_IDX(uint64)va]&PG_4k_ADDR_MASK*/
        
        if(*pgd & (PT_ENTRY_TABLE | PT_ENTRY_VALID)){ /*判断一级页表页表项项是否有效*/
            pud_array_base = (pmd_t*) P2V((*pgd) & PG_4k_ADDR_MASK);
        }else{
            /*
                申请页表空间，并将页表基地址放入pmd 对应的页表项中
            */
            pud_array_base = (pmd_t*)xos_get_free_page(0,0);
            memset(pud_array_base, 0, PTE_ENTRY_SIZE);
            /*
                二级某个页表创建完毕，并且将页表基地址加入到一级页表(我们也成为页目录)某个目录项中

            */
            *pgd = LINEAR_V2P_UL(pud_array_base) | PT_ENTRY_TABLE | PT_ENTRY_VALID;  
        }
        /*
            二级页表项目
        */
        pud = pud_array_base[PUD_IDX(a)];
        if(*pud & (PT_ENTRY_TABLE | PT_ENTRY_VALID)){ /*判断二级页表页表项项是否有效*/
            pmd_array_base = (pmd_t*) P2V((*pud) & PG_4k_ADDR_MASK);
        }else{
            /*
                申请页表空间，并将页表基地址放入pmd 对应的页表项中
            */
            pmd_array_base = (pmd_t*)xos_get_free_page(0,0);
            memset(pmd_array_base, 0, PTE_ENTRY_SIZE);
            /*
                二级某个页表创建完毕，并且将页表基地址加入到一级页表(我们也成为页目录)某个目录项中

            */
            *pud = LINEAR_V2P_UL(pmd_array_base) | PT_ENTRY_TABLE | PT_ENTRY_VALID;  
        }
        /*
            三级页表空间在上面已经申请完毕，下面开始初始化二级页表pmd
        */
        pmd = &pmd_array_base[PMD_IDX(a)]; /*根据虚拟地址找到对应的pmd 项地址*/
        if (*pmd & (PT_ENTRY_TABLE | PT_ENTRY_VALID)) /*判断三级页表页表项是否有效*/
        {
            pte_array_base = (pte_t*) P2V((*pmd) & PG_4k_ADDR_MASK);
        }else{
            
            pte_array_base = (pmd_t*)xos_get_free_page(0,0);
            memset(pte_array_base, 0, PTE_ENTRY_SIZE);

            *pmd = LINEAR_V2P_UL(pte_array_base) | PT_ENTRY_TABLE | PT_ENTRY_VALID;
        }
        
        pte =  &pte_array_base[PTE_IDX(a)];     /*pte_array_base 三级页表基地址，偏移找到具体三级页表项*/

        /*
            配置相应的四级页表项
        */
        *pte = pa | ACCESS_FLAG | SH_IN_SH | ap | NON_SECURE_PA | PT_ATTRINDX(MT_NORMAL) | PT_ENTRY_PAGE | PT_ENTRY_VALID;

        if (a == last) {
            break;
        }

        a += PTE_ENTRY_SIZE;
        pa += PTE_ENTRY_SIZE;
    }

    return 0;

}
#endif

