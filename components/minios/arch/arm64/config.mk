board := virt
platform := arm-common
triple := aarch64-none-elf
cpu := -mcpu=cortex-a53 -mgeneral-regs-only
# virt reserves the first MiB of RAM for its generated device tree.
base := 0x40200000
emulator := qemu-system-aarch64 -machine virt,gic-version=2 -cpu cortex-a53
# Reserve the 2 MiB block immediately after the permitted kernel image range.
system_base := 0x40400000
system_capacity := 0x200000
defines := -DMINIOS_HAS_POSIX -DMINIOS_SYSTEM_BASE=$(system_base)
defines += -DMINIOS_SYSTEM_CAPACITY=$(system_capacity)
