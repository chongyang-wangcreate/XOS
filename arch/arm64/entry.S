#include "platform_config.h"
#include "address_layout.h"

.equ PHYS_MEM_START,        SOC_PHYS_MEM_BASE
.equ BOOR_EARLY_MAP_END,    SOC_EARLY_MAP_END
.equ DEVICE_MEM_START,      SOC_DEVICE_START
.equ DEVICE_MEM_END,        SOC_DEVICE_END
.equ PAGESIZE,              4096
.equ CPU_BOOT_STACK_SIZE,   0x4000
.equ MPIDR_MASK    ,   0xff

/* 页表项标志位 */
.equ L1_SHIFT,               30
.equ L2_SHIFT,               21
.equ PT_INDEX_MASK,          0x1ff
.equ BLOCK_SIZE,             0x200000
.equ PTE_VALID,             0x0000000000000001
.equ PTE_TABLE,             0x0000000000000002
.equ PTE_AF,                0x0000000000000400
.equ PTE_UXN,               0x0040000000000000
.equ PTE_PXN,               0x0020000000000000
.equ PTE_INDX_DEVICE,       0x0000000000000000
.equ PTE_INDX_NORMAL,       0x0000000000000010


.equ PTE_KERNEL_FLAGS,      (PTE_AF | PTE_INDX_NORMAL | PTE_VALID)  /* 0x405 */
.equ PTE_DEVICE_FLAGS,      (PTE_AF | PTE_INDX_DEVICE | PTE_VALID)  /* 0x401 */
.equ PTE_LINEAR_FLAGS,      (PTE_KERNEL_FLAGS | PTE_UXN | PTE_PXN)
.equ PTE_TABLE_FLAGS,       (PTE_TABLE | PTE_VALID)                 /* 0x3 */


.equ TCR_T0SZ,              (64 - 39)           /* 25 */
.equ TCR_T1SZ,              ((64 - 39) << 16)   /* 25 << 16 = 0x01900000 */
.equ TCR_TG0_4KB,           (0 << 14)           /* 0 */
.equ TCR_TG1_4KB,           (2 << 30)           /* 0x80000000 */
.equ TCR_IPS,               (2 << 32)           /* 40位物理地址 */
.equ TCR_VALUE,             (TCR_T0SZ | TCR_T1SZ | TCR_TG0_4KB | TCR_TG1_4KB | TCR_IPS)

/* MAIR set */
.equ MAIR_DEVICE_nGnRnE,    0x00
.equ MAIR_NORMAL_NC,        0x44
.equ MAIR_VALUE,            ((MAIR_NORMAL_NC << 32) | MAIR_DEVICE_nGnRnE)
.equ CPACR_EL1_FPEN,        (3 << 20)

.macro enable_fp
    ldr x0, =CPACR_EL1_FPEN
    msr cpacr_el1,x0
    isb
.endm

.macro zero_range begin,end
    ldr x1, =\begin
    ldr x2, =\end
1:
    cmp x1, x2
    b.hs 2f
    str xzr,[x1],#8
    b 1b
2:
.endm

.macro map_l2_blocks table,phys_start,phys_end,virt_base,flags
    adrp x0,\table
    ldr x1,=\phys_start
    ldr x2,=\phys_end
    ldr x3,=\virt_base
    ldr x4,=\flags

    add x5,x1,x3
    add x6,x2,x3
    lsr x7,x5,#L2_SHIFT
    and x7,x7,#PT_INDEX_MASK
    lsr x8,x6,#L2_SHIFT
    and x8,x8,#PT_INDEX_MASK
    orr x9,x1,x4
1:
    str x9,[x0,x7,lsl #3]
    add x7,x7,#1
    add x9,x9,#BLOCK_SIZE
    cmp x7,x8
    b.ls 1b
.endm
.macro install_l1_table l1_table,l2_table,virt
    adrp x0,\l1_table
    ldr x1,=\virt
    lsr x2,x1,#L1_SHIFT
    and x2,x2, #PT_INDEX_MASK
    adrp x3,\l2_table
    ldr x4,=PTE_TABLE_FLAGS
    orr x3,x3,x4
    str x3,[x0,x2,lsl #3]
.endm

.macro install_boot_page_tables
    map_l2_blocks l2_user_pgt,PHYS_MEM_START,(BOOR_EARLY_MAP_END -1),0,PTE_KERNEL_FLAGS
    install_l1_table l1_user_pgt,l2_user_pgt,PHYS_MEM_START

    map_l2_blocks l2_kernel_pgt0,DEVICE_MEM_START,DEVICE_MEM_END,VA_IO_BASE,(PTE_DEVICE_FLAGS | PTE_UXN | PTE_PXN)
    map_l2_blocks l2_kernel_pgt1,PHYS_MEM_START,(BOOR_EARLY_MAP_END -1),VA_KERNEL_START,PTE_KERNEL_FLAGS
    map_l2_blocks l2_kernel_linear_pgt,PHYS_MEM_START,(BOOR_EARLY_MAP_END -1),VA_LINEAR_BASE,PTE_LINEAR_FLAGS

    install_l1_table l1_kernel_pgt,l2_kernel_pgt0,(VA_IO_BASE + DEVICE_MEM_START)
    install_l1_table l1_kernel_pgt,l2_kernel_pgt1,(VA_KERNEL_START + PHYS_MEM_START)
    install_l1_table l1_kernel_pgt,l2_kernel_linear_pgt,(VA_LINEAR_BASE + PHYS_MEM_START)
.endm

.macro set_mmu_regs
    adrp x0,l1_user_pgt
    msr ttbr0_el1,x0
    adrp x0,l1_kernel_pgt
    msr ttbr1_el1,x0

    ldr x0,=TCR_VALUE
    msr tcr_el1,x0
    ldr x0,=MAIR_VALUE
    msr mair_el1,x0 
.endm

.macro enable_mmu
    isb
    tlbi vmalle1
    dsb sy
    isb
    mrs x0,sctlr_el1
    orr x0,x0,#1
    msr sctlr_el1,x0
    isb
.endm

.macro enter_el1
    msr daifset, #0xf
    mrs x1, CurrentEL
    cmp x1, #0x8
    b.ne 2f
    mov x1, #(1 << 31)
    msr hcr_el2, x1
    mov x1, #3
    msr cnthctl_el2, x1
    msr cntvoff_el2, xzr
    mrs x1, icc_sre_el2
    orr x1, x1, #1
    orr x1, x1, #8
    msr icc_sre_el2, x1
    isb
    msr cptr_el2, xzr
    ldr x1, =0x30d00800
    msr sctlr_el1, x1
    mov x1, #0x3c5
    msr spsr_el2, x1
    adr x1, 1f
    msr elr_el2, x1
    eret
2:
    cmp x1, #0x4
    b.ne hang
1:
    msr spsel, #1
.endm

.section ".text.boot"

.global _start
_start:
    b kernel_entry
    .long 0
    .quad SOC_IMAGE_OFFSET
    .quad _image_size
    .quad 0xa
    .quad 0
    .quad 0
    .quad 0
    .long 0x644d5241
    .long 0

.global replace_boot_mapping
replace_boot_mapping:
    str xzr, [x0]
    dsb ishst
    tlbi vmalle1
    dsb ish
    isb
    str x1, [x0]
    dsb ishst
    isb
    ret

kernel_entry:
    mov x20, x0
    adr x1, _start
    ldr x2, =SOC_KERNEL_LOAD
    cmp x1, x2
    b.ne hang
    enter_el1

primary_start:
    enable_fp
    zero_range __bss_start_phys,__bss_end_phys
    zero_range __kernel_reserved_start_phys,kernel_end_phys
    zero_range _user_bss_lma,_user_bss_end_lma
    install_boot_page_tables
    set_mmu_regs
    enable_mmu
    
    ldr x1, =p_entry_virt
    br x1

secondary_boot_wait:
    wfe 
    b secondary_boot_wait


.global secondary_entry
secondary_entry:
    mov x20,x0
    enter_el1
    enable_fp
    set_mmu_regs
    enable_mmu

    ldr x1, =secondary_entry_virt
    br x1

.section ".text"
.global p_entry_virt
p_entry_virt:
    enable_fp
    ldr x2, =main_stack_top
    mov sp, x2
    mov x0, x20
    bl boot_main


.global secondary_entry_virt
secondary_entry_virt:
    enable_fp
    mrs x0, mpidr_el1
    ldr x4, =0xff00ffffff
    and x0, x0, x4
    ldr x4, =g_cpu_ready
    ldar w4, [x4]
    cbz w4, hang
    ldr x4, =g_cpu_possible_count
    ldr w4, [x4]
    ldr x3, =xos_cpu_boot_mpidrs
    mov x2, #0
1:
    cmp w2, w4
    b.hs hang
    ldr x5, [x3, x2, lsl #3]
    cmp x0, x5
    b.eq 2f
    add x2, x2, #1
    b 1b
2:
    mov x1, #CPU_BOOT_STACK_SIZE
    add x2, x2, #1
    mul x2, x2, x1
    ldr x3, =_percpu_boot_stack_start
    add x3, x3, x2
    mov sp, x3
    mrs x0, mpidr_el1
    bl  asm_secondary_entry
    b hang

.global set_virt_stack
set_virt_stack:
    mov x0, sp
    ldr x1, =VA_KERNEL_START
    add sp, x1, x0
    ret

.global hang
hang:
    wfe
    b hang
