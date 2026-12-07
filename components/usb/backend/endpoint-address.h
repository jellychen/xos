/**
 * @file endpoint-address.h
 * @brief Encodes valid USB data endpoint addresses into compact pipe caches.
 */

#ifndef XOS_USB_BACKEND_ENDPOINT_ADDRESS_H
#define XOS_USB_BACKEND_ENDPOINT_ADDRESS_H

#include <cstddef>
#include <cstdint>

namespace XOS::Usb::Detail {

/**
 * @brief Size of a complete pipe cache for both USB directions.
 */
inline constexpr std::size_t kPipeSlotCount = 32;

/**
 * @brief Reject endpoint zero and reserved address bits.
 * @param endpoint Full USB endpoint address.
 * @return True for an address that can carry data transfers.
 */
[[nodiscard]] constexpr bool IsDataEndpoint(std::uint8_t endpoint) noexcept {
    return (endpoint & 0x70) == 0 && (endpoint & 0x0f) != 0;
}

/**
 * @brief Map the direction and endpoint number onto a compact pipe cache index.
 * @param endpoint Valid USB data endpoint address.
 * @return A slot in the range 0–31.
 * @pre The caller has validated the address with IsDataEndpoint().
 */
[[nodiscard]] constexpr std::size_t PipeSlot(std::uint8_t endpoint) noexcept {
    return (endpoint & 0x0f) | ((endpoint & 0x80) >> 3);
}

}  // namespace XOS::Usb::Detail

#endif  // XOS_USB_BACKEND_ENDPOINT_ADDRESS_H
