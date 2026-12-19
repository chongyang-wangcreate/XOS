#include <stdint.h>
#include <stdio.h>

typedef unsigned long uint64;
#include "mem_layout.h"

static int failures;

static void check(int passed, const char *name)
{
    printf("%s %s: %s\n", passed ? "PASS" : "FAIL", SOC_NAME, name);
    failures += !passed;
}

int main(void)
{
    unsigned long addresses[] = {
        PHYS_MEM_START, PHYS_MEM_START + 0x12345UL, PHYS_MEM_END
    };
    unsigned long index;

    check(LINEAR_P2V_UL(PHYS_MEM_START) == LINEAR_MAP_VIRT_START,
          "RAM start maps above the linear offset");
    check(LINEAR_MAP_VIRT_START != VA_LINEAR_BASE,
          "physical base is not discarded");
    check(LINEAR_P2V_UL(LINEAR_PHYS_LIMIT - 1) == LINEAR_MAP_VIRT_END - 1,
          "linear capacity uses an exclusive virtual bound");
    check(LINEAR_MAP_VIRT_START >= VA_LINEAR_BASE &&
          LINEAR_MAP_VIRT_END <= VA_LINEAR_END,
          "managed memory fits in the linear region");
    for(index = 0; index < sizeof(addresses) / sizeof(addresses[0]); index++){
        check(V2P(P2V(addresses[index])) == addresses[index],
              "linear physical/virtual round trip");
    }
    check(KERNEL_IMAGE_V2P(KERNEL_IMAGE_P2V(SOC_KERNEL_LOAD)) == SOC_KERNEL_LOAD,
          "kernel image physical/virtual round trip");
    check(LINEAR_PHYS_LIMIT == 0x4000000000UL &&
          LINEAR_PHYS_LIMIT > PHYS_MEM_END + 1,
          "runtime linear capacity exceeds default platform RAM size");
    check(V2P(P2V(0x100001000UL)) == 0x100001000UL &&
          LINEAR_P2V_UL(0x100001000UL) < LINEAR_MAP_VIRT_END,
          "physical addresses above 4 GiB preserve their high bits");
    check(LINEAR_P2V_UL(LINEAR_PHYS_LIMIT) == VA_KERNEL_IMAGE_BASE,
          "exclusive physical limit prevents collision with image alias");
    check((unsigned long)KERNEL_IMAGE_P2V(SOC_KERNEL_LOAD) !=
          LINEAR_P2V_UL(SOC_KERNEL_LOAD), "image and linear aliases differ");
    check(IO_P2V_UL(SOC_UART_BASE) - IO_VA_OFFSET == SOC_UART_BASE,
          "MMIO offset preserves physical address");
    check(KERNEL_LOAD_START == PHYS_MEM_START + SOC_IMAGE_OFFSET,
          "kernel load follows platform physical base");
#ifdef CONFIG_SOC_RK3568
    check(SOC_KERNEL_LOAD == 0x40000000UL, "RK3568 load address remains unchanged");
#else
    check(SOC_KERNEL_LOAD == 0x40200000UL, "QEMU load address remains unchanged");
#endif
    return failures != 0;
}
