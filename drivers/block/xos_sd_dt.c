#include "types.h"
#include "string.h"
#include "error.h"
#include "printk.h"
#include "xos_sd.h"

typedef struct xos_sd_slot {
    xos_sd_host_t host;
    xos_sd_card_t card;
    const xos_sd_host_driver_t *driver;
    const xos_dtb_node_t *node;
} xos_sd_slot_t;

static const xos_sd_host_driver_t *host_drivers[XOS_SD_MAX_HOST_DRIVERS];
static xos_sd_slot_t slots[XOS_SD_MAX_CARDS];
static uint32 driver_count;
static uint32 card_count;
static int initialized;
static int init_result;

int xos_sd_register_host_driver(const xos_sd_host_driver_t *driver)
{
    uint32 i;

    if (!driver || !driver->compatible || !driver->compatible[0] ||
        !driver->probe) {
        return -EINVAL;
    }
    if (initialized) {
        return -EBUSY;
    }
    for (i = 0; i < driver_count; i++) {
        if (strcmp(host_drivers[i]->compatible, driver->compatible) == 0) {
            return -EEXIST;
        }
    }
    if (driver_count == XOS_SD_MAX_HOST_DRIVERS) {
        return -ENOSPC;
    }
    host_drivers[driver_count++] = driver;
    return 0;
}

int xos_sd_init(void)
{
    const xos_dtb_node_t *node;
    uint32 index;
    int first_error = 0;

    if (initialized) {
        return init_result;
    }
    if (driver_count == 0) {
        return 0;
    }
    initialized = 1;
    for (index = 0; (node = xos_dtb_get_node(index)) != NULL; index++) {
        const xos_sd_host_driver_t *driver = NULL;
        xos_sd_slot_t *slot;
        uint32 i;
        int ret;

        if (!node->enabled || !node->nr_regs) {
            continue;
        }
        for (i = 0; i < driver_count; i++) {
            if (xos_dtb_node_is_compatible(node, host_drivers[i]->compatible)) {
                driver = host_drivers[i];
                break;
            }
        }
        if (!driver) {
            continue;
        }
        if (card_count == XOS_SD_MAX_CARDS) {
            if (!first_error) {
                first_error = -ENOSPC;
            }
            break;
        }
        slot = &slots[card_count];
        memset(slot, 0, sizeof(*slot));
        ret = driver->probe(node, &slot->host);
        if (ret > 0) {
            ret = -EINVAL;
        }
        if (ret == 0 && (!slot->host.ops || !slot->host.ops->request)) {
            ret = -EINVAL;
        }
        if (ret == 0) {
            ret = xos_sd_attach_next(&slot->card, &slot->host);
        }
        if (ret == -ENODEV) {
            if (driver->remove) {
                driver->remove(node, &slot->host);
            }
            memset(slot, 0, sizeof(*slot));
            continue;
        }
        if (ret < 0) {
            printk(PT_WARRING, "sd: %s probe failed (%d)\n", node->path, ret);
            /* Probe may have acquired resources before returning an error. */
            if (driver->remove) {
                driver->remove(node, &slot->host);
            }
            memset(slot, 0, sizeof(*slot));
            if (!first_error) {
                first_error = ret;
            }
            continue;
        }
        slot->driver = driver;
        slot->node = node;
        card_count++;
    }
    init_result = first_error;
    return init_result;
}
