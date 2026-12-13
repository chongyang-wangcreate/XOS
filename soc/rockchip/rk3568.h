#ifndef XOS_SOC_RK3568_H
#define XOS_SOC_RK3568_H

#define SOC_NAME "rk3568"
#define SOC_COMPATIBLE "rockchip,rk3568"
#define SOC_IMAGE_OFFSET 0
/*
 * 平台默认 RAM 布局和启动基址；运行时 RAM 容量由设备树收集。
 * SOC_PHYS_MEM_SIZE 不再作为运行时分配器的容量上限。
 */
#define SOC_PHYS_MEM_BASE 0x40000000
#define SOC_PHYS_MEM_SIZE 0x40000000
#define SOC_EARLY_MAP_SIZE 0x20000000
#define SOC_DEVICE_START 0xfd000000
#define SOC_DEVICE_END 0xffffffff
#define SOC_UART_BASE 0xfe660000
#define SOC_UART_IRQ 150
#define SOC_UART_COMPATIBLE "snps,dw-apb-uart"
#define SOC_GIC_DIST_BASE 0xfd400000
#define SOC_GIC_REDIST_BASE 0xfd460000

#endif
