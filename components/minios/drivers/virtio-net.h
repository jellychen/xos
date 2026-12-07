/**
 * @file virtio-net.h
 * @brief Arm virt VirtIO Ethernet transport.
 */

#ifndef MINIOS_DRIVERS_VIRTIO_NET_H
#define MINIOS_DRIVERS_VIRTIO_NET_H

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Finds and starts the first supported VirtIO-MMIO Ethernet device.
 */
void InitializeEthernet() noexcept;

/**
 * @brief Returns the interface MAC bytes, or null when no NIC is available.
 */
[[nodiscard]] const uint8_t* GetEthernetAddress() noexcept;

/**
 * @brief Acknowledges the NIC when the indicated IRQ belongs to it.
 * @param interrupt Active GIC ID.
 */
void AcknowledgeEthernet(unsigned interrupt) noexcept;

/**
 * @brief Drains RX frames into a foreground consumer.
 * @param receive Consumer called with each received frame and its length.
 */
void ReceiveEthernet(void (*receive)(const uint8_t*, size_t) noexcept) noexcept;

/**
 * @brief Queues a raw frame for transmission.
 * @param bytes Borrowed Ethernet frame, copied before returning.
 * @param length Size in bytes, up to 1514 bytes.
 * @return True if the frame was queued.
 */
[[nodiscard]] bool TransmitEthernet(const uint8_t* bytes, size_t length) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
