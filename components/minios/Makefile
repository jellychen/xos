# Freestanding builds are independent of the host targets in the repository.
.DEFAULT_GOAL := all

CLANGXX ?= clang++
LD_LLD ?= ld.lld
LLVM_OBJCOPY ?= llvm-objcopy
LLVM_AR ?= llvm-ar
PYTHON ?= python3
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
objects += $(patsubst %.cc,$(out)/%.o,$(wildcard process/*.cc compat/aarch64/*.cc arch/arm64/*.cc net/*.cc fs/*.cc) drivers/virtio-net.cc drivers/virtio-block.cc drivers/virtio-rng.cc)
objects += $(out)/arch/arm64/user-entry.o $(out)/arch/arm64/fpsimd-entry.o
user_common := $(out)/user/posix.o $(out)/arch/arm64/runtime.o
user_programs := sh echo cat wc ls env pwd mkdir mv
user_images := $(addprefix $(out)/user/,$(addsuffix .elf,$(user_programs)))
user_check := $(out)/user/check.elf
user_library := $(out)/user/libminios-posix.a
SYSTEM_IMAGE ?= $(out)/system.img
boot_assets := $(SYSTEM_IMAGE)
virtio := -global virtio-mmio.force-legacy=false
RNG ?= -object rng-builtin,id=entropy0 -device virtio-rng-device,rng=entropy0
boot += $(virtio) $(RNG) -device loader,file=$(SYSTEM_IMAGE),addr=$(system_base),force-raw=on
user_check_objects := $(out)/user/check.o $(out)/user/tcp-check.o
user_objects := $(addprefix $(out)/user/programs/,$(addsuffix .o,$(user_programs)))
user_objects += $(user_common) $(user_check_objects) $(out)/user/crt.o
endif

.PHONY: all matrix run run-command run-net run-net-command run-disk run-disk-command run-system run-system-command size-check list-archs user-sdk
all: $(image) $(boot_assets)
	@bytes=$$(wc -c < "$(image)"); \
	    for asset in $(boot_assets); do \
	        size=$$(wc -c < "$$asset"); test "$$size" -le "$$(( 0 + $(or $(system_capacity),0) ))" || exit 1; \
	        bytes=$$((bytes + size)); \
	    done; \
	    test "$$bytes" -lt 10000000

matrix:
	@set -e; for arch in $(arches); do $(MAKE) all ARCH=$$arch; done

run: all
	$(emulator) -m $(MEMORY) -smp 1 -display none -monitor none -nic none \
	    $(serial) -no-reboot $(boot)

ifeq ($(ARCH),arm64)
network := -device virtio-net-device,netdev=net0
network += -netdev user,id=net0,hostfwd=udp:127.0.0.1:$(UDP_PORT)-10.0.2.15:7000,hostfwd=tcp:127.0.0.1:$(TCP_PORT)-10.0.2.15:7002

run-net: all
	$(emulator) -m $(MEMORY) -smp 1 -display none -monitor none $(network) \
	    $(serial) -no-reboot $(boot)

run-net-command:
	@echo "$(emulator) -m $(MEMORY) -smp 1 -display none -monitor none $(network) $(serial) -no-reboot $(boot)"

storage := -device virtio-blk-device,drive=data0
storage += -drive if=none,format=raw,id=data0,file=$(DISK)

$(DISK):
	@mkdir -p "$(@D)"
	@dd if=/dev/zero of="$@" bs=512 count=512 2>/dev/null

run-disk: $(image) $(boot_assets) $(DISK) size-check
	$(emulator) -m $(MEMORY) -smp 1 -display none -monitor none -nic none $(storage) \
	    $(serial) -no-reboot $(boot)

run-disk-command:
	@echo "$(emulator) -m $(MEMORY) -smp 1 -display none -monitor none -nic none $(storage) $(serial) -no-reboot $(boot)"

run-system: $(image) $(boot_assets) $(DISK) size-check
	$(emulator) -m $(MEMORY) -smp 1 -display none -monitor none \
	    $(storage) $(network) $(serial) -no-reboot $(boot)

run-system-command:
	@echo "$(emulator) -m $(MEMORY) -smp 1 -display none -monitor none $(storage) $(network) $(serial) -no-reboot $(boot)"

size-check: $(image) $(boot_assets)
	@image=$$(wc -c < "$(image)"); system=$$(wc -c < "$(SYSTEM_IMAGE)"); disk=0; \
	    test "$$system" -le "$$(( 0 + $(or $(system_capacity),0) ))" || exit 1; \
	    if [ -e "$(DISK)" ]; then disk=$$(wc -c < "$(DISK)"); fi; \
	    bytes=$$((image + system + disk)); echo "MiniOS system image: $$bytes bytes"; \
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
$(out)/user/%.o: user/%.cc $(config_files)
	@mkdir -p "$(@D)"
	$(CLANGXX) $(filter-out -mgeneral-regs-only,$(common_flags)) $(cxx_flags) -MMD -MP -c "$<" -o "$@"

$(user_check): $(user_check_objects) $(user_common) user/user.ld
	$(LD_LLD) --gc-sections --strip-debug --build-id=none -z max-page-size=4096 \
	    -T user/user.ld $(user_check_objects) $(user_common) -o "$@"

$(out)/user/%.elf: $(out)/user/programs/%.o $(out)/user/crt.o $(user_common) user/user.ld
	$(LD_LLD) --gc-sections --strip-debug --build-id=none -z max-page-size=4096 \
	    -T user/user.ld "$<" $(out)/user/crt.o $(user_common) -o "$@"

.SECONDARY: $(user_objects)

$(out)/system.img: tools/pack-system.py $(user_images) $(user_check) $(config_files)
	$(PYTHON) tools/pack-system.py "$@" --capacity $(system_capacity) \
	    $(foreach program,$(user_programs),--elf $(program) "$(out)/user/$(program).elf") \
	    --diagnostics "$(user_check)"

user-sdk: $(user_library)

$(user_library): $(user_common) $(config_files)
	$(LLVM_AR) rcs "$@" $(user_common)

endif

$(kernel): $(objects) $(out)/layout.ld
	$(LD_LLD) --gc-sections --build-id=none -z max-page-size=4096 \
	    -T "$(out)/layout.ld" $(objects) -o "$@"

$(out)/minios.bin: $(kernel)
	$(LLVM_OBJCOPY) -O binary "$<" "$@"

-include $(objects:.o=.d) $(user_objects:.o=.d)
