board := pc
platform := pc-common
triple := i686-none-elf
cpu := -march=i686 -mno-mmx -mno-sse -mno-sse2 -msoft-float
base := 0x00100000
emulator := qemu-system-i386 -machine pc -cpu pentium3
