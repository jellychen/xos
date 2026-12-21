board := riscv-virt
platform := riscv64
user_machine := 243
triple := riscv64-none-elf
# The native LP64 ABI currently saves integer registers only.
cpu := -march=rv64imac_zicsr_zifencei -mabi=lp64 -mcmodel=medany -mno-relax -msmall-data-limit=0
base := 0x80000000
emulator := qemu-system-riscv64 -machine virt -cpu rv64 -bios none
