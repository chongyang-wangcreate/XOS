/********************************************************
    development timer:2026.4
    author :wangchongyang
    email:rockywang599@gmail.com

    Copyright (c) 2026-2028 wangchongyang

    This program is free software; you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation; either version 2 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.
    

    Working day and night, after a year and a half, 
    the operating system has finally been released.

    My personal abilities are limited and time is limited. 
    I am aware that there are many problems with the current system 
    and look forward to the participation of talented individuals.

********************************************************/
#include "types.h"
#include "list.h"
#include "string.h"
#include "bit_map.h"
#include "spinlock.h"
#include "xos_mutex.h"
#include "fs.h"
#include "mount.h"
#include "xos_cache.h"
#include "mem_layout.h"
#include "mmu.h"
#include "setup_map.h"
#include "xos_page.h"
#include "error.h"
#include "printk.h"
#include "tick_timer.h"
#include "task.h"
#include "schedule.h"
#include "xos_pid.h"
#include "arch_irq.h"
#include "process.h"
#include "xos_file.h"
#include "uio.h"

#define XOS_PAGE_TABLE_ENTRIES 512

static int process_entry_is_table(uint64 entry)
{
    return ((entry & (PT_ENTRY_TABLE | PT_ENTRY_VALID)) ==
            (PT_ENTRY_TABLE | PT_ENTRY_VALID));
}

static void process_release_files(struct task_struct *task)
{
    int fd;

    for(fd = 0; fd < MAX_FILE_NR; fd++){
        struct file *filp = task->files_set.file_set[fd];

        if(filp == NULL){
            continue;
        }
        task->files_set.file_set[fd] = NULL;
        xos_file_put(filp);
    }
    memset(task->files_set.fd_set, 0, sizeof(task->files_set.fd_set));
    memset(task->files_set.close_on_exec, 0, sizeof(task->files_set.close_on_exec));
}

static void process_release_page_tables(pgd_t *task_pgd)
{
    int pgd_idx;

    if(task_pgd == NULL){
        return;
    }

    for(pgd_idx = 0; pgd_idx < XOS_PAGE_TABLE_ENTRIES; pgd_idx++){
        pgd_t pgd_entry = task_pgd[pgd_idx];
        pmd_t *pmd_base;
        int pmd_idx;

        if(!process_entry_is_table(pgd_entry)){
            continue;
        }
        pmd_base = (pmd_t *)P2V(pgd_entry & PG_4k_ADDR_MASK);
        for(pmd_idx = 0; pmd_idx < XOS_PAGE_TABLE_ENTRIES; pmd_idx++){
            pmd_t pmd_entry = pmd_base[pmd_idx];
            pte_t *pte_base;
            int pte_idx;

            if(!process_entry_is_table(pmd_entry)){
                continue;
            }
            pte_base = (pte_t *)P2V(pmd_entry & PG_4k_ADDR_MASK);
            for(pte_idx = 0; pte_idx < XOS_PAGE_TABLE_ENTRIES; pte_idx++){
                pte_t pte = pte_base[pte_idx];

                if(pte & PT_ENTRY_VALID){
                    xos_page_put(pte & PG_4k_ADDR_MASK);
                    pte_base[pte_idx] = 0;
                }
            }
            pmd_base[pmd_idx] = 0;
            xos_free_page(pte_base);
        }
        task_pgd[pgd_idx] = 0;
        xos_free_page(pmd_base);
    }
}

void process_release_address_space(struct task_struct *task)
{
    pgd_t *task_pgd;
    struct mm_struct *mm;
    struct vm_area_struct *vma;

    if(task == NULL){
        return;
    }

    if(task->resource_flags & TASK_RESOURCE_PGD){
        task_pgd = task->task_pgd;
        task->task_pgd = NULL;
        task->resource_flags &= ~TASK_RESOURCE_PGD;
        process_release_page_tables(task_pgd);
        xos_free_page(task_pgd);
    }

    mm = task->mm;
    if(mm == NULL){
        return;
    }

    vma = mm->mmap;
    while(vma != NULL){
        struct vm_area_struct *next = vma->vm_next;

        xos_kfree(vma);
        vma = next;
    }
    mm->mmap = NULL;

    if(task->resource_flags & TASK_RESOURCE_MM){
        task->mm = NULL;
        task->resource_flags &= ~TASK_RESOURCE_MM;
        xos_kfree(mm);
    }
}

static void process_reap_zombie(struct task_struct *task)
{
    void *kstack;

    if(task == NULL){
        return;
    }

    task_unregister(task);
    process_release_files(task);
    process_release_address_space(task);
    free_pid(task->pid);
    task->pid = 0;

    if(task->resource_flags & TASK_RESOURCE_KSTACK){
        kstack = task->kstack;
        task->kstack = NULL;
        task->resource_flags &= ~TASK_RESOURCE_KSTACK;
        xos_free_page(kstack);
    }
    if(task->resource_flags & TASK_RESOURCE_TASK){
        task->resource_flags &= ~TASK_RESOURCE_TASK;
        xos_free_page(task);
    }
}

void do_sys_exit(int status)
{
    struct task_struct *task = current_task;

    if(task == NULL){
        while(1){
            asm volatile("wfi" ::: "memory");
        }
    }

    process_release_files(task);
    set_pwd(&task->fs_context, NULL, NULL);
    set_root(&task->fs_context, NULL, NULL);
    arch_local_irq_disable();
    task->exit_code = status;
    task->state = TSTATE_ZOMBIE;
    task->need_switch = 0;
    del_from_cpu_runqueue(task->cpuid, task);
    schedule();
    /*Normally, it wouldn’t run to this point*/
    while(1){
        schedule();
        asm volatile("wfi" ::: "memory");
    }
}

static int process_waitpid(int pid, int *status, int options, int user_status)
{
    struct task_struct *parent = current_task;

    if(parent == NULL || pid == 0 || pid < -1 ||
       (options & ~XOS_WNOHANG) != 0){
        return -EINVAL;
    }

    while(1){
        struct task_struct *child;
        int has_child = 0;
        int child_pid;
        int child_status;

        child = task_find_waitable_child(parent, pid, &has_child,
                                          !(options & XOS_WNOHANG));
        if(child != NULL){
            child_pid = child->pid;
            child_status = child->exit_code;
            if(status != NULL){
                if(user_status && copy_to_user(status, &child_status, sizeof(child_status))){
                    task_release_zombie(child);
                    return -EFAULT;
                }
                if(!user_status){
                    *status = child_status;
                }
            }
            process_reap_zombie(child);
            return child_pid;
        }
        if(!has_child){
            return -ECHILD;
        }
        if(options & XOS_WNOHANG){
            return 0;
        }
    }
}

int do_sys_waitpid(int pid, int *status, int options)
{
    return process_waitpid(pid, status, options, 1);
}

int xos_waitpid(int pid, int *status, int options)
{
    return process_waitpid(pid, status, options, 0);
}
