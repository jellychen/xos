board := pc
user_machine := 3
platform := pc-common
machine_name := i686
triple := i686-none-elf
cpu := -march=i686 -mno-mmx -mno-sse -mno-sse2 -msoft-float -mno-80387
base := 0x00100000
emulator := qemu-system-i386 -machine pc -cpu qemu32,+pae,+nx
