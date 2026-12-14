#include "types.h"
#include "string.h"
#include "device_tree.h"

#define CPU_MPIDR_MASK 0xff00ffffffUL

static int topology_id(const char *name, const char *prefix)
{
    int value = 0;
    int length = strlen(prefix);

    if(strncmp(name, prefix, length) != 0 || !name[length]){
        return -1;
    }
    name += length;
    while(*name){
        if(*name < '0' || *name > '9' || value > 100000){
            return -1;
        }
        value = value * 10 + *name++ - '0';
    }
    return value;
}

static xos_dtb_node_t *parent_node(const xos_dtb_node_t *node)
{
    return node && node->parent_index >= 0 ?
           xos_dtb_get_node(node->parent_index) : NULL;
}

static int cluster_index(const xos_dtb_node_t *cluster,
                         const xos_dtb_node_t *map)
{
    uint32 index;
    int count = 0;
    xos_dtb_node_t *node;

    for(index = 0; (node = xos_dtb_get_node(index)); index++){
        if(node == cluster){
            return count;
        }
        if(topology_id(node->name, "cluster") >= 0 &&
           strncmp(node->path, map->path, strlen(map->path)) == 0){
            count++;
        }
    }
    return -1;
}

static int map_cpu(xos_dtb_desc_t *info, xos_dtb_node_t *leaf,
                   xos_dtb_node_t *map)
{
    xos_dtb_node_t *core = leaf;
    xos_dtb_node_t *cluster;
    xos_dtb_node_t *ancestor;
    xos_dtb_cpu_t *cpu = NULL;
    uint32 index;
    int thread_id = topology_id(leaf->name, "thread");
    int socket_id = 0;

    for(index = 0; index < info->cpu_count; index++){
        if(info->cpus[index].phandle == leaf->cpu_phandle){
            cpu = &info->cpus[index];
            break;
        }
    }
    if(!cpu || cpu->has_topology){
        return -1;
    }
    if(thread_id >= 0){
        core = parent_node(leaf);
    }
    if(!core || topology_id(core->name, "core") < 0){
        return -1;
    }
    cluster = parent_node(core);
    if(!cluster || topology_id(cluster->name, "cluster") < 0){
        return -1;
    }
    ancestor = parent_node(cluster);
    while(ancestor && topology_id(ancestor->name, "cluster") >= 0){
        ancestor = parent_node(ancestor);
    }
    if(ancestor && topology_id(ancestor->name, "socket") >= 0){
        socket_id = topology_id(ancestor->name, "socket");
        ancestor = parent_node(ancestor);
    }
    if(ancestor != map){
        return -1;
    }
    cpu->socket_id = socket_id;
    cpu->cluster_id = cluster_index(cluster, map);
    cpu->core_id = topology_id(core->name, "core");
    cpu->thread_id = thread_id < 0 ? 0 : thread_id;
    cpu->has_topology = 1;
    for(index = 0; index < info->cpu_count; index++){
        const xos_dtb_cpu_t *other = &info->cpus[index];
        if(other != cpu && other->has_topology &&
           other->cluster_id == cpu->cluster_id &&
           other->core_id == cpu->core_id && other->thread_id == cpu->thread_id){
            return -1;
        }
    }
    return 0;
}

static int validate_map_branch(xos_dtb_node_t *node, xos_dtb_node_t *map)
{
    xos_dtb_node_t *child;
    xos_dtb_node_t *parent = parent_node(node);
    uint32 index;
    int kind = 0;
    int children = 0;
    int child_kind;

    if(node == map || topology_id(node->name, "socket") >= 0){
        kind = 1;
        if(node != map && parent != map){
            return -1;
        }
    }else if(topology_id(node->name, "cluster") >= 0){
        kind = 2;
        if(parent != map && (!parent ||
           (topology_id(parent->name, "socket") < 0 &&
            topology_id(parent->name, "cluster") < 0))){
            return -1;
        }
    }else if(topology_id(node->name, "core") >= 0){
        kind = 3;
        if(!parent || topology_id(parent->name, "cluster") < 0){
            return -1;
        }
    }else if(topology_id(node->name, "thread") >= 0){
        kind = 4;
        if(!parent || topology_id(parent->name, "core") < 0){
            return -1;
        }
    }else{
        return -1;
    }
    for(index = 0; (child = xos_dtb_get_node(index)); index++){
        if(parent_node(child) != node){
            continue;
        }
        if(node->cpu_phandle || kind == 4){
            return -1;
        }
        if(kind == 3){
            child_kind = topology_id(child->name, "thread") >= 0 ? 4 : 0;
        }else if(kind == 2){
            child_kind = topology_id(child->name, "cluster") >= 0 ? 2 :
                         topology_id(child->name, "core") >= 0 ? 3 : 0;
        }else{
            child_kind = topology_id(child->name, "cluster") >= 0 ? 2 :
                         node == map && topology_id(child->name, "socket") >= 0 ? 1 : 0;
        }
        if(!child_kind || (children && children != child_kind)){
            return -1;
        }
        children = child_kind;
    }
    if(node->cpu_phandle){
        return kind >= 3 ? 0 : -1;
    }
    return children && kind != 4 ? 0 : -1;
}

int xos_dtb_collect_cpus(void)
{
    xos_dtb_desc_t *info = xos_dtb_get_info();
    xos_dtb_node_t *map = xos_dtb_get_node_by_path("/cpus/cpu-map");
    xos_dtb_node_t *node;
    uint32 index;
    uint32 other;

    info->cpu_count = 0;
    for(index = 0; (node = xos_dtb_get_node(index)); index++){
        xos_dtb_cpu_t *cpu;
        if(node->level != 2 || strncmp(node->path, "/cpus/cpu@", 10) != 0){
            continue;
        }
        if(strcmp(node->device_type, "cpu") != 0 || !node->compatible_len ||
           node->nr_regs != 1 || info->cpu_count == XOS_DTB_MAX_CPUS ||
           (node->regs[0].start & ~CPU_MPIDR_MASK)){
            return -1;
        }
        for(other = 0; other < info->cpu_count; other++){
            if(info->cpus[other].mpidr == node->regs[0].start ||
               (node->phandle && info->cpus[other].phandle == node->phandle)){
                return -1;
            }
        }
        cpu = &info->cpus[info->cpu_count++];
        memset(cpu, 0, sizeof(*cpu));
        cpu->enable = node->enabled;
        cpu->mpidr = node->regs[0].start;
        cpu->release_addr = node->cpu_release_addr;
        cpu->phandle = node->phandle;
        cpu->clock_hz = node->clock_hz;
        cpu->capacity = node->capacity;
        cpu->socket_id = -1;
        cpu->cluster_id = -1;
        cpu->core_id = -1;
        cpu->thread_id = -1;
        strncpy(cpu->compatible, node->compatible, sizeof(cpu->compatible) - 1);
        strncpy(cpu->enable_method, node->enable_method, sizeof(cpu->enable_method) - 1);
    }
    if(!map){
        return 0;
    }
    if(!map->enabled || validate_map_branch(map, map) < 0){
        return -1;
    }
    for(index = 0; (node = xos_dtb_get_node(index)); index++){
        if(strncmp(node->path, "/cpus/cpu-map/", 14) != 0){
            continue;
        }
        if(!node->enabled || validate_map_branch(node, map) < 0 ||
           (node->cpu_phandle && map_cpu(info, node, map) < 0)){
            return -1;
        }
    }
    for(index = 0; index < info->cpu_count; index++){
        if(info->cpus[index].enable && !info->cpus[index].has_topology){
            return -1;
        }
    }
    return 0;
}
