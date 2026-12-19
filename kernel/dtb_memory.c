#include "types.h"
#include "string.h"
#include "device_tree.h"
#include "memblock.h"

/*
 * FDT cell 按大端字节读取，避免将属性地址强转为未对齐的 64 位指针。
 * 调用者已限制 cell 数为 1 或 2，并验证整个 reg 属性的长度。
 */
static uint64 memory_cells(const uint8 *data, uint32 count)
{
    uint64 value = 0;
    uint32 index;
    for(index = 0; index < count * 4; index++){
        value = (value << 8) | data[index];
    }
    return value;
}

/*
 * 只接受根节点直属且启用的 memory 设备，地址按根节点 cell 宽度解释。
 * 直接遍历原始 reg，避免通用设备描述符的固定 regs 容量截掉后续 RAM bank。
 * 先检查溢出再与平台物理窗口相交，全部成功后提交，空洞始终保持未声明状态。
 */
int xos_dtb_collect_memory(uint64 base, uint64 size,
                           xos_memblock_regions_t *banks)
{
    const xos_dtb_desc_t *info = xos_dtb_get_info();
    xos_memblock_regions_t result = {0};
    uint64 limit;
    uint32 node_index;
    uint32 tuple_size;
    if(banks == NULL || info == NULL || !info->valid || !size ||
       size > ~0UL - base ||
       (info->address_cells != 1 && info->address_cells != 2) ||
       (info->size_cells != 1 && info->size_cells != 2)){
        return -1;
    }
    limit = base + size;
    tuple_size = (info->address_cells + info->size_cells) * 4;
    for(node_index = 0; node_index < XOS_DTB_MAX_NODES; node_index++){
        const xos_dtb_node_t *node = xos_dtb_get_node(node_index);
        const uint8 *reg;
        uint32 length;
        uint32 offset;
        if(node == NULL){
            break;
        }
        if(!node->enabled || node->level != 1 || strcmp(node->device_type, "memory")){
            continue;
        }
        reg = xos_dtb_get_property(node, "reg", &length);
        if(reg == NULL || !length || length % tuple_size){
            return -1;
        }
        for(offset = 0; offset < length; offset += tuple_size){
            uint64 start = memory_cells(reg + offset, info->address_cells);
            uint64 bytes = memory_cells(reg + offset + info->address_cells * 4,
                                       info->size_cells);
            uint64 end;
            if(!bytes || bytes > ~0UL - start){
                return -1;
            }
            end = start + bytes;
            if(start < base){
                start = base;
            }
            if(end > limit){
                end = limit;
            }
            if(start < end && xos_memblock_regions_add(&result, start, end - start) < 0){
                return -1;
            }
        }
    }
    if(!result.count){
        return -1;
    }
    *banks = result;
    return 0;
}
