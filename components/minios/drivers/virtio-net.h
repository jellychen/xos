/**
 * @file virtio-net.h
 * @brief Arm virt VirtIO Ethernet transport.
 */

#ifndef MINIOS_DRIVERS_VIRTIO_NET_H
#define MINIOS_DRIVERS_VIRTIO_NET_H

#include "drivers/driver.h"

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Built-in modern VirtIO net driver.
 */
extern const Driver kVirtioNet;

/**
 * @brief Returns the interface MAC bytes, or null when no NIC is available.
 */
[[nodiscard]] const uint8_t* GetEthernetAddress() noexcept;

/**
 * @brief Drains RX frames into a foreground consumer.
 * @param receive Consumer called with each received frame and its length.
 */
void ReceiveEthernet(void (*receive)(const uint8_t*, size_t) noexcept, unsigned budget) noexcept;

/**
 * @brief Queues a raw frame for transmission.
 * @param bytes Borrowed Ethernet frame, copied before returning.
 * @param length Size in bytes, up to 1514 bytes.
 * @return True if the frame was queued.
 */
[[nodiscard]] bool TransmitEthernet(const uint8_t* bytes, size_t length) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
