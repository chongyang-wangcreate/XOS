#ifndef XOS_SOC_H
#define XOS_SOC_H

#include "types.h"

typedef struct xos_soc_info {
    const char *name;
    const char *compatible;
    const char *model;
    const char *psci_method;
    uint32 cpu_count;
    int valid;
} xos_soc_info_t;

int xos_soc_init(void);
const xos_soc_info_t *xos_soc_get_info(void);

#endif
