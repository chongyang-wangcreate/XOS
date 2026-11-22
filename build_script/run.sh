#!/bin/bash
set -e

echo "Received argument: $1"

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
SMP_CPUS="${SMP_CPUS:-4}"
DTB_FILE="/tmp/xos_qemu_${SMP_CPUS}cpu.dtb"
MACHINE="virt,gic-version=3"
SD_ARGS=()

if [ -n "${SD_IMAGE:-}" ]; then
    if [ ! -f "$SD_IMAGE" ]; then
        echo "SD_IMAGE must name an existing SDHC/SDXC image: $SD_IMAGE" >&2
        exit 1
    fi
    SD_IMAGE="$(realpath "$SD_IMAGE")"
    MACHINE+=",highmem-ecam=off"
    SD_ARGS=(-device sdhci-pci,id=sdhci0
        -drive "if=none,id=sd0,format=raw,file=$SD_IMAGE"
        -device sd-card,drive=sd0)
fi

build_dtb() {
    qemu-system-aarch64 \
        -machine "$MACHINE,dumpdtb=$DTB_FILE" \
        -smp "$SMP_CPUS" -cpu cortex-a57 -m 1024 -nographic "${SD_ARGS[@]}"
}

case "$SMP_CPUS" in
    1|2|4) ;;
    *)
        echo "SMP_CPUS must be 1, 2, or 4."
        exit 1
        ;;
esac

build_dtb

if [ "$1" == "run" ]; then
    echo "Running QEMU in normal mode"
    clear || true
    cd "$ROOT_DIR"
    qemu-system-aarch64 -machine "$MACHINE" \
    -smp "$SMP_CPUS" -cpu cortex-a57 -m 1024 -nographic \
    -dtb "$DTB_FILE" \
    -device loader,file="$DTB_FILE",addr=0x58000000,force-raw=on \
    -kernel kernel.elf "${SD_ARGS[@]}"

elif [ "$1" == "run_debug" ]; then
    echo "Running QEMU in debug mode"
    clear || true
    cd "$ROOT_DIR"
    qemu-system-aarch64 -machine "$MACHINE" \
    -smp "$SMP_CPUS" -cpu cortex-a57 -m 1024 -nographic \
    -d exec,cpu,guest_errors,in_asm -D qemu.log \
    -dtb "$DTB_FILE" \
    -device loader,file="$DTB_FILE",addr=0x58000000,force-raw=on \
    -kernel kernel.elf "${SD_ARGS[@]}"

elif [ "$1" == "symbol" ]; then
    echo "Setting up GDB symbols"
    symbol kernel.elf
    set arch aarch64
    target remote tcp::1234

elif [ "$1" == "debug" ]; then
    echo "Running QEMU for GDB"
    clear || true
    cd "$ROOT_DIR"
    qemu-system-aarch64 -machine "$MACHINE" \
    -smp "$SMP_CPUS" -cpu cortex-a57 -m 1024 -nographic \
    -dtb "$DTB_FILE" \
    -device loader,file="$DTB_FILE",addr=0x58000000,force-raw=on \
    -kernel kernel.elf "${SD_ARGS[@]}" -s -S

else
    echo "Invalid argument. Use 'run', 'run_debug', or 'symbol'."
fi
