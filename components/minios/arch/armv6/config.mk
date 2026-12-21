board := versatile
user_machine := 40
platform := arm-common
triple := armv6-none-eabi
cpu := -mcpu=arm1136j-s -mfloat-abi=soft
defines := -DMINIOS_ARM_VERSATILE
# The standard image reserves the first MiB for the supervisor section.
ifneq ($(filter %K %k,$(MEMORY)),)
ifeq ($(shell printf '%s\n' "$(MEMORY)" | awk '/^[0-9]+[kK]$$/ && $$0 + 0 < 1024 { print "small" }'),small)
RAM_PROFILE ?= adaptive
ifneq ($(RAM_PROFILE),adaptive)
$(error ARMv6 below 1 MiB requires RAM_PROFILE=adaptive)
endif
endif
endif
ifeq ($(RAM_PROFILE),adaptive)
base := 0x00001000
defines += -DMINIOS_COMPACT_ARM
MEMORY ?= 192K
# Supply the board's contiguous bank at 0x100 in the boot memory tag format.
ram_bytes := $(shell printf '%s\n' "$(MEMORY)" | awk '/^[0-9]+[kKmM]$$/ { n=$$0 * (tolower($$0) ~ /k$$/ ? 1024 : 1048576); if (n >= 196608 && n <= 268435456 && n % 4096 == 0) printf "%.0f",n }')
ifeq ($(ram_bytes),)
$(error Adaptive ARMv6 MEMORY must be page-aligned, from 192K through 256M)
endif
ram_tags := -device loader,addr=0x100,data=0x5441000200000004,data-len=8
ram_tags += -device loader,addr=0x108,data=$(ram_bytes),data-len=8
else
base := 0x00010000
endif
emulator := qemu-system-arm -machine versatilepb -cpu arm1136
emulator += -audiodev none,id=audio -global pl041.audiodev=audio
