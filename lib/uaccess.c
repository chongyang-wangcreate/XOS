#include "types.h"
#include "list.h"
#include "string.h"
#include "spinlock.h"
#include "xos_mutex.h"
#include "mem_layout.h"
#include "mmu.h"
#include "phy_mem.h"
#include "printk.h"
#include "gic-v3.h"
#include "tick_timer.h"
#include "fs.h"
#include "task.h"
#include "kernel_types.h"
#include "schedule.h"
#include "setup_map.h"
#include "interrupt.h"
#include "user_map.h"
#include "error.h"
#include "uio.h"



static struct vm_area_struct *find_vma_by_addr(void *vaddr)
{

    unsigned long u_vaddr = (unsigned long)vaddr;
    struct vm_area_struct *iter_mmap;
    if(!current_task || !current_task->mm){
        return NULL;
    }
    iter_mmap = current_task->mm->mmap;
    while(iter_mmap != NULL){
        if(iter_mmap->vm_start <= u_vaddr && u_vaddr < iter_mmap->vm_end){
            return iter_mmap;
        }
        iter_mmap = iter_mmap->vm_next;
    }
    return NULL;
}


int check_addr_is_legal(void *vaddr)
{
    unsigned long u_vaddr = (unsigned long)vaddr;
    struct vm_area_struct *tmp_mmap = current_task->mm->mmap;
    /*
        遍历vma 查看是否位于某个有效的vma
    */
    struct vm_area_struct *iter = tmp_mmap;
    while(iter){
        if (iter->vm_start <= u_vaddr && u_vaddr < iter->vm_end){
            return 1;
        }
        iter = iter->vm_next;
    }
    return 0;
}

int check_addr_is_writable(void *vaddr)
{
    unsigned long u_vaddr = (unsigned long)vaddr;
    struct vm_area_struct *tmp_mmap = current_task->mm->mmap;
    /*
        遍历vma 查看是否位于某个有效的vma
    */
    struct vm_area_struct *iter = tmp_mmap;
    while(iter){
        if (iter->vm_start <= u_vaddr && u_vaddr < iter->vm_end){
            if(iter->vm_flags &VM_WRITE){
                return 1;
            }
            return 0;
        }
        iter = iter->vm_next;
    }
    return 0;
}

int check_addr_is_readable(void *vaddr)
{
    unsigned long u_vaddr = (unsigned long)vaddr;
    struct vm_area_struct *tmp_mmap = current_task->mm->mmap;
    /*
        遍历vma 查看是否位于某个有效的vma
    */
    struct vm_area_struct *iter = tmp_mmap;
    while(iter){
        if (iter->vm_start <= u_vaddr && u_vaddr < iter->vm_end){
            if(iter->vm_flags &VM_READ){
                return 1;
            }
            return 0;
        }
        iter = iter->vm_next;
    }
    return 0;
}

/*
    There are still many issues left. Will sort them out later.
    Recorded on 2026.07.25

    2026.11.15
    检查整个用户地址区间VMA 权限。
    先校验用户空间边界及加法溢出，再逐段跨越相邻 VMA，不允许中间存在空洞。
*/
static int user_range_in_vma(void *vaddr ,unsigned long size,int need_write)
{
    unsigned long start = (unsigned long)vaddr;
    unsigned long end;
    struct vm_area_struct *vma;

    if(size == 0){
        return 1;
    }
    if(start >= USER_STACK_TOP || size > USER_STACK_TOP - start){
        return 0;
    }
    end = start + size;
    while(start < end){
        vma = find_vma_by_addr((void *)start);
        if(!vma || !(vma->vm_flags & (need_write ? VM_WRITE : VM_READ))){
            return 0;
        }
        start = vma->vm_end < end ? vma->vm_end : end;
    }
    return 1;
}

/*
    VMA 权限通过后逐页准备映射，按需触发缺页分配以及写时复制。
    全范围准备成功后才允许后续 memcpy，避免直接访问未映射或只读的用户页。
*/
static int prepare_user_range(void *address, unsigned long size, int write)
{
    unsigned long start = (unsigned long)address;
    unsigned long last;
    unsigned long page;
    if(!user_range_in_vma(address, size, write)){
        return 0;
    }
    if(!size){
        return 1;
    }
    last = (start + size - 1) & ~(PAGE_SIZE - 1UL);
    page = start & ~(PAGE_SIZE - 1UL);
    for(;;){
        uint64 physical;
        pte_t *entry;
        if(find_pte_phy(current_task->task_pgd, (void *)page, &physical) < 0){
            if(page_fault(current_task, page, 0x07 | (write ? 1UL << 6 : 0)) < 0){
                return 0;
            }
        }
        entry = copy_create_3level_page(current_task->task_pgd, (void *)page);
        if(!entry || !(*entry & PT_ENTRY_VALID) || !(*entry & PG_RW_EL1_EL0)){
            return 0;
        }
        if(write && (*entry & AP_MASK) != PG_RW_EL1_EL0){
            if(!(*entry & PTE_COW) ||
               page_fault(current_task, page, 0x0f | (1UL << 6)) < 0){
                return 0;
            }
        }
        if(page == last){
            break;
        }
        page += PAGE_SIZE;
    }
    return 1;
}

int prepare_user_write(void *address, unsigned long size)
{
    return prepare_user_range(address, size, 1) ? 0 : -EFAULT;
}

unsigned long copy_from_user(void *to ,const void *from,unsigned long size)
{
    /*
        1. from in valid vma range
        2. from Does the VMA where from is located have read permission

        from：指向用户空间的源数据地址的指针。
        to：指向内核空间的目标内存地址的指针。
        size：要复制的字节数。
        返回值：返回未成功复制的字节数
    */
    if(!prepare_user_range((void *)from, size, 0)){
        return size;
    }
    memcpy(to, from, size);
    return 0;
}

int copy_user_path(char *to, const char *from, unsigned int size)
{
    unsigned long address = (unsigned long)from;
    unsigned int index;
    if(!from){
        return -EFAULT;
    }
    if(!size){
        return -EINVAL;
    }
    for(index = 0; index < size; index++){
        if(address + index < address ||
           copy_from_user(to + index, (const void *)(address + index), 1)){
            return -EFAULT;
        }
        if(!to[index]){
            return index ? (int)index : -ENOENT;
        }
    }
    return -ENAMETOOLONG;
}

/*
    to do
    Address validity check
    Note that the current function implementation is incorrect

    to：指向用户空间的目标内存地址的指针，。
    from：指向内核空间的源数据地址的指针。
    size：要复制的字节数。
    返回值：返回未成功复制的字节数


*/

unsigned long copy_to_user(void *to ,const void *from,unsigned long size)
{
    /*
        1. to in valid vma range
        2. to   Does the VMA where to is located have write permission

        通过to 值找到对应的vma ,判断if(vma->vm_flags &VM_WRITE)
    */
    /*if(!check_addr_is_legal(to)){
        return 0;
    }
    if(!check_addr_is_readable(to)){
        return 0;
    }*/
    if(!prepare_user_range(to,size,1)){
        return size;
    }
    memcpy(to,from,size);
    return 0;
}

