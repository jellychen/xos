board := virt
platform := arm-common
machine_name := aarch64
triple := aarch64-none-elf
cpu := -mcpu=cortex-a53 -mgeneral-regs-only
# virt reserves the first MiB of RAM for its generated device tree.
base := 0x40200000
GIC ?= 3
# Boot RAM allowance per logical CPU, including its stack.
cpu_state_bytes := 4352
ARM64_CPU ?= cortex-a53
emulator = qemu-system-aarch64 -machine virt,gic-version=$(GIC) -cpu $(ARM64_CPU)
# Reserve the 2 MiB block immediately after the permitted kernel image range.
system_base := 0x40400000
system_capacity := $(if $(filter python,$(enabled)),0x600000,0x200000)
defines := -DMINIOS_HAS_POSIX -DMINIOS_SYSTEM_BASE=$(system_base)
defines += -DMINIOS_SYSTEM_CAPACITY=$(system_capacity) -DMINIOS_CPU_STATE_BYTES=$(cpu_state_bytes)
