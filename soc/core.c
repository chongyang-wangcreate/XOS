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
#include "string.h"
#include "platform_config.h"
#include "device_tree.h"
#include "cpu_desc.h"
#include "printk.h"
#include "soc.h"

static xos_soc_info_t soc_info;

const xos_soc_info_t *xos_soc_get_info(void)
{
    return &soc_info;
}

int xos_soc_init(void)
{
    const xos_dtb_desc_t *dtb = xos_dtb_get_info();
    xos_dtb_node_t *psci = xos_get_node_by_compatible("arm,psci-1.0");
    uint32 index;
    int needs_psci = 0;
    int boot_found = 0;
    uint64 boot_mpidr = read_mpidr_el1();

    memset(&soc_info, 0, sizeof(soc_info));
    if(!dtb->valid || !xos_dtb_root_is_compatible(SOC_COMPATIBLE)){
        printk(PT_ERROR, "SoC device tree does not match %s\n", SOC_NAME);
        return -1;
    }
    if(!psci){
        psci = xos_get_node_by_compatible("arm,psci-0.2");
    }
    for(index = 0; index < dtb->cpu_count; index++){
        const xos_dtb_cpu_t *cpu = &dtb->cpus[index];
        if(!cpu->enable){
            continue;
        }
#ifdef CONFIG_SOC_RK3568
        if(strcmp(cpu->compatible, "arm,cortex-a55") != 0 ||
           (cpu->mpidr & ~0x300UL)){
            printk(PT_ERROR, "invalid RK3568 CPU description\n");
            return -1;
        }
#endif
        needs_psci |= strcmp(cpu->enable_method, "psci") == 0;
        boot_found |= cpu->mpidr == boot_mpidr;
        soc_info.cpu_count++;
    }
    if(!boot_found || !soc_info.cpu_count || soc_info.cpu_count > CPU_NR){
        printk(PT_ERROR, "unsupported enabled CPU count=%u\n", soc_info.cpu_count);
        return -1;
    }
    if(needs_psci && (!psci || !psci->enabled ||
       (strcmp(psci->method, "smc") != 0 && strcmp(psci->method, "hvc") != 0))){
        printk(PT_ERROR, "invalid PSCI device tree conduit\n");
        return -1;
    }
    soc_info.name = SOC_NAME;
    soc_info.compatible = SOC_COMPATIBLE;
    soc_info.model = dtb->model;
    soc_info.psci_method = needs_psci ? psci->method : "none";
    soc_info.valid = 1;
    printk(PT_WARRING, "[soc] %s cpus=%u psci=%s model=%s\n",
           soc_info.name, soc_info.cpu_count, soc_info.psci_method, soc_info.model);
    for(index = 0; index < dtb->cpu_count; index++){
        const xos_dtb_cpu_t *cpu = &dtb->cpus[index];
        if(cpu->enable){
            printk(PT_WARRING,
                   "[soc] CPU mpidr=0x%lx %s socket=%d cluster=%d core=%d thread=%d\n",
                   cpu->mpidr, cpu->compatible, cpu->socket_id, cpu->cluster_id,
                   cpu->core_id, cpu->thread_id);
        }
    }
    return 0;
}
