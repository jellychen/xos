/**
 * @file driver-board.cc
 * @brief QEMU pc root-bus PCI serial slot and ACPI eject handshake.
 */

#include "compat/driver/platform.h"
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
namespace {

/** @brief Board-reserved function 00:05.0 and eight free I/O ports. */
constexpr unsigned        kSlot     = 5;
constexpr unsigned        kMask     = 1u << kSlot;
constexpr uint32_t        kSerialId = 0x00021b36;
constexpr uint16_t        kPort     = 0xd800;
constexpr uint16_t        kHotplug  = 0xae00;
constinit resource        g_range[] = {DEFINE_RES_IO(kPort, 8)};
constinit platform_device g_uart{
    .name          = "pci-uart",
    .id            = kSlot,
    .dev           = {},
    .num_resources = 1,
    .resource      = g_range};
/** @brief Original BAR and decode bits restored on rollback and orderly eject. */
constinit uint32_t g_bar     = 0;
constinit uint16_t g_command = 0;

/** @brief Reads a 32-bit PCI or ACPI controller register. */
uint32_t ReadPort32(uint16_t port) noexcept {
    uint32_t value;
    asm volatile("inl %1, %0" : "=a"(value) : "Nd"(port) : "memory");
    return value;
}

/** @brief Writes a 32-bit PCI or ACPI controller register. */
void WritePort32(uint16_t port, uint32_t value) noexcept {
    asm volatile("outl %0, %1" : : "a"(value), "Nd"(port) : "memory");
}

/** @brief Selects one aligned register in the reserved function. */
void Select(unsigned offset) noexcept {
    WritePort32(0xcf8, 0x80000000u | (kSlot << 11) | offset);
}

/** @brief Writes only the command halfword so status bits remain intact. */
void Command(uint16_t value) noexcept {
    Select(4);
    asm volatile("outw %0, %1" : : "a"(value), "d"(uint16_t{0xcfc}) : "memory");
}

/** @brief Disables decoding while moving the I/O window. */
void Configure(uint32_t bar, uint16_t command) noexcept {
    Command(g_command & ~1u);
    Select(0x10);
    WritePort32(0xcfc, bar);
    Command(command);
}

}  // namespace

void PollCompatBoard() noexcept {
    WritePort32(kHotplug + 0x10, 0);
    const bool eject = (ReadPort32(kHotplug + 4) & kMask) != 0;
    Select(0);
    const bool present = ReadPort32(0xcfc) == kSerialId;
    if (g_uart.dev.minios_node && (eject || !present)) {
        platform_device_unregister(&g_uart);
        if (present) {
            Configure(g_bar, g_command);
        }
    }
    if (present && eject) {
        WritePort32(kHotplug + 8, kMask);
    } else if (present && !g_uart.dev.minios_node) {
        Select(4);
        g_command = ReadPort32(0xcfc);
        Select(0x10);
        g_bar = ReadPort32(0xcfc);
        if (g_bar & 1) {
            Configure(kPort | 1, g_command | 1);
            if (platform_device_register(&g_uart)) {
                Configure(g_bar, g_command);
            }
        }
    }
}

void InitializeCompatBoard() noexcept {
    PollCompatBoard();
}

bool RouteCompatInterrupt(unsigned, bool) noexcept {
    return false;
}

}  // namespace XOS::MiniOS::Detail
