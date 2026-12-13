#ifndef XOS_SOC_QEMU_VIRT_H
#define XOS_SOC_QEMU_VIRT_H

#define SOC_NAME "qemu-virt"
#define SOC_COMPATIBLE "linux,dummy-virt"
#define SOC_IMAGE_OFFSET 0x0
/*
 * 平台默认 RAM 布局和启动基址；运行时 RAM 容量由设备树收集�? * SOC_PHYS_MEM_SIZE 不再作为运行时分配器的容量上限�? */
#define SOC_PHYS_MEM_BASE 0x40000000
#define SOC_PHYS_MEM_SIZE 0x40000000
#define SOC_EARLY_MAP_SIZE 0x20000000
#define SOC_DEVICE_START 0x08000000
#define SOC_DEVICE_END 0x3fffffff
#define SOC_UART_BASE 0x09000000
#define SOC_UART_IRQ 33
#define SOC_UART_COMPATIBLE "arm,pl011"
#define SOC_GIC_DIST_BASE 0x08000000
#define SOC_GIC_REDIST_BASE 0x080a0000

#endif
