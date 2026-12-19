#include "types.h"
#include "mem_layout.h"
#include "device_tree.h"

static uint32 reserved_be32(const void *address)
{
    const uint8 *bytes = address;
    return ((uint32)bytes[0] << 24) | ((uint32)bytes[1] << 16) |
           ((uint32)bytes[2] << 8) | bytes[3];
}

static uint64 reserved_be64(const void *address)
{
    const uint8 *bytes = address;
    return ((uint64)reserved_be32(bytes) << 32) | reserved_be32(bytes + 4);
}

static int reserved_node_path(const char *path)
{
    const char *prefix = "/reserved-memory/";
    while(*prefix){
        if(*path++ != *prefix++){
            return 0;
        }
    }
    if(!*path){
        return 0;
    }
    while(*path){
        if(*path++ == '/'){
            return 0;
        }
    }
    return 1;
}

static int visit_reserved(xos_dtb_reserved_fn visit, void *context,
                          uint64 base, uint64 size)
{
    if(size > (~0UL - base)){
        return -1;
    }
    if(!size){
        return 0;
    }
    return visit(base, size, context);
}

/*
 * 统一枚举 DTB 自身、头部保留表以及 reserved-memory 的静态直属子节点。
 * 回调只接收物理地址；任一格式错误或回调失败都必须阻止启动分配器继续使用结果。
 */
int xos_dtb_for_each_reserved(xos_dtb_reserved_fn visit, void *context)
{
    xos_dtb_desc_t *info = xos_dtb_get_info();
    const fdt_header_t *header;
    uint32 offset;
    uint32 node_index;
    int terminated = 0;

    if(visit == NULL || info == NULL || !info->valid ||
       info->total_size < sizeof(fdt_header_t)){
        return -1;
    }
    header = LINEAR_P2V(info->load_phys);
    if(reserved_be32(&header->magic) != FDT_MAGIC ||
       reserved_be32(&header->totalsize) != info->total_size){
        return -1;
    }
    offset = reserved_be32(&header->off_mem_rsvmap);
    if((offset & 7U) || offset < sizeof(fdt_header_t) ||
       offset > info->total_size){
        return -1;
    }
    if(visit_reserved(visit, context, info->load_phys, info->total_size) < 0){
        return -1;
    }
    while(info->total_size - offset >= 16){
        const uint8 *entry = (const uint8 *)header + offset;
        uint64 base = reserved_be64(entry);
        uint64 size = reserved_be64(entry + 8);
        if(!base && !size){
            terminated = 1;
            break;
        }
        if(visit_reserved(visit, context, base, size) < 0){
            return -1;
        }
        offset += 16;
    }
    if(!terminated){
        return -1;
    }
    for(node_index = 0; node_index < XOS_DTB_MAX_NODES; node_index++){
        xos_dtb_node_t *node = xos_dtb_get_node(node_index);
        uint32 reg_index;
        if(node == NULL){
            break;
        }
        if(!node->enabled || !reserved_node_path(node->path)){
            continue;
        }
        if(!node->nr_regs || node->nr_regs > XOS_DTB_MAX_REGS){
            return -1;
        }
        for(reg_index = 0; reg_index < node->nr_regs; reg_index++){
            if(visit_reserved(visit, context, node->regs[reg_index].start,
                              node->regs[reg_index].size) < 0){
                return -1;
            }
        }
    }
    return 0;
}

typedef struct usable_limit{
    uint64 start;
    uint64 end;
}usable_limit_t;

static int limit_reserved_region(uint64 base, uint64 size, void *context)
{
    usable_limit_t *limit = context;
    if(base >= limit->end || base + size <= limit->start){
        return 0;
    }
    if(base <= limit->start){
        return -1;
    }
    limit->end = base;
    return 0;
}

/*
 * 保留旧的单连续区间接口；只有完整枚举成功后才提交新的结束地址。
 * 新的 memblock 初始化使用区间扣除接口，不再在首个保留区处丢弃后续内存记录。
 */
int xos_dtb_limit_usable(uint64 start, uint64 *end)
{
    usable_limit_t limit;
    if(end == NULL || start >= *end){
        return -1;
    }
    limit.start = start;
    limit.end = *end;
    if(xos_dtb_for_each_reserved(limit_reserved_region, &limit) < 0){
        return -1;
    }
    *end = limit.end;
    return 0;
}
