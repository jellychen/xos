board := virt
user_machine := 40
platform := arm-common
triple := armv7a-none-eabi
cpu := -mcpu=cortex-a15 -mfloat-abi=soft -marm
# virt reserves the first MiB of RAM for its generated device tree.
base := 0x40200000
emulator := qemu-system-arm -machine virt,gic-version=2 -cpu cortex-a15
