/**
 * @file media-device.h
 * @brief Fixed 512-byte sector interface for a single removable volume.
 */

#ifndef MINIOS_DRIVERS_MEDIA_DEVICE_H
#define MINIOS_DRIVERS_MEDIA_DEVICE_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Transfers one checked sector through a kernel-owned buffer.
 * @param sector Physical sector number.
 * @param bytes Aligned buffer of exactly 512 bytes.
 * @param write True for a disk write.
 * @return True on successful completion.
 */
[[nodiscard]] bool MediaDeviceIo(uint32_t sector, uint8_t* bytes, bool write) noexcept;

/**
 * @brief Requests durable completion of earlier writes.
 * @return True when the device acknowledges the flush.
 */
[[nodiscard]] bool FlushMediaDevice() noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
