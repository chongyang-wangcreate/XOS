PLATFORM ?= qemu-virt
OUT := output
QEMU ?= qemu-system-aarch64
DTC ?= dtc
SMP_CPUS ?= 4
QEMU_RAM_MB ?= 1024

.DEFAULT_GOAL := all
.DELETE_ON_ERROR:

CROSS_COMPILE ?= aarch64-linux-gnu-
CROSSCOMPILE ?= $(CROSS_COMPILE)
CC = $(CROSSCOMPILE)gcc
AS = $(CROSSCOMPILE)as
LD = $(CROSSCOMPILE)ld
OBJCOPY = $(CROSSCOMPILE)objcopy
OBJDUMP = $(CROSSCOMPILE)objdump

CFLAGS := \
    -march=armv8-a \
    -mtune=cortex-a57 \
    -mgeneral-regs-only \
    -ffreestanding \
    -fno-pic \
    -fno-builtin \
    -fno-strict-aliasing \
    -Wall \
    -Werror \
    -I. -g \
    -I./mm \
    -I./include \
    -I./include/fs \
    -I./kernel/include \
    -I./arch/arm64/include \
    -I./drivers/include \
    -I./lib \
    -I./fs/include \
    -I./usr/libc/include/ \
    -I./usr \
    -MMD -MP

LDFLAGS = -L. -L/mm -L./kernel/init -L./kernel -L./arch/arm64
ASFLAGS = -march=armv8-a -I. -Iinclude -MMD -MP
EXTRA_CFLAGS ?=
CFLAGS += $(EXTRA_CFLAGS)

LIBGCC = $(shell $(CC) -print-libgcc-file-name)

quiet-command = $(if $(V),$1,$(if $(2),@echo $2 && $1, @$1))

LINK_BIN = $(call quiet-command,$(LD) $(LDFLAGS) \
    -T $(1) -o $(2) $(3) $(LIBS) -b binary $(4), "  LINK     $(TARGET_DIR)$@")

$(OUT)/%.o: %.c Makefile
	@mkdir -p $(@D)
	$(call quiet-command,$(CC) $(CFLAGS) \
		-c -o $@ $<,"  CC       $(TARGET_DIR)$@")

$(OUT)/%.o: %.S Makefile
	@mkdir -p $(@D)
	$(call quiet-command,$(CC) $(ASFLAGS) \
		-c -o $@ $<,"  AS       $(TARGET_DIR)$@")

LIBS = $(LIBGCC)

ARM64_OBJS = \
    arch/arm64/arch64_timer.o\
    arch/arm64/arch64_irq.o\
    arch/arm64/entry.o\
    arch/arm64/arch64_mmu.o\
    arch/arm64/exce.o\
    arch/arm64/boot_mem.o\
    arch/arm64/psci.o\
    arch/arm64/gic-v3.o

LIB_OBJS = \
    lib/string.o \
    lib/uaccess.o

TOBJS = \
    init/init.o

DEV_OBJ = \
    drivers/serial/uart.o \
    drivers/base/device.o

DRIV_OBJ = \
    drivers/base/bus.o \
    drivers/base/driver.o \
    drivers/base/platform.o\
    drivers/console/console.o \
    drivers/block/xos_partition.o \
    drivers/block/xos_ramdisk.o \
    drivers/block/xos_sd.o \
    drivers/block/xos_sd_dt.o \
    drivers/block/xos_sdhci_pci.o \
    drivers/block/xos_block_io.o

MM_OBJ = \
    mm/setup_mm.o\
    mm/setup_map.o\
    mm/phy_mem.o\
    mm/xos_page.o\
    mm/xos_zone.o\
    mm/xos_cache.o \
    mm/zone_layout.o \
    mm/buddy.o

KERNEL_OBJ = \
    kernel/spinlock.o\
    kernel/main.o\
    kernel/bit_map.o\
    kernel/dup_printk.o\
    kernel/task.o\
    kernel/schedule.o\
    kernel/syscall/syscall.o\
    kernel/syscall/nano_sleep.o\
    kernel/syscall/fork.o\
    kernel/interrupt.o\
    kernel/cpu_desc.o\
    kernel/xos_pid.o\
    kernel/smp_test.o\
    kernel/process.o\
    kernel/process_test.o\
    kernel/tick_timer.o\
    kernel/xos_sleep.o\
    kernel/vector.o\
    kernel/xos_debug.o\
    kernel/switch_user.o\
    kernel/xos_vmm.o\
    kernel/load_user2.o\
    kernel/xos_mutex.o\
    kernel/workqueue.o\
    kernel/xos_sem.o \
    kernel/device_tree.o \
    soc/core.o \
    kernel/cpu_topology.o \
    kernel/memblock.o \
    kernel/memblock_region.o \
    kernel/dtb_memory.o \
    kernel/dtb_reserved.o

FS_OBJ = \
    fs/vfs/path/mount.o\
    fs/vfs/path/namei.o\
    fs/vfs/core/xdentry.o\
    fs/vfs/core/xnode.o\
    fs/vfs/core/xos_fs_types.o\
    fs/ramfs/xos_ramfs.o\
    fs/tmpfs/xos_tmpfs.o\
    fs/vfs/core/xos_vfs.o\
    fs/dev/xos_char_dev.o\
    fs/dev/xos_block_dev.o\
    fs/vfs/core/xos_file.o \
    fs/devfs/xos_devfs.o \
    fs/ext4/xos_ext4.o \
    fs/vfs/io/readdir.o\
    fs/vfs/io/stat.o\
    fs/vfs/syscalls/sys_mkdir.o\
    fs/vfs/syscalls/sys_mknod.o\
    fs/vfs/syscalls/sys_open.o\
    fs/vfs/syscalls/sys_rename.o\
    fs/vfs/syscalls/sys_unlink.o\
    fs/vfs/syscalls/sys_rmdir.o\
    fs/vfs/syscalls/sys_read.o\
    fs/vfs/syscalls/sys_write.o\
    fs/vfs/syscalls/sys_getcwd.o\
    fs/vfs/syscalls/sys_chdir.o \
    fs/vfs/syscalls/sys_exec.o

USER_OBJ = \
    usr/stdlib.o \
    usr/usys.o \
    usr/shell_init.o\
    usr/shell_cmd.o\
    usr/shell_basic.o\
    usr/shell.o\
    usr/libc/sleep.o\
    usr/libc/open.o\
    usr/libc/read.o\
    usr/libc/write.o\
    usr/libc/dup.o\
    usr/libc/mkdir.o\
    usr/libc/unlink.o\
    usr/libc/rmdir.o\
    usr/libc/rename.o\
    usr/libc/rmtree.o\
    usr/libc/fork.o\
    usr/libc/exec.o\
    usr/libc/process.o\
    usr/libc/readdir.o\
    usr/ls.o\
    usr/usr_printf.o

OBJS += $(MM_OBJ)
OBJS += $(LIB_OBJS)
OBJS += $(TOBJS)
OBJS += $(DEV_OBJ)
OBJS += $(KERNEL_OBJ)
OBJS += $(ARM64_OBJS)
OBJS += $(FS_OBJ)
OBJS += $(USER_OBJ)
OBJS += $(DRIV_OBJ)

KERN_OBJS = $(OBJS)
DEPS = $(addprefix $(OUT)/,$(OBJS:.o=.d))
-include $(DEPS)

all: kernel.elf

$(OUT)/kernel.lds: arch/arm64/kernel_lds.ld Makefile include/platform_config.h soc/qemu/virt.h soc/rockchip/rk3568.h
	@mkdir -p $(@D)
	printf 'XOS_KERNEL_LOAD = SOC_KERNEL_LOAD;\n' | $(CC) $(CPPFLAGS) -E -P -x c -I. -Iinclude -include platform_config.h - -o $@.config
	cat $@.config > $@
	sed 's|output/|$(OUT)/|g' $< >> $@

kernel.elf: $(addprefix $(OUT)/,$(KERN_OBJS)) $(OUT)/kernel.lds
	$(call LINK_BIN, $(OUT)/kernel.lds, kernel.elf, \
		$(addprefix $(OUT)/,$(KERN_OBJS)), \
	    )
	$(OBJDUMP) -S kernel.elf > kernel.asm
	$(OBJDUMP) -t kernel.elf | sed '1,/SYMBOL TABLE/d; s/ .* / /; /^$$/d' > kernel.sym

$(OUT)/qemu.dtb: qemu.dts
	@mkdir -p $(@D)
	$(DTC) -I dts -O dtb -o $@ $<

run: kernel.elf $(OUT)/qemu.dtb
	$(QEMU) -machine virt,gic-version=3 \
		-smp $(SMP_CPUS) -cpu cortex-a57 -m $(QEMU_RAM_MB) -nographic \
		-dtb $(OUT)/qemu.dtb \
		-device loader,file=$(OUT)/qemu.dtb,addr=0x58000000,force-raw=on \
		-kernel kernel.elf

debug: kernel.elf $(OUT)/qemu.dtb
	$(QEMU) -machine virt,gic-version=3 \
		-smp $(SMP_CPUS) -cpu cortex-a57 -m $(QEMU_RAM_MB) -nographic \
		-dtb $(OUT)/qemu.dtb \
		-device loader,file=$(OUT)/qemu.dtb,addr=0x58000000,force-raw=on \
		-kernel kernel.elf -s -S

clean:
	rm -rf $(OUT)
	rm -f kernel.elf kernel.asm kernel.sym

.PHONY: all run debug clean
