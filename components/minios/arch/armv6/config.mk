board := versatile
user_machine := 40
platform := arm-common
triple := armv6-none-eabi
cpu := -mcpu=arm1136j-s -mfloat-abi=soft
defines := -DMINIOS_ARM_VERSATILE
base := 0x00010000
emulator := qemu-system-arm -machine versatilepb -cpu arm1136
emulator += -audiodev none,id=audio -global pl041.audiodev=audio
