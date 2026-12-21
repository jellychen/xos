/**
 * @file pci.h
 * @brief Configuration mechanism one and serialized PC device operations.
 */

#ifndef MINIOS_ARCH_PC_COMMON_PCI_H
#define MINIOS_ARCH_PC_COMMON_PCI_H
#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Visit each function behind a configured bridge exactly once.
 */
void EnumeratePci(void (*visit)(uint16_t bdf, uint32_t id) noexcept) noexcept;

/**
 * @brief Report configured functions using decimal bus, slot, function and ID.
 */
void ListPci() noexcept;

/**
 * @brief Enables a firmware-assigned UHCI I/O range and bus mastering.
 * @return Base port, or zero when no controller is available.
 */
[[nodiscard]] uint16_t FindUhciPort() noexcept;

/**
 * @brief Request a completed 64-byte hardware entropy sample.
 */
bool ReadPciEntropy(uint8_t (&bytes)[64]) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
