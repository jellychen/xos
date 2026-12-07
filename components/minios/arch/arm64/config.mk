board := virt
platform := arm-common
triple := aarch64-none-elf
cpu := -mcpu=cortex-a53 -mgeneral-regs-only
# virt reserves the first MiB of RAM for its generated device tree.
base := 0x40200000
emulator := qemu-system-aarch64 -machine virt,gic-version=2 -cpu cortex-a53
defines := -DMINIOS_HAS_POSIX
