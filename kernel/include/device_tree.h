#ifndef __XOS_DEVICE_TREE_H__
#define __XOS_DEVICE_TREE_H__

#include "types.h"

#define XOS_DTB_MAX_NODES  128
#define XOS_DTB_MAX_DEPTH  16
#define XOS_DTB_MAX_REGS   4
#define XOS_DTB_MAX_IRQS   8
#define XOS_DTB_IRQ_CELLS  4
#define XOS_DTB_MAX_CPUS   8
#define XOS_DTB_MAX_RANGE_CELLS 32

#define FDT_DEFAULT_ADDR_CELLS 2
#define FDT_DEFAULT_SIZE_CELLS 2
#define FDT_DEFAULT_IRQ_CELLS  3



#define FDT_MAGIC	0xd00dfeed	
#define FDT_TAGSIZE	sizeof(u32)

#define FDT_BEGIN_NODE	0x1	
#define FDT_END_NODE	0x2	
#define FDT_PROP	    0x3	
#define FDT_NOP		    0x4	
#define FDT_END		    0x9
typedef struct xos_dtb_reg{
    uint64 start;
    uint64 size;
}xos_dbt_reg_t;

typedef struct xos_dtb_irq{
    uint32 cells[XOS_DTB_IRQ_CELLS];
    uint32 nr_cells;
    uint32 irq;

}xos_dtb_irq_t;

typedef struct xos_dtb_cpu{
    uint64 mpidr;
    uint64 release_addr;
    uint64 clock_hz;
    uint32 phandle;
    uint32 capacity;
    int socket_id;
    int cluster_id;
    int core_id;
    int thread_id;
    int has_topology;
    char compatible[64];
    char enable_method[16];
    int  enable;

}xos_dtb_cpu_t;

typedef struct xos_dtb_desc{

    uint64 load_phys;
    uint32 total_size;
    uint32 version;
    uint32 last_comp_version;
    uint32 address_cells;
    uint32 size_cells;
    uint64 mem_start;
    uint64 mem_size;
    uint32 boot_cpuid_phys;
    uint32 cpu_count;
    xos_dtb_cpu_t cpus[XOS_DTB_MAX_CPUS];
    char compatible[256];
    uint32 compatible_len;
    char   model[64];
    char   bootrags[128];
    char   source[16];
    int    valid;
}xos_dtb_desc_t;

typedef struct xos_dtb_node{
    const uint32 *properties;
    const uint32 *properties_end;
    char name[64];
    char path[128];
    char compatible[128];
    uint32 compatible_len;
    char device_type[32];
    uint32 address_cells;
    uint32 size_cells;
    uint32 interrupts_cells;
    uint32 phandle;
    uint32 interrupt_parent;
    uint32 interrupt_controller;
    uint64 cpu_release_addr;
    uint64 clock_hz;
    uint32 capacity;
    uint32 cpu_phandle;
    int parent_index;
    char   enable_method[16];
    char   method[8];
    char interrupt_names[128];
    uint32 interrupt_names_len;
    xos_dbt_reg_t regs[XOS_DTB_MAX_REGS];
    uint32 nr_regs;
    xos_dtb_irq_t irqs[XOS_DTB_MAX_IRQS];
    uint32 nr_irqs;
    int    level;
    int    enabled;
    int    non_removable;
    /* Raw CPU-endian cells: interpretation belongs to the bus driver. */
    uint32 ranges[XOS_DTB_MAX_RANGE_CELLS];
    uint32 nr_range_cells;
    uint32 bus_start;
    uint32 bus_end;
    int has_bus_range;

}xos_dtb_node_t;

typedef struct fd_header{
    uint32 magic;
    uint32 totalsize;
    uint32 off_dt_struct;
    uint32 off_dt_string;
    uint32 off_mem_rsvmap;
    uint32 version;
    uint32 last_comp_version;
    uint32 boot_cpuid_phys;
    uint32 size_dt_string;
    uint32 size_dt_struct;

}fdt_header_t;

extern const xos_dtb_desc_t *xos_get_dtb_desc();

typedef struct xos_dtb_ctx{
    const fdt_header_t *fdt_header;
    const char *blob_end;
    const uint32 *cur;
    const uint32 *struct_end;
    int   level;
    int   node_type;
    int   node_stack[XOS_DTB_MAX_DEPTH];
    char   path_stack[XOS_DTB_MAX_DEPTH][128];
    int   addr_cells_stack[XOS_DTB_MAX_DEPTH];
    int   size_cells_stack[XOS_DTB_MAX_DEPTH];
    int   irq_cells_stack[XOS_DTB_MAX_DEPTH];
    int   irq_parent_stack[XOS_DTB_MAX_DEPTH];

}xos_dtb_ctx_t;

extern  xos_dtb_desc_t *xos_dtb_get_info();
extern void xos_dtb_set_boot_phys(uint64 phys);
extern int xos_dtb_init(void);
extern int xos_parse_dtb(void);
extern xos_dtb_node_t *xos_get_node_by_compatible(const char *compatible);
extern xos_dtb_node_t *xos_dtb_get_node(uint32 index);
extern xos_dtb_node_t *xos_get_node_by_compatible_index(
    const char *compatible, uint32 index);
extern xos_dtb_node_t *xos_get_node_by_phandle(uint32 phandle);
int xos_dtb_node_is_compatible(const xos_dtb_node_t *node,const char *compatible);
int xos_dtb_get_irq(const xos_dtb_node_t *node,uint32 index,uint32 *irq);
int xos_dtb_irq_index(const xos_dtb_node_t *node, const char *name);
uint64 xos_dtb_detect_phys(void);
int xos_dtb_limit_usable(uint64 start, uint64 *end);
typedef int (*xos_dtb_reserved_fn)(uint64 base, uint64 size, void *context);
int xos_dtb_for_each_reserved(xos_dtb_reserved_fn visit, void *context);
int xos_dtb_root_is_compatible(const char *compatible);
xos_dtb_node_t *xos_dtb_get_node_by_path(const char *path);
int xos_dtb_collect_cpus(void);
const void *xos_dtb_get_property(const xos_dtb_node_t *node,
                                const char *name, uint32 *length);
int xos_dtb_resolve_stdout(xos_dtb_node_t **node);
#endif
