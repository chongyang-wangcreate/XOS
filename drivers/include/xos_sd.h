#ifndef __XOS_SD_H__
#define __XOS_SD_H__

#include "types.h"
#include "xos_disk.h"
#include "device_tree.h"

#define XOS_SD_SECTOR_SIZE 512U
#define XOS_SD_MAX_HOST_DRIVERS 4U
#define XOS_SD_MAX_CARDS 4U

enum xos_sd_response {
    XOS_SD_RSP_NONE,
    XOS_SD_RSP_R1,
    XOS_SD_RSP_R1B,
    XOS_SD_RSP_R2,
    XOS_SD_RSP_R3,
    XOS_SD_RSP_R6,
    XOS_SD_RSP_R7,
};

typedef struct xos_sd_command {
    uint32 opcode;
    uint32 argument;
    enum xos_sd_response response_type;
    /* R2 is normalized to 128 bits: [0] holds bits 127:96, [3] bits 31:0.
     * Short responses use [0], excluding the framing and CRC bits. */
    uint32 response[4];
    void *data;
    uint32 data_length;
    int data_write;
} xos_sd_command_t;

struct xos_sd_host;
typedef struct xos_sd_host_ops {
    /* Synchronous and bounded, including data and R1B busy. The controller
     * owns PIO/DMA setup, cache coherency and any bounce-buffer requirements. */
    int (*request)(struct xos_sd_host *host, xos_sd_command_t *command);
    /* Optional; without it the host stays at its initial <=400 kHz clock. */
    int (*set_clock)(struct xos_sd_host *host, uint32 hz);
    /* Required for bounded card initialization/programming polls. */
    void (*delay_us)(struct xos_sd_host *host, uint32 us);
} xos_sd_host_ops_t;

typedef struct xos_sd_host {
    const xos_sd_host_ops_t *ops;
    void *private_data;
    int read_only;
} xos_sd_host_t;

typedef struct xos_sd_card {
    xos_disk_dev_t disk;
    xos_sd_host_t *host;
    uint64 sector_count;
    uint16 rca;
    int read_only;
    int present;
} xos_sd_card_t;

/* Caller provides a zero-initialized card and owns host/card storage and the
 * controller lifetime. Host must be powered at a compatible OCR voltage,
 * reset and able to issue native 1-bit SD commands before attaching (including
 * the power-up clocks). SDHC/SDXC only; no SPI, SDSC or hotplug support yet.
 * request must return -ENODEV for an empty slot/card removal. */
int xos_sd_attach(xos_sd_card_t *card, xos_sd_host_t *host,
                  const char *name, devno_t devno);
int xos_sd_detach(xos_sd_card_t *card);
/* DT and PCI hosts share disk names/device numbers; boot-time use only. */
int xos_sd_attach_next(xos_sd_card_t *card, xos_sd_host_t *host);

typedef struct xos_sd_host_driver {
    const char *compatible;
    /* Return 0 only after power/clock/reset setup; return a negative error
     * otherwise. The driver descriptor must outlive xos_sd_init(). */
    int (*probe)(const xos_dtb_node_t *node, xos_sd_host_t *host);
    /* Called after any attempted probe, including partial probe failures. */
    void (*remove)(const xos_dtb_node_t *node, xos_sd_host_t *host);
} xos_sd_host_driver_t;

/* Register controller drivers before xos_sd_init(); only a successful
 * controller probe and card identification publish a block device. */
int xos_sd_register_host_driver(const xos_sd_host_driver_t *driver);
int xos_sd_init(void);

#endif
