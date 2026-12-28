board := pc
user_machine := 62
platform := pc-common
machine_name := x86_64
triple := x86_64-none-elf
cpu := -march=x86-64 -mno-red-zone -mno-mmx -mno-sse -mno-sse2 -msoft-float -mno-80387
base := 0x00100000
emulator := qemu-system-x86_64 -machine pc -cpu qemu64
