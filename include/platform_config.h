#ifndef XOS_PLATFORM_CONFIG_H
#define XOS_PLATFORM_CONFIG_H

#ifdef CONFIG_SOC_RK3568
#include "soc/rockchip/rk3568.h"
#else
#include "soc/qemu/virt.h"
#endif

#define SOC_KERNEL_LOAD (SOC_PHYS_MEM_BASE + SOC_IMAGE_OFFSET)
#define SOC_EARLY_MAP_END (SOC_PHYS_MEM_BASE + SOC_EARLY_MAP_SIZE)

#if SOC_EARLY_MAP_SIZE <= 0 || SOC_EARLY_MAP_SIZE > SOC_PHYS_MEM_SIZE
#error "Early mapping must fit in the physical memory window"
#endif
#if (SOC_PHYS_MEM_BASE & 0x1fffff) || (SOC_EARLY_MAP_SIZE & 0x1fffff)
#error "Early mapping requires 2 MiB aligned physical memory"
#endif
#if (SOC_PHYS_MEM_BASE >> 30) != ((SOC_EARLY_MAP_END - 1) >> 30)
#error "Early mapping must fit in a single L1 entry"
#endif
#if SOC_KERNEL_LOAD < SOC_PHYS_MEM_BASE || SOC_KERNEL_LOAD >= SOC_EARLY_MAP_END
#error "Kernel load address must lie in the early mapping window"
#endif

#endif
