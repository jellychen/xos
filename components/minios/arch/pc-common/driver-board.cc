/**
 * @file driver-board.cc
 * @brief PCI enumeration, root-bus I/O bindings and ACPI eject.
 */

#include "compat/driver/platform.h"
#include "arch/pc-common/pci.h"
#include "kernel/console.h"
#include "compat/driver/include/driver/io.h"
#include "compat/driver/include/driver/platform_device.h"

extern "C" u8 inb(unsigned short port) {
    u8 value;
    asm volatile("inb %1, %0" : "=a"(value) : "Nd"(port) : "memory");
    return value;
}

extern "C" void outb(u8 value, unsigned short port) {
    asm volatile("outb %0, %1" : : "a"(value), "Nd"(port) : "memory");
}

namespace XOS::MiniOS::Detail {

#if MINIOS_MODULE_entropy
extern platform_driver g_pciEntropyDriver;
#endif

namespace {

constexpr uint16_t kHotplug   = 0xae00;
constinit resource g_serial[] = {DEFINE_RES_IO(0xd800, 8)};
constinit resource g_rng[]    = {DEFINE_RES_IO(0xd820, 32)};

/**
 * @brief A board I/O assignment and the firmware state to restore on removal.
 */
struct Binding {
    /**
     * @brief PCI function identifier used for configuration access.
     */
    uint32_t id_;

    /**
     * @brief Stable platform description published to the driver bus.
     */
    platform_device device_;

    /**
     * @brief Base address register selected for this function.
     */
    uint32_t bar_ = 0;

    /**
     * @brief PCI command state associated with the binding.
     */
    uint16_t command_ = 0;
};

constinit Binding g_bindings[] = {
    {0x00021b36, {"pci-uart", -1, {}, 1, g_serial}},
#if MINIOS_MODULE_entropy
    {0x10051af4,     {"pci-rng", -1, {}, 1, g_rng}},
#endif
};
constinit uint32_t g_eject = 0;

/**
 * @brief Reads a 32-bit PCI or ACPI controller register.
 */
uint32_t ReadPort32(uint16_t port) noexcept {
    uint32_t value;
    asm volatile("inl %1, %0" : "=a"(value) : "Nd"(port) : "memory");
    return value;
}

/**
 * @brief Writes a 32-bit PCI or ACPI controller register.
 */
void WritePort32(uint16_t port, uint32_t value) noexcept {
    asm volatile("outl %0, %1" : : "a"(value), "Nd"(port) : "memory");
}

/**
 * @brief Select an aligned configuration register by bus, slot and function.
 */
void Select(unsigned bdf, unsigned offset) noexcept {
    WritePort32(0xcf8, 0x80000000u | (bdf << 8) | offset);
}

uint32_t ReadConfig(unsigned bdf, unsigned offset) noexcept {
    Select(bdf, offset);
    return ReadPort32(0xcfc);
}

void Command(unsigned bdf, uint16_t value) noexcept {
    Select(bdf, 4);
    asm volatile("outw %0, %1" : : "a"(value), "d"(uint16_t{0xcfc}) : "memory");
}

void Configure(Binding& binding, uint32_t bar, uint16_t command) noexcept {
    const unsigned bdf = binding.device_.id;
    Command(bdf, binding.command_ & ~5u);
    Select(bdf, 0x10);
    WritePort32(0xcfc, bar);
    Command(bdf, command);
}

/**
 * @brief Match supported root functions without programming unrelated BARs.
 */
void Attach(uint16_t bdf, uint32_t id) noexcept {
    if (bdf >= 256 || (g_eject & (1u << (bdf >> 3)))) {
        return;
    }
    for (auto& binding : g_bindings) {
        auto& device = binding.device_;
        if (binding.id_ != id || device.dev.minios_node) {
            continue;
        }

        binding.bar_ = ReadConfig(bdf, 0x10);
        if (!(binding.bar_ & 1)) {
            continue;
        }

        device.id             = bdf;
        binding.command_      = ReadConfig(bdf, 4);
        const unsigned enable = device.resource == g_rng ? 5 : 1;
        Configure(binding, device.resource[0].start | 1, binding.command_ | enable);
        if (platform_device_register(&device)) {
            Configure(binding, binding.bar_, binding.command_);
        }
    }
}

}  // namespace

void EnumeratePci(void (*visit)(uint16_t, uint32_t) noexcept) noexcept {
    uint8_t  buses[256]{};
    uint32_t seen[8]{1};
    unsigned end = 1;
    for (unsigned i = 0; i < end; ++i) {
        for (unsigned slot = 0; slot < 32; ++slot) {
            unsigned functions = 1;
            for (unsigned fn = 0; fn < functions; ++fn) {
                const unsigned bdf = (buses[i] << 8) | (slot << 3) | fn;
                const uint32_t id  = ReadConfig(bdf, 0);
                if ((id & 0xffff) == 0xffff) {
                    continue;
                }

                const unsigned type = (ReadConfig(bdf, 12) >> 16) & 255;
                if (!fn && (type & 128)) {
                    functions = 8;
                }
                visit(bdf, id);
                if ((type & 127) == 1 && (ReadConfig(bdf, 8) >> 16) == 0x0604) {
                    const unsigned links = ReadConfig(bdf, 24);
                    const unsigned bus   = (links >> 8) & 255;
                    const unsigned bit   = 1u << (bus % 32);
                    if (bus <= ((links >> 16) & 255) && !(seen[bus / 32] & bit)) {
                        seen[bus / 32] |= bit;
                        buses[end++] = bus;
                    }
                }
            }
        }
    }
}

#if MINIOS_MODULE_usb_storage
uint16_t FindUhciPort() noexcept {
    static uint16_t port{};
    EnumeratePci([](uint16_t bdf, uint32_t) noexcept {
        if (port || (ReadConfig(bdf, 8) >> 8) != 0x0c0300) {
            return;
        }
        const auto bar = ReadConfig(bdf, 0x20);
        if ((bar & 1) && bar >= 0x21 && bar < 0x10000) {
            Command(bdf, static_cast<uint16_t>(ReadConfig(bdf, 4)) | 5);
            port = bar & 0xffe0;
        }
    });
    return port;
}
#endif

void ListPci() noexcept {
    EnumeratePci([](uint16_t bdf, uint32_t id) noexcept {
        WriteNumber(bdf >> 8);
        WriteCharacter('.');
        WriteNumber((bdf >> 3) & 31);
        WriteCharacter('.');
        WriteNumber(bdf & 7);
        WriteCharacter(' ');
        WriteNumber(id);
        WriteCharacter('\n');
    });
}

void PollCompatBoard() noexcept {
    WritePort32(kHotplug + 0x10, 0);
    g_eject              = ReadPort32(kHotplug + 4);
    uint32_t acknowledge = 0;
    for (auto& binding : g_bindings) {
        auto& device = binding.device_;
        if (!device.dev.minios_node) {
            continue;
        }

        const unsigned mask    = 1u << (device.id >> 3);
        const bool     present = ReadConfig(device.id, 0) == binding.id_;
        if (!present || (g_eject & mask)) {
            platform_device_unregister(&device);
            if (present) {
                Configure(binding, binding.bar_, binding.command_);
                acknowledge |= mask;
            }
        }
    }
    if (acknowledge) {
        WritePort32(kHotplug + 8, acknowledge);
    }
    EnumeratePci(Attach);
}

void InitializeCompatBoard() noexcept {
#if MINIOS_MODULE_entropy
    static_cast<void>(platform_driver_register(&g_pciEntropyDriver));
#endif
    PollCompatBoard();
}

bool RouteCompatInterrupt(unsigned, bool) noexcept {
    return false;
}

}  // namespace XOS::MiniOS::Detail
