# Freestanding builds are independent of the host targets in the repository.
.DEFAULT_GOAL := all

CLANGXX ?= clang++
LD_LLD ?= ld.lld
LLVM_OBJCOPY ?= llvm-objcopy
BUILD ?= build
UDP_PORT ?= 17000
TCP_PORT ?= 17002
DISK ?= $(BUILD)/minios-data.raw
ARCH ?= arm64

arches := armv6 armv7 armv7-thumb arm64 x86 x64 mips mipsel
ifeq ($(filter $(ARCH),$(arches)),)
$(error Unsupported ARCH "$(ARCH)". Choose one of $(arches))
endif

include arch/$(ARCH)/config.mk
MEMORY ?= 8M
config_files := $(MAKEFILE_LIST)

out := $(BUILD)/$(ARCH)
objects := $(patsubst %.cc,$(out)/%.o,$(wildcard kernel/*.cc))
objects += $(out)/arch/$(ARCH)/boot.o
kernel := $(out)/minios.elf
common_flags := --target=$(triple) -I"$(CURDIR)" $(cpu) $(defines) -DMINIOS_ARCH_NAME=\"$(ARCH)\"
cxx_flags := -std=c++20 -O2 -g -Wall -Wextra -Werror -ffreestanding -fno-exceptions \
    -fno-rtti -fno-stack-protector -fno-pic -fno-pie -fno-unwind-tables \
    -fno-asynchronous-unwind-tables -ffunction-sections -fdata-sections $(cxx_cpu)
link_defines := -DMINIOS_LINK_BASE=$(base)
ifneq ($(filter $(board),virt versatile),)
objects += $(out)/arch/$(platform)/platform.o $(out)/drivers/pl011.o
boot := -device loader,file=$(kernel),cpu-num=0
serial := -serial stdio
else
objects += $(out)/arch/$(platform)/platform.o $(out)/drivers/uart16550.o
boot := -kernel $(kernel)
serial := -serial stdio
endif
ifeq ($(board),malta)
serial := -serial null -serial null -serial stdio
endif
ifeq ($(board),pc)
link_defines += -DMINIOS_MULTIBOOT
image := $(out)/minios.bin
boot := -kernel $(image)
else
image := $(kernel)
endif

ifeq ($(ARCH),arm64)
objects += $(patsubst %.cc,$(out)/%.o,$(wildcard process/*.cc arch/arm64/*.cc net/*.cc fs/*.cc) drivers/virtio-net.cc drivers/virtio-block.cc)
objects += $(out)/arch/arm64/user-entry.o $(out)/process/image.o
user_common := $(out)/user/posix.o $(out)/arch/arm64/runtime.o
user_programs := sh echo cat wc ls env pwd mkdir mv
user_images := $(addprefix $(out)/user/,$(addsuffix .elf,$(user_programs)))
user_check := $(out)/user/check.elf
user_check_objects := $(out)/user/check.o $(out)/user/tcp-check.o
user_objects := $(addprefix $(out)/user/programs/,$(addsuffix .o,$(user_programs)))
user_objects += $(user_common) $(user_check_objects) $(out)/user/crt.o
endif

.PHONY: all matrix run run-command run-net run-net-command run-disk run-disk-command run-system run-system-command size-check list-archs
all: $(image)
	@test "$$(wc -c < "$(image)")" -lt 10000000

matrix:
	@set -e; for arch in $(arches); do $(MAKE) all ARCH=$$arch; done

run: $(image)
	$(emulator) -m $(MEMORY) -smp 1 -display none -monitor none -nic none \
	    $(serial) -no-reboot $(boot)

ifeq ($(ARCH),arm64)
virtio := -global virtio-mmio.force-legacy=false
network := -device virtio-net-device,netdev=net0
network += -netdev user,id=net0,hostfwd=udp:127.0.0.1:$(UDP_PORT)-10.0.2.15:7000,hostfwd=tcp:127.0.0.1:$(TCP_PORT)-10.0.2.15:7002

run-net: $(image)
	$(emulator) -m $(MEMORY) -smp 1 -display none -monitor none $(virtio) $(network) \
	    $(serial) -no-reboot $(boot)

run-net-command:
	@echo "$(emulator) -m $(MEMORY) -smp 1 -display none -monitor none $(virtio) $(network) $(serial) -no-reboot $(boot)"

storage := -device virtio-blk-device,drive=data0
storage += -drive if=none,format=raw,id=data0,file=$(DISK)

$(DISK):
	@mkdir -p "$(@D)"
	@dd if=/dev/zero of="$@" bs=512 count=512 2>/dev/null

run-disk: $(image) $(DISK) size-check
	$(emulator) -m $(MEMORY) -smp 1 -display none -monitor none -nic none $(virtio) $(storage) \
	    $(serial) -no-reboot $(boot)

run-disk-command:
	@echo "$(emulator) -m $(MEMORY) -smp 1 -display none -monitor none -nic none $(virtio) $(storage) $(serial) -no-reboot $(boot)"

run-system: $(image) $(DISK) size-check
	$(emulator) -m $(MEMORY) -smp 1 -display none -monitor none \
	    $(virtio) $(storage) $(network) $(serial) -no-reboot $(boot)

run-system-command:
	@echo "$(emulator) -m $(MEMORY) -smp 1 -display none -monitor none $(virtio) $(storage) $(network) $(serial) -no-reboot $(boot)"

size-check: $(image)
	@image=$$(wc -c < "$(image)"); disk=0; \
	    if [ -e "$(DISK)" ]; then disk=$$(wc -c < "$(DISK)"); fi; \
	    bytes=$$((image + disk)); echo "MiniOS system image: $$bytes bytes"; \
	    test "$$bytes" -lt 10000000
endif

list-archs:
	@echo $(arches)

# Used by the smoke runner so commands and loader options are kept in one place.
run-command:
	@echo "$(emulator) -m $(MEMORY) -smp 1 -display none -monitor none -nic none $(serial) -no-reboot $(boot)"

$(out)/%.o: %.cc $(config_files)
	@mkdir -p "$(@D)"
	$(CLANGXX) $(common_flags) $(cxx_flags) -MMD -MP -c "$<" -o "$@"

$(out)/%.o: %.S $(config_files)
	@mkdir -p "$(@D)"
	$(CLANGXX) $(common_flags) -g -MMD -MP -c "$<" -o "$@"

$(out)/layout.ld: arch/layout.ld.S $(config_files)
	@mkdir -p "$(@D)"
	$(CLANGXX) $(common_flags) $(link_defines) -E -P -x assembler-with-cpp "$<" -o "$@"

ifeq ($(ARCH),arm64)
$(user_check): $(user_check_objects) $(user_common) user/user.ld
	$(LD_LLD) --gc-sections --strip-debug --build-id=none -z max-page-size=4096 \
	    -T user/user.ld $(user_check_objects) $(user_common) -o "$@"

$(out)/user/%.elf: $(out)/user/programs/%.o $(out)/user/crt.o $(user_common) user/user.ld
	$(LD_LLD) --gc-sections --strip-debug --build-id=none -z max-page-size=4096 \
	    -T user/user.ld "$<" $(out)/user/crt.o $(user_common) -o "$@"

.SECONDARY: $(user_objects)

$(out)/process/image.o: process/image.S $(user_check) $(user_images) Makefile
	@mkdir -p "$(@D)"
	$(CLANGXX) $(common_flags) \
	    -DMINIOS_USER_CHECK='"$(abspath $(user_check))"' \
	    -DMINIOS_USER_SH='"$(abspath $(out)/user/sh.elf)"' \
	    -DMINIOS_USER_ECHO='"$(abspath $(out)/user/echo.elf)"' \
	    -DMINIOS_USER_CAT='"$(abspath $(out)/user/cat.elf)"' \
	    -DMINIOS_USER_WC='"$(abspath $(out)/user/wc.elf)"' \
	    -DMINIOS_USER_LS='"$(abspath $(out)/user/ls.elf)"' \
	    -DMINIOS_USER_ENV='"$(abspath $(out)/user/env.elf)"' \
	    -DMINIOS_USER_PWD='"$(abspath $(out)/user/pwd.elf)"' \
	    -DMINIOS_USER_MKDIR='"$(abspath $(out)/user/mkdir.elf)"' \
	    -DMINIOS_USER_MV='"$(abspath $(out)/user/mv.elf)"' -c "$<" -o "$@"

endif

$(kernel): $(objects) $(out)/layout.ld
	$(LD_LLD) --gc-sections --build-id=none -z max-page-size=4096 \
	    -T "$(out)/layout.ld" $(objects) -o "$@"

$(out)/minios.bin: $(kernel)
	$(LLVM_OBJCOPY) -O binary "$<" "$@"

-include $(objects:.o=.d) $(user_objects:.o=.d)
