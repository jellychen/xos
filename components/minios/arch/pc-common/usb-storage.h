/**
 * @file usb-storage.h
 * @brief Single-owner PC bulk-only mass storage transport.
 */

#ifndef MINIOS_ARCH_PC_COMMON_USB_STORAGE_H
#define MINIOS_ARCH_PC_COMMON_USB_STORAGE_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Latches the remaining user execution budget before synchronous device waits.
 * @return Remaining PIT ticks or zero if the timer is disabled or already expired.
 */
[[nodiscard]] uint16_t PauseUsbTimer() noexcept;

/**
 * @brief Restores the unspent execution interval after a bounded hardware wait.
 * @param ticks Exact count returned by PauseUsbTimer.
 */
void ResumeUsbTimer(uint16_t ticks) noexcept;

/**
 * @brief Finds a full-speed storage device and reports its addressable sector count.
 * @return Zero if the controller, device or 512-byte medium is unavailable.
 */
[[nodiscard]] uint32_t UsbCapacity() noexcept;

/**
 * @brief Transfers exactly one logical sector through an isolated DMA buffer.
 * @param sector Zero-based sector within the selected volume.
 * @param bytes Kernel-owned 512-byte buffer.
 * @param write Selects WRITE(10) instead of READ(10).
 * @return True after the device confirms the entire operation.
 */
[[nodiscard]] bool UsbSector(uint32_t sector, uint8_t* bytes, bool write) noexcept;

/**
 * @brief Issues SYNCHRONIZE CACHE to the attached storage device.
 */
[[nodiscard]] bool UsbFlush() noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
