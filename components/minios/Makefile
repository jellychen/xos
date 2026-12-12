# Freestanding builds are independent of the host targets in the repository.
.DEFAULT_GOAL := all

CLANGXX ?= clang++
LD_LLD ?= ld.lld
LLD_LINK ?= lld-link
LLVM_OBJCOPY ?= llvm-objcopy
LLVM_AR ?= llvm-ar
PYTHON ?= python3
BUILD ?= build
UDP_PORT ?= 17000
TCP_PORT ?= 17002
NETWORK_CIDR ?= 10.0.2.0/24
NETWORK_GATEWAY ?= 10.0.2.2
NETWORK_DNS ?= 10.0.2.3
NETWORK_LEASE ?= 10.0.2.15
DISK ?= $(BUILD)/minios-data.raw
ARCH ?= arm64

arches := armv6 armv7 armv7-thumb arm64 x86 x64 mips mipsel
ifeq ($(filter $(ARCH),$(arches)),)
$(error Unsupported ARCH "$(ARCH)". Choose one of $(arches))
endif

include arch/$(ARCH)/config.mk
ifeq ($(ARCH),arm64)
# Read the host's physical count when available, otherwise use the online host CPUs.
SMP ?= $(shell sysctl -n hw.physicalcpu 2>/dev/null || \
    lscpu -b -p=SOCKET,CORE 2>/dev/null | \
    awk '/^[0-9]+,[0-9]+$$/ && !seen[$$0]++ { ++count } END { if (count) print count; else exit 1 }' || \
    getconf _NPROCESSORS_ONLN)
override SMP := $(SMP)
ifeq ($(shell printf '%s\n' "$(SMP)" | awk '/^[1-9][0-9]*$$/ {print "valid"}'),)
$(error SMP must be a positive decimal CPU count)
endif
# Keep eight MiB for growable task and page storage above the fixed boot reservations.
MEMORY ?= $(shell bytes=$$(( $(SMP) * $(cpu_state_bytes) )); \
    if test "$$bytes" -le 1048576; then echo 16M; else echo $$((16 + (bytes + 1048575) / 1048576))M; fi)
else
MEMORY ?= 8M
SMP ?= 1
ifneq ($(SMP),1)
$(error SMP is currently supported on the Arm64 virt target)
endif
endif
config_files := $(MAKEFILE_LIST)

out := $(BUILD)/$(ARCH)
objects := $(patsubst %.cc,$(out)/%.o,$(wildcard kernel/*.cc))
objects += $(out)/arch/$(ARCH)/boot.o
objects += $(out)/drivers/device.o $(out)/drivers/dma.o $(out)/drivers/driver-bus.o $(out)/drivers/platform-bus.o
objects += $(out)/compat/driver/platform.o $(out)/compat/driver/io.o $(out)/compat/driver/builtins.o
objects += $(out)/arch/$(platform)/driver-board.o
ported_drivers := $(if $(filter pc,$(board)),pci-uart,board-reg)
objects += $(addprefix $(out)/drivers/ported/,$(addsuffix .o,$(ported_drivers)))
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
objects += $(out)/arch/pc-common/user-entry.o $(out)/arch/pc-common/user.o
objects += $(out)/arch/$(ARCH)/user-memory.o
image := $(out)/minios.bin
boot := -kernel $(image)
else
image := $(kernel)
endif

ifneq ($(ARCH),arm64)
common_flags += -DMINIOS_EMBEDDED_SYSTEM
system_capacity := 0x80000
SYSTEM_IMAGE ?= $(out)/system.img
embedded_relink := FORCE_EMBEDDED_SYSTEM
objects += $(out)/fs/rom.o $(out)/fs/vfs.o $(out)/fs/embedded-rom.o
ifneq ($(user_machine),)
common_flags += -DMINIOS_FOREGROUND_USER -DMINIOS_USER_MACHINE=$(user_machine)
objects += $(out)/process/foreground.o $(out)/process/elf-reader.o $(out)/process/descriptor-table.o
ifneq ($(filter $(board),virt versatile malta),)
objects += $(out)/arch/$(platform)/foreground-entry.o $(out)/arch/$(platform)/foreground-memory.o
endif
foreground_program := $(out)/user/hello.elf
foreground_system_files := --elf hello "$(foreground_program)"
$(out)/user/hello.o: user/programs/foreground-hello.cc $(config_files)
	@mkdir -p "$(@D)"
	$(CLANGXX) $(common_flags) $(cxx_flags) -MMD -MP -c "$<" -o "$@"

$(foreground_program): $(out)/user/hello.o $(out)/kernel/runtime.o user/foreground.ld
	$(LD_LLD) --gc-sections --strip-debug --build-id=none -z max-page-size=4096 \
	    -T user/foreground.ld $(filter %.o,$^) -o "$@"

ifneq ($(FOREGROUND_TEST_SOURCE),)
.PHONY: foreground-probes
foreground-probes: $(addprefix $(out)/user/probe-,CHECKS.elf FAULT.elf CODE.elf GUARD.elf SPIN.elf WAIT.elf)
ifneq ($(board),malta)
foreground-probes: $(out)/user/probe-NOEXEC.elf
endif

$(out)/user/probe-%.o: $(FOREGROUND_TEST_SOURCE) $(config_files)
	@mkdir -p "$(@D)"
	$(CLANGXX) $(common_flags) $(cxx_flags) -DMINIOS_PROBE_$*=1 -DMINIOS_PROBE_KERNEL=$(base) \
	    -c "$<" -o "$@"

$(out)/user/probe-%.elf: $(out)/user/probe-%.o $(out)/kernel/runtime.o user/foreground.ld
	$(LD_LLD) --gc-sections --strip-debug --build-id=none -z max-page-size=4096 \
	    -T user/foreground.ld $(filter %.o,$^) -o "$@"
endif
endif

$(out)/system.img: tools/pack-system.py $(foreground_program) $(config_files)
	$(PYTHON) tools/pack-system.py "$@" --capacity $(system_capacity) $(foreground_system_files)

$(out)/fs/embedded-rom.o: fs/embedded-rom.S $(SYSTEM_IMAGE) $(config_files) FORCE_EMBEDDED_SYSTEM
	@mkdir -p "$(@D)"
	@test "$$(wc -c < "$(SYSTEM_IMAGE)")" -le "$$(( $(system_capacity) ))"
	$(CLANGXX) $(common_flags) -DMINIOS_EMBEDDED_IMAGE='"$(abspath $(SYSTEM_IMAGE))"' \
	    -c "$<" -o "$@"
.PHONY: FORCE_EMBEDDED_SYSTEM
endif

ifeq ($(ARCH),arm64)
objects += $(patsubst %.cc,$(out)/%.o,$(filter-out process/foreground.cc,$(wildcard process/*.cc)) $(wildcard compat/aarch64/*.cc arch/arm64/*.cc net/*.cc fs/*.cc graphics/*.cc) $(wildcard drivers/virtio-*.cc) drivers/ramfb.cc)
objects += $(out)/arch/arm64/user-entry.o $(out)/arch/arm64/fpsimd-entry.o
user_common := $(out)/arch/arm64/tls-resolver.o $(out)/user/dynamic-loader.o $(out)/user/posix.o $(out)/user/heap.o $(out)/user/pthread-sync.o $(out)/user/semaphore.o $(out)/kernel/runtime.o
user_programs := sh echo cat wc ls env pwd mkdir mv host desktop box ld-mini
user_images := $(addprefix $(out)/user/,$(addsuffix .elf,$(user_programs)))
user_check := $(out)/user/check.elf
user_library := $(out)/user/libminios-posix.a
MICROPYTHON_ELF ?= $(out)/micropython.elf
micropython_image := $(out)/micropython-system.img
UEFI_FIRMWARE ?= edk2-aarch64-code.fd
UEFI_MEMORY ?= 128M
uefi_loader := $(out)/boot/uefi/BOOTAA64.EFI
uefi_objects := $(out)/boot/uefi/loader.obj $(out)/boot/uefi/enter.obj
uefi_image := $(out)/minios-uefi.img
SYSTEM_IMAGE ?= $(out)/system.img
boot_assets := $(SYSTEM_IMAGE)
virtio := -global virtio-mmio.force-legacy=false
RNG ?= -object rng-builtin,id=entropy0 -device virtio-rng-device,rng=entropy0
boot += $(virtio) $(RNG) -device loader,file=$(SYSTEM_IMAGE),addr=$(system_base),force-raw=on
user_check_objects := $(out)/user/check.o $(out)/user/tcp-check.o
user_objects := $(addprefix $(out)/user/programs/,$(addsuffix .o,$(user_programs)))
user_objects += $(user_common) $(user_check_objects) $(out)/user/crt.o
desktop_objects := $(patsubst %.cc,$(out)/%.o,$(wildcard gfx/*.cc user/desktop/*.cc))
shell_objects := $(patsubst %.cc,$(out)/%.o,$(wildcard user/shell/*.cc))
$(out)/user/sh.elf: $(shell_objects)
user_objects += $(shell_objects)

$(out)/user/host.elf: $(out)/user/dns-wire.o
user_objects += $(out)/user/dns-wire.o

$(out)/user/desktop.elf: $(desktop_objects)
user_objects += $(desktop_objects)

endif

.PHONY: all matrix run run-command run-net run-net-command run-disk run-disk-command run-system run-system-command run-desktop run-desktop-command size-check list-archs user-sdk
all: $(image) $(boot_assets)
	@bytes=$$(wc -c < "$(image)"); \
	    for asset in $(boot_assets); do \
	        size=$$(wc -c < "$$asset"); test "$$size" -le "$$(( 0 + $(or $(system_capacity),0) ))" || exit 1; \
	        bytes=$$((bytes + size)); \
	    done; \
	    test "$$bytes" -lt 10000000

PERF_CPUS ?= 1 4
.PHONY: performance-check
performance-check:
	@test -n "$(REFERENCE_IMAGE)" || { echo 'Provide REFERENCE_IMAGE=/path/to/AArch64/Image'; exit 2; }
	$(PYTHON) ../../benchmark/minios/compare-kernels.py --reference "$(REFERENCE_IMAGE)" --cpus $(PERF_CPUS) --runs 5 --target 10

matrix:
	@set -e; for arch in $(arches); do $(MAKE) all ARCH=$$arch; done

run: all
	$(emulator) -m $(MEMORY) -smp $(SMP) -display none -monitor none -nic none \
	    $(serial) -no-reboot $(boot)

ifeq ($(ARCH),arm64)
network := -device virtio-net-device,netdev=net0
network += -netdev user,id=net0,net=$(NETWORK_CIDR),host=$(NETWORK_GATEWAY),dns=$(NETWORK_DNS),dhcpstart=$(NETWORK_LEASE),hostfwd=udp:127.0.0.1:$(UDP_PORT)-$(NETWORK_LEASE):7000,hostfwd=tcp:127.0.0.1:$(TCP_PORT)-$(NETWORK_LEASE):7002

run-net: all
	$(emulator) -m $(MEMORY) -smp $(SMP) -display none -monitor none $(network) \
	    $(serial) -no-reboot $(boot)

run-net-command:
	@echo "$(emulator) -m $(MEMORY) -smp $(SMP) -display none -monitor none $(network) $(serial) -no-reboot $(boot)"

block_comma := ,
storage := -device virtio-blk-device,drive=data0$(if $(BLOCK_QUEUES),$(block_comma)num-queues=$(BLOCK_QUEUES))
storage += -drive if=none,format=raw,id=data0,file=$(DISK)

$(DISK):
	@mkdir -p "$(@D)"
	@dd if=/dev/zero of="$@" bs=512 count=2048 2>/dev/null

run-disk: $(image) $(boot_assets) $(DISK) size-check
	$(emulator) -m $(MEMORY) -smp $(SMP) -display none -monitor none -nic none $(storage) \
	    $(serial) -no-reboot $(boot)

run-disk-command:
	@echo "$(emulator) -m $(MEMORY) -smp $(SMP) -display none -monitor none -nic none $(storage) $(serial) -no-reboot $(boot)"

run-system: $(image) $(boot_assets) $(DISK) size-check
	$(emulator) -m $(MEMORY) -smp $(SMP) -display none -monitor none \
	    $(storage) $(network) $(serial) -no-reboot $(boot)

run-system-command:
	@echo "$(emulator) -m $(MEMORY) -smp $(SMP) -display none -monitor none $(storage) $(network) $(serial) -no-reboot $(boot)"

graphics := -device ramfb -device virtio-keyboard-device -device virtio-tablet-device

run-desktop: $(image) $(boot_assets) $(DISK) size-check
	$(emulator) -m $(MEMORY) -smp $(SMP) -monitor none -nic none $(storage) $(graphics) \
	    $(serial) -no-reboot $(boot)

run-desktop-command:
	@echo "$(emulator) -m $(MEMORY) -smp $(SMP) -monitor none -nic none $(storage) $(graphics) -no-reboot $(boot)"

uefi_boot := -bios $(UEFI_FIRMWARE) $(virtio) $(RNG)
uefi_boot += -drive if=none,format=raw,id=efi0,readonly=on,file=$(uefi_image)
uefi_boot += -device virtio-blk-pci,drive=efi0,bootindex=0
comma := ,
uefi_run := $(subst virt$(comma)gic-version=$(GIC),virt$(comma)gic-version=$(GIC)$(comma)acpi=off,$(emulator))

.PHONY: uefi-image uefi-size-check run-uefi run-uefi-system run-uefi-desktop
.PHONY: run-uefi-command run-uefi-desktop-command run-uefi-system-command force-uefi-image
uefi-image: $(uefi_image)

uefi-size-check: $(uefi_image)
	@size=$$(wc -c < "$(uefi_image)"); \
	    if [ -e "$(DISK)" ]; then size=$$((size + $$(wc -c < "$(DISK)"))); fi; \
	    echo "MiniOS UEFI system image: $$size bytes"; test "$$size" -lt 10000000

run-uefi: uefi_devices = -display none -nic none
run-uefi-system: uefi_devices = -display none $(network)
run-uefi-desktop: uefi_devices = -nic none $(graphics)

run-uefi run-uefi-system run-uefi-desktop: $(DISK) uefi-size-check
	$(uefi_run) -m $(UEFI_MEMORY) -smp $(SMP) -monitor none $(uefi_devices) \
	    $(storage) $(uefi_boot) $(serial) -no-reboot

run-uefi-command:
	@echo "$(uefi_run) -m $(UEFI_MEMORY) -smp $(SMP) -display none -monitor none -nic none $(storage) $(uefi_boot) $(serial) -no-reboot"

run-uefi-system-command:
	@echo "$(uefi_run) -m $(UEFI_MEMORY) -smp $(SMP) -display none -monitor none $(storage) $(uefi_boot) $(network) $(serial) -no-reboot"

run-uefi-desktop-command:
	@echo "$(uefi_run) -m $(UEFI_MEMORY) -smp $(SMP) -monitor none -nic none $(storage) $(uefi_boot) $(graphics) -no-reboot"

# A custom SYSTEM_IMAGE may predate the last EFI image but still requires repacking.
force-uefi-image:

$(uefi_image): $(uefi_loader) $(out)/minios.bin $(SYSTEM_IMAGE) tools/pack-uefi.py $(config_files) force-uefi-image
	$(PYTHON) tools/pack-uefi.py "$@" --loader "$(uefi_loader)" --kernel "$(out)/minios.bin" \
	    --system "$(SYSTEM_IMAGE)" --kernel-limit "$$(( $(system_base) - $(base) ))" \
	    --system-limit "$(system_capacity)"

$(uefi_loader): $(uefi_objects)
	$(LLD_LINK) /subsystem:efi_application /entry:EfiMain /machine:arm64 /nodefaultlib \
	    /timestamp:0 "/out:$@" $(uefi_objects)

$(out)/boot/uefi/%.obj: boot/uefi/%.cc $(config_files)
	@mkdir -p "$(@D)"
	$(CLANGXX) --target=aarch64-pc-windows-msvc -I"$(CURDIR)" $(defines) $(link_defines) \
	    -std=c++20 -Oz -Wall -Wextra -Werror -ffreestanding -fno-exceptions -fno-rtti \
	    -fno-stack-protector -mgeneral-regs-only -MMD -MP -c "$<" -o "$@"

$(out)/boot/uefi/%.obj: boot/uefi/%.S $(config_files)
	@mkdir -p "$(@D)"
	$(CLANGXX) --target=aarch64-pc-windows-msvc -I"$(CURDIR)" -MMD -MP -c "$<" -o "$@"

.PHONY: micropython-image run-micropython
micropython-image: $(micropython_image)

$(micropython_image): $(out)/system.img $(MICROPYTHON_ELF) tools/pack-system.py
	$(PYTHON) tools/pack-system.py "$@" --capacity $(system_capacity) \
	    --base "$(out)/system.img" --compat-elf micropython "$(MICROPYTHON_ELF)"

run-micropython: $(micropython_image)
	$(MAKE) run SYSTEM_IMAGE="$(micropython_image)"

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
	@echo "$(emulator) -m $(MEMORY) -smp $(SMP) -display none -monitor none -nic none $(serial) -no-reboot $(boot)"

$(out)/drivers/ported/%.o: drivers/ported/%.c $(config_files)
	@mkdir -p "$(@D)"
	$(CLANGXX) $(common_flags) -I"$(CURDIR)/compat/driver/include" -x c -std=gnu11 \
	    $(filter-out -std=c++20 -fno-rtti,$(cxx_flags)) -MMD -MP -c "$<" -o "$@"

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

$(out)/user/ld-mini.elf: $(out)/user/programs/ld-mini.o $(user_common) user/user.ld
	$(LD_LLD) --gc-sections --strip-debug --build-id=none -z max-page-size=4096 \
	    -T user/user.ld "$<" $(user_common) -o "$@"

$(out)/user/%.elf: $(out)/user/programs/%.o $(out)/user/crt.o $(user_common) user/user.ld
	$(LD_LLD) --gc-sections --strip-debug --build-id=none -z max-page-size=4096 \
	    -T user/user.ld "$<" $(out)/user/crt.o $(user_common) $(if $(filter desktop,$*),$(desktop_objects)) \
	    $(if $(filter sh,$*),$(shell_objects)) $(if $(filter host,$*),$(out)/user/dns-wire.o) -o "$@"

.SECONDARY: $(user_objects)

$(out)/system.img: tools/pack-system.py $(user_images) $(user_check) $(config_files)
	$(PYTHON) tools/pack-system.py "$@" --capacity $(system_capacity) \
	    $(foreach program,$(user_programs),--elf $(program) "$(out)/user/$(program).elf") \
	    --diagnostics "$(user_check)"

user-sdk: $(user_library)

$(user_library): $(user_common) $(config_files)
	$(LLVM_AR) rcs "$@" $(user_common)

endif

$(kernel): $(objects) $(out)/layout.ld $(embedded_relink)
	$(LD_LLD) --gc-sections --build-id=none -z max-page-size=4096 \
	    -T "$(out)/layout.ld" $(objects) -o "$@"

$(out)/minios.bin: $(kernel) $(embedded_relink)
	$(LLVM_OBJCOPY) -O binary "$<" "$@"

-include $(objects:.o=.d) $(user_objects:.o=.d) $(uefi_objects:.obj=.d)
