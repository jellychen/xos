board := malta
user_machine := 8
platform := mips-common
triple := mips-none-elf
cpu := -march=mips32r2 -mabi=32 -mno-abicalls -G0 -msoft-float
base := 0x80100000
emulator := qemu-system-mips -machine malta -cpu 24Kf
