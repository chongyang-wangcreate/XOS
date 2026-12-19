#include <stdio.h>
#include <string.h>
#include "device_tree.h"

static xos_dtb_desc_t info;
static xos_dtb_node_t nodes[32];
static uint32 node_count;
static int failures;

xos_dtb_desc_t *xos_dtb_get_info(void)
{
    return &info;
}

xos_dtb_node_t *xos_dtb_get_node(uint32 index)
{
    return index < node_count ? &nodes[index] : NULL;
}

xos_dtb_node_t *xos_dtb_get_node_by_path(const char *path)
{
    uint32 index;
    for(index = 0; index < node_count; index++){
        if(strcmp(path, nodes[index].path) == 0){
            return &nodes[index];
        }
    }
    return NULL;
}

static void check(int passed, const char *name)
{
    printf("%s %s\n", passed ? "PASS" : "FAIL", name);
    failures += !passed;
}

static int add_node(const char *name, const char *path, int parent, int level)
{
    int index = node_count++;
    xos_dtb_node_t *node = &nodes[index];
    snprintf(node->name, sizeof(node->name), "%s", name);
    snprintf(node->path, sizeof(node->path), "%s", path);
    node->parent_index = parent;
    node->level = level;
    node->enabled = 1;
    return index;
}

static void rk3568_fixture(void)
{
    int index;
    memset(&info, 0, sizeof(info));
    memset(nodes, 0, sizeof(nodes));
    node_count = 0;
    add_node("cpus", "/cpus", -1, 1);
    add_node("cpu-map", "/cpus/cpu-map", 0, 2);
    add_node("cluster0", "/cpus/cpu-map/cluster0", 1, 3);
    for(index = 0; index < 4; index++){
        char name[32];
        char path[128];
        int core;
        int cpu;
        snprintf(name, sizeof(name), "core%d", index);
        snprintf(path, sizeof(path), "/cpus/cpu-map/cluster0/core%d", index);
        core = add_node(name, path, 2, 4);
        nodes[core].cpu_phandle = index + 1;
        snprintf(name, sizeof(name), "cpu@%x", index * 0x100);
        snprintf(path, sizeof(path), "/cpus/%s", name);
        cpu = add_node(name, path, 0, 2);
        nodes[cpu].phandle = index + 1;
        nodes[cpu].nr_regs = 1;
        nodes[cpu].regs[0].start = index * 0x100;
        snprintf(nodes[cpu].device_type, sizeof(nodes[cpu].device_type), "cpu");
        snprintf(nodes[cpu].compatible, sizeof(nodes[cpu].compatible), "arm,cortex-a55");
        nodes[cpu].compatible_len = strlen(nodes[cpu].compatible) + 1;
        snprintf(nodes[cpu].enable_method, sizeof(nodes[cpu].enable_method), "psci");
        nodes[cpu].clock_hz = 1800000000UL;
        nodes[cpu].capacity = 1024;
    }
}

int main(void)
{
    int index;
    int socket;
    int cluster;
    int thread;
    rk3568_fixture();
    check(xos_dtb_collect_cpus() == 0 && info.cpu_count == 4 &&
          info.cpus[3].mpidr == 0x300 && info.cpus[3].core_id == 3 &&
          info.cpus[3].cluster_id == 0 && info.cpus[3].has_topology,
          "RK3568 sparse MPIDRs and four-core map");
    check(info.cpus[0].clock_hz == 1800000000UL && info.cpus[0].capacity == 1024 &&
          strcmp(info.cpus[0].compatible, "arm,cortex-a55") == 0,
          "CPU identity, clock and capacity metadata");
    nodes[10].enabled = 0;
    check(xos_dtb_collect_cpus() == 0 && !info.cpus[3].enable,
          "disabled CPU retained but not enabled");
    rk3568_fixture();
    nodes[6].regs[0].start = 0;
    check(xos_dtb_collect_cpus() < 0, "duplicate MPIDR rejected");
    rk3568_fixture();
    nodes[3].cpu_phandle = 99;
    check(xos_dtb_collect_cpus() < 0, "dangling CPU phandle rejected");
    rk3568_fixture();
    nodes[5].cpu_phandle = 1;
    check(xos_dtb_collect_cpus() < 0, "duplicate CPU map reference rejected");
    rk3568_fixture();
    nodes[4].regs[0].start = 1UL << 24;
    check(xos_dtb_collect_cpus() < 0, "reserved MPIDR bits rejected");
    rk3568_fixture();
    nodes[6].phandle = nodes[4].phandle;
    check(xos_dtb_collect_cpus() < 0, "duplicate CPU phandle rejected");
    rk3568_fixture();
    nodes[3].cpu_phandle = 0;
    check(xos_dtb_collect_cpus() < 0, "empty core node rejected");
    rk3568_fixture();
    socket = add_node("socket0", "/cpus/cpu-map/socket0", 1, 3);
    nodes[2].parent_index = socket;
    cluster = add_node("cluster1", "/cpus/cpu-map/socket0/cluster0/cluster1", 2, 5);
    for(index = 3; index < 11; index += 2){
        nodes[index].parent_index = cluster;
    }
    nodes[3].cpu_phandle = 0;
    thread = add_node("thread0", "/cpus/cpu-map/socket0/cluster0/cluster1/core0/thread0", 3, 7);
    nodes[thread].cpu_phandle = 1;
    check(xos_dtb_collect_cpus() == 0 && info.cpus[0].socket_id == 0 &&
          info.cpus[0].cluster_id == 1 && info.cpus[0].thread_id == 0,
          "socket, nested cluster and thread topology");
    return failures ? 1 : 0;
}
