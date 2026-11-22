#include "types.h"
#include "string.h"
#include "error.h"
#include "printk.h"
#include "mem_layout.h"
#include "device_tree.h"
#include "arch64_timer.h"
#include "xos_sd.h"
#include "xos_sdhci_pci.h"

/* QEMU virt root-bus SDHCI, low ECAM, 32-bit BAR0, polling single-block PIO.
 * No PCI bridges, DMA or firmware-assigned resource layouts are supported. */
#define SDHCI_BLOCK_SIZE    0x04
#define SDHCI_BLOCK_COUNT   0x06
#define SDHCI_ARGUMENT      0x08
#define SDHCI_TRANSFER      0x0c
#define SDHCI_COMMAND       0x0e
#define SDHCI_RESPONSE      0x10
#define SDHCI_BUFFER        0x20
#define SDHCI_STATE         0x24
#define SDHCI_HOST_CONTROL  0x28
#define SDHCI_POWER         0x29
#define SDHCI_CLOCK         0x2c
#define SDHCI_TIMEOUT       0x2e
#define SDHCI_RESET         0x2f
#define SDHCI_STATUS        0x30
#define SDHCI_STATUS_ENABLE 0x34
#define SDHCI_SIGNAL_ENABLE 0x38
#define SDHCI_CAPS          0x40
#define SDHCI_VERSION       0xfe
#define STATE_PRESENT      (1U << 16)
#define STATE_WRITE_ENABLED (1U << 19)
#define IRQ_ERROR          0xffff8000U
#define POLLS              100000U
#define QEMU_SDHCI_ID       0x00071b36U

typedef struct sdhci_pci {
    xos_sd_host_t host;
    xos_sd_card_t card;
    volatile uint8 *regs;
    volatile uint8 *config;
    uint32 base_clock;
    uint32 old_bar;
    uint16 old_command;
    int failed;
} sdhci_pci_t;

static sdhci_pci_t controllers[XOS_SD_MAX_CARDS];
static uint32 controller_count;
static int initialized;
static int init_result;

static uint8 rd8(volatile uint8 *base, uint32 reg)
{
    return *(volatile uint8 *)(base + reg);
}

static uint16 rd16(volatile uint8 *base, uint32 reg)
{
    return *(volatile uint16 *)(base + reg);
}

static uint32 rd32(volatile uint8 *base, uint32 reg)
{
    return *(volatile uint32 *)(base + reg);
}

static void wr8(volatile uint8 *base, uint32 reg, uint8 value)
{
    *(volatile uint8 *)(base + reg) = value;
}

static void wr16(volatile uint8 *base, uint32 reg, uint16 value)
{
    *(volatile uint16 *)(base + reg) = value;
}

static void wr32(volatile uint8 *base, uint32 reg, uint32 value)
{
    *(volatile uint32 *)(base + reg) = value;
}

static void sdhci_delay(xos_sd_host_t *host, uint32 us)
{
    uint64 start, ticks;

    (void)host;
    ticks = arch64_timer_us_to_ticks(us);
    if (!ticks) {
        ticks = 1;
    }
    start = arch64_timer_get_counter();
    while (arch64_timer_get_counter() - start < ticks) {
        asm volatile("yield" ::: "memory");
    }
}

static int sdhci_reset(sdhci_pci_t *dev, uint8 mask)
{
    uint32 i;

    wr8(dev->regs, SDHCI_RESET, mask);
    for (i = 0; i < POLLS; i++) {
        if (!(rd8(dev->regs, SDHCI_RESET) & mask)) {
            return 0;
        }
        sdhci_delay(&dev->host, 10);
    }
    return -EIO;
}

static int sdhci_clock(xos_sd_host_t *host, uint32 hz)
{
    sdhci_pci_t *dev = host->private_data;
    uint32 divisor = 1;
    uint32 i;
    uint16 value;

    if (!hz) {
        return -EINVAL;
    }
    /* SDHCI v2 uses power-of-two divisors up to 256. */
    while (divisor < 256 && dev->base_clock / divisor > hz) {
        divisor *= 2;
    }
    if (dev->base_clock / divisor > hz) {
        return -EOPNOTSUPP;
    }
    value = ((divisor / 2) << 8) | 1U;
    wr16(dev->regs, SDHCI_CLOCK, 0);
    wr16(dev->regs, SDHCI_CLOCK, value);
    for (i = 0; i < POLLS; i++) {
        if (rd16(dev->regs, SDHCI_CLOCK) & 2U) {
            wr16(dev->regs, SDHCI_CLOCK, value | 4U);
            return 0;
        }
        sdhci_delay(host, 10);
    }
    return -EIO;
}

static int sdhci_wait(sdhci_pci_t *dev, uint32 mask)
{
    uint32 i;

    for (i = 0; i < POLLS; i++) {
        uint32 status = rd32(dev->regs, SDHCI_STATUS);

        if (!(rd32(dev->regs, SDHCI_STATE) & STATE_PRESENT)) {
            return -ENODEV;
        }
        if (status & IRQ_ERROR) {
            return -EIO;
        }
        if (status & mask) {
            return 0;
        }
        sdhci_delay(&dev->host, 10);
    }
    return -EIO;
}

static int sdhci_request(xos_sd_host_t *host, xos_sd_command_t *cmd)
{
    sdhci_pci_t *dev = host->private_data;
    uint32 i, inhibit = 1U;
    uint16 flags = 0;
    int ret;

    if (dev->failed) {
        return -EIO;
    }
    if (cmd->data && cmd->data_length != XOS_SD_SECTOR_SIZE) {
        return -EINVAL;
    }
    switch (cmd->response_type) {
    case XOS_SD_RSP_NONE: break;
    case XOS_SD_RSP_R2: flags = 1U | 8U; break;
    case XOS_SD_RSP_R3: flags = 2U; break;
    case XOS_SD_RSP_R1B: flags = 3U | 8U | 16U; break;
    case XOS_SD_RSP_R1:
    case XOS_SD_RSP_R6:
    case XOS_SD_RSP_R7: flags = 2U | 8U | 16U; break;
    default: return -EINVAL;
    }
    if (cmd->data || cmd->response_type == XOS_SD_RSP_R1B) {
        inhibit |= 2U;
    }
    for (i = 0; i < POLLS; i++) {
        if (!(rd32(dev->regs, SDHCI_STATE) & STATE_PRESENT)) {
            return -ENODEV;
        }
        if (!(rd32(dev->regs, SDHCI_STATE) & inhibit)) {
            break;
        }
        sdhci_delay(host, 10);
    }
    if (i == POLLS) {
        ret = -EIO;
        goto fail;
    }
    wr32(dev->regs, SDHCI_STATUS, 0xffffffffU);
    if (cmd->data) {
        flags |= 32U;
        wr16(dev->regs, SDHCI_BLOCK_SIZE, XOS_SD_SECTOR_SIZE);
        wr16(dev->regs, SDHCI_BLOCK_COUNT, 1);
    }
    wr16(dev->regs, SDHCI_TRANSFER,
         cmd->data ? (2U | (cmd->data_write ? 0 : 16U)) : 0);
    wr32(dev->regs, SDHCI_ARGUMENT, cmd->argument);
    wr16(dev->regs, SDHCI_COMMAND, (cmd->opcode << 8) | flags);
    ret = sdhci_wait(dev, 1U);
    if (ret < 0) {
        goto fail;
    }
    wr32(dev->regs, SDHCI_STATUS, 1U);
    if (cmd->response_type == XOS_SD_RSP_R2) {
        /* SDHCI removes CRC/end bits and shifts the 136-bit wire response. */
        for (i = 0; i < 4; i++) {
            cmd->response[i] = rd32(dev->regs, SDHCI_RESPONSE + (3 - i) * 4) << 8;
            if (i < 3) {
                cmd->response[i] |= rd32(dev->regs,
                        SDHCI_RESPONSE + (2 - i) * 4) >> 24;
            }
        }
    } else {
        cmd->response[0] = rd32(dev->regs, SDHCI_RESPONSE);
    }
    if (cmd->data) {
        uint32 ready = cmd->data_write ? 16U : 32U;

        ret = sdhci_wait(dev, ready);
        if (ret < 0) {
            goto fail;
        }
        wr32(dev->regs, SDHCI_STATUS, ready);
        for (i = 0; i < XOS_SD_SECTOR_SIZE; i += 4) {
            uint32 value;

            if (cmd->data_write) {
                memcpy(&value, (uint8 *)cmd->data + i, sizeof(value));
                wr32(dev->regs, SDHCI_BUFFER, value);
            } else {
                value = rd32(dev->regs, SDHCI_BUFFER);
                memcpy((uint8 *)cmd->data + i, &value, sizeof(value));
            }
        }
    }
    if (cmd->data || cmd->response_type == XOS_SD_RSP_R1B) {
        ret = sdhci_wait(dev, 2U);
        if (ret < 0) {
            goto fail;
        }
        wr32(dev->regs, SDHCI_STATUS, 2U);
    }
    return 0;

fail:
    printk(PT_ERROR, "sdhci: CMD%u failed status=%x state=%x ret=%d\n",
           cmd->opcode, rd32(dev->regs, SDHCI_STATUS),
           rd32(dev->regs, SDHCI_STATE), ret);
    if (sdhci_reset(dev, 6U) < 0) {
        dev->failed = 1;
    }
    wr32(dev->regs, SDHCI_STATUS, 0xffffffffU);
    return ret;
}

static const xos_sd_host_ops_t sdhci_ops = {
    .request = sdhci_request,
    .set_clock = sdhci_clock,
    .delay_us = sdhci_delay,
};

static void pci_release(sdhci_pci_t *dev)
{
    wr16(dev->config, 4, dev->old_command & ~2U);
    wr32(dev->config, 0x10, dev->old_bar);
    wr16(dev->config, 4, dev->old_command);
    memset(dev, 0, sizeof(*dev));
}

static int pci_attach(volatile uint8 *config, uint64 bus_base,
                      uint64 cpu_base, uint64 size, uint64 *next)
{
    sdhci_pci_t *dev;
    uint32 mask, length, caps;
    uint64 address, cpu_address;
    int ret;

    if (controller_count >= XOS_SD_MAX_CARDS) {
        return -ENOSPC;
    }
    dev = &controllers[controller_count];
    dev->config = config;
    dev->old_command = rd16(config, 4);
    dev->old_bar = rd32(config, 0x10);
    if (dev->old_bar & 15U) {
        memset(dev, 0, sizeof(*dev));
        return -EOPNOTSUPP; /* Only non-prefetchable 32-bit memory BAR0. */
    }
    wr16(config, 4, dev->old_command & ~2U);
    wr32(config, 0x10, 0xffffffffU);
    mask = rd32(config, 0x10) & ~15U;
    wr32(config, 0x10, dev->old_bar);
    length = ~mask + 1U;
    if (!mask || length < 0x100 || (length & (length - 1U))) {
        ret = -EOPNOTSUPP;
        goto fail;
    }
    address = (*next + length - 1U) & ~((uint64)length - 1U);
    if (address < bus_base || address - bus_base > size ||
        length > size - (address - bus_base)) {
        ret = -ENOSPC;
        goto fail;
    }
    cpu_address = cpu_base + (address - bus_base);
    wr32(config, 0x10, (uint32)address);
    /* Disable INTx and bus mastering; requests use PIO and polling. */
    wr16(config, 4, (dev->old_command & ~4U) | 2U | (1U << 10));
    if ((rd32(config, 0x10) & ~15U) != address) {
        ret = -EIO;
        goto fail;
    }
    dev->regs = IO_P2V(cpu_address);
    dev->host.ops = &sdhci_ops;
    dev->host.private_data = dev;
    ret = sdhci_reset(dev, 1U);
    if (ret < 0) {
        goto fail;
    }
    if (!(rd32(dev->regs, SDHCI_STATE) & STATE_PRESENT)) {
        ret = -ENODEV;
        goto fail;
    }
    caps = rd32(dev->regs, SDHCI_CAPS);
    dev->base_clock = ((caps >> 8) & 0xffU) * 1000000U;
    if (!(caps & (1U << 24)) || !dev->base_clock ||
        (rd16(dev->regs, SDHCI_VERSION) & 0xffU) > 3U) {
        ret = -EOPNOTSUPP;
        goto fail;
    }
    dev->host.read_only = !(rd32(dev->regs, SDHCI_STATE) & STATE_WRITE_ENABLED);
    wr8(dev->regs, SDHCI_HOST_CONTROL, 0); /* 1-bit, default-speed, PIO. */
    wr8(dev->regs, SDHCI_POWER, 0x0f); /* 3.3 V, power on. */
    wr8(dev->regs, SDHCI_TIMEOUT, 0x0e);
    wr32(dev->regs, SDHCI_SIGNAL_ENABLE, 0);
    wr32(dev->regs, SDHCI_STATUS_ENABLE, 0xffffffffU);
    ret = sdhci_clock(&dev->host, 400000U);
    if (ret < 0) {
        goto fail;
    }
    sdhci_delay(&dev->host, 1000); /* Power-up clocks before CMD0. */
    ret = xos_sd_attach_next(&dev->card, &dev->host);
    if (ret < 0) {
        goto fail;
    }
    *next = address + length;
    controller_count++;
    printk(PT_RUN, "sdhci-pci: %s BAR0=%lx sectors=%lu readonly=%d\n",
           dev->card.disk.block_device.name, cpu_address,
           dev->card.sector_count, dev->host.read_only);
    return 0;

fail:
    if (dev->regs) {
        wr32(dev->regs, SDHCI_SIGNAL_ENABLE, 0);
        wr16(dev->regs, SDHCI_CLOCK, 0);
        wr8(dev->regs, SDHCI_POWER, 0);
    }
    pci_release(dev);
    return ret;
}

static int pci_scan(const xos_dtb_node_t *node)
{
    volatile uint8 *ecam;
    uint64 bus_base = 0, cpu_base = 0, size = 0, next;
    uint32 i, function;
    int first_error = 0, found = 0, unsupported = 0;

    if (node->level != 1 || node->nr_regs != 1 ||
        node->address_cells != 3 || node->size_cells != 2 ||
        !node->has_bus_range || node->bus_start != 0 || node->bus_end > 255 ||
        node->regs[0].size < (1U << 20)) {
        return -EOPNOTSUPP;
    }
    /* Stay within the existing Device-nGnRnE mapping; never dereference
     * the default high ECAM at 0x4010000000. */
    if (node->regs[0].start < 0x08000000U ||
        node->regs[0].start > 0x3ff00000U) {
        printk(PT_DEBUG, "sdhci-pci: low ECAM required (highmem-ecam=off)\n");
        return 0;
    }
    if (node->nr_range_cells % 7 != 0) {
        return -EINVAL;
    }
    for (i = 0; i + 7 <= node->nr_range_cells; i += 7) {
        const uint32 *r = &node->ranges[i];

        if (r[0] == 0x02000000U && !r[1] && !r[3] && !r[5] &&
            r[6] && r[4] >= 0x08000000U && r[4] < 0x40000000U &&
            r[6] <= 0x40000000U - r[4] &&
            (uint64)r[4] + r[6] <= node->regs[0].start &&
            (uint64)r[2] + r[6] <= (1ULL << 32)) {
            bus_base = r[2];
            cpu_base = r[4];
            size = r[6];
            break;
        }
    }
    if (!size) {
        return -EOPNOTSUPP;
    }
    ecam = IO_P2V(node->regs[0].start);
    /* A minimal root-only allocator is safe only before other memory BARs
     * are enabled. Refuse firmware/bridge layouts instead of colliding. */
    for (function = 0; function < 256; function++) {
        volatile uint8 *cfg = ecam + (function << 12);
        uint32 id = rd32(cfg, 0);
        uint32 class_code;

        if ((id & 0xffffU) == 0xffffU) {
            continue;
        }
        class_code = rd32(cfg, 8) >> 8;
        if (id == QEMU_SDHCI_ID) {
            found = 1;
        }
        if ((class_code >> 8) != 0x0600 &&
            ((rd16(cfg, 4) & 2U) || (rd8(cfg, 0x0e) & 0x7fU))) {
            unsupported = 1;
        }
    }
    if (!found) {
        return 0;
    }
    if (unsupported) {
        return -EOPNOTSUPP;
    }
    next = bus_base;
    for (function = 0; function < 256; function++) {
        volatile uint8 *cfg = ecam + (function << 12);
        int ret;

        if (rd32(cfg, 0) != QEMU_SDHCI_ID ||
            rd32(cfg, 8) >> 8 != 0x080501U) {
            continue;
        }
        ret = pci_attach(cfg, bus_base, cpu_base, size, &next);
        if (ret < 0 && ret != -ENODEV && !first_error) {
            first_error = ret;
        }
    }
    return first_error;
}

int xos_sdhci_pci_init(void)
{
    uint32 index;
    const xos_dtb_node_t *node;

    if (initialized) {
        return init_result;
    }
    initialized = 1;
    for (index = 0; (node = xos_dtb_get_node(index)) != NULL; index++) {
        int ret;

        if (!node->enabled ||
            !xos_dtb_node_is_compatible(node, "pci-host-ecam-generic")) {
            continue;
        }
        ret = pci_scan(node);
        if (ret < 0) {
            printk(PT_ERROR, "sdhci-pci: %s probe failed (%d)\n", node->path, ret);
            if (!init_result) {
                init_result = ret;
            }
        }
    }
    return init_result;
}
