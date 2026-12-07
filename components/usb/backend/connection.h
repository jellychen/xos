/**
 * @file connection.h
 * @brief Defines the private boundary between USB transfers and platform APIs.
 */

#ifndef XOS_USB_BACKEND_CONNECTION_H
#define XOS_USB_BACKEND_CONNECTION_H

#include "../control-request.h"
#include "../endpoint.h"
#include "../error.h"

#include <span>
#include <vector>

namespace XOS::Usb::Detail {

/**
 * @brief Owns an open OS connection, including any platform interface claims.
 */
class Connection {
public:

    /**
     * @brief Release the platform connection and any claimed interfaces.
     */
    virtual ~Connection() = default;

    /**
     * @brief Report the active USB configuration, including zero for an unconfigured device.
     * @return Current configuration or the platform error.
     */
    virtual Result<int> GetConfiguration();

    /**
     * @brief Select a configuration or unconfigure with -1.
     * @param configuration USB configuration value.
     * @return Success or the platform error.
     */
    virtual Result<void> SetConfiguration(int configuration);

    /**
     * @brief Set whether a claim may temporarily detach a system driver.
     * @param enabled Whether to allow detach.
     * @return Success or an unsupported operation.
     */
    virtual Result<void> SetAutoDetach(bool enabled);

    /**
     * @brief Claim the given interface for transfers.
     * @param number USB interface number.
     * @return Success or the platform error.
     */
    virtual Result<void> Claim(std::uint8_t number) = 0;

    /**
     * @brief Release a claimed interface.
     * @param number USB interface number.
     * @return Success or the platform error.
     */
    virtual Result<void> Release(std::uint8_t number) = 0;

    /**
     * @brief Select an alternate setting on a claimed interface.
     * @param number USB interface number.
     * @param setting Alternate setting from the configuration descriptor.
     * @return Success or the platform error.
     */
    virtual Result<void> SetAlternate(std::uint8_t number, std::uint8_t setting) = 0;

    /**
     * @brief Clear the halt condition on the given endpoint.
     * @param endpoint Endpoint address and direction.
     * @return Success or the platform error.
     */
    virtual Result<void> ClearHalt(std::uint8_t endpoint) = 0;

    /**
     * @brief Reset the connected USB device.
     * @return Success or the platform error.
     */
    virtual Result<void> Reset();

    /**
     * @brief Transfer bytes through one data endpoint.
     * @param type Bulk or interrupt endpoint type.
     * @param endpoint Endpoint address and direction.
     * @param bytes Borrowed buffer, writable for an IN endpoint.
     * @param timeout Timeout in milliseconds. Zero allows an indefinite wait.
     * @return Byte count or the platform error.
     */
    virtual Result<std::size_t> Transfer(
        TransferType            type,
        std::uint8_t            endpoint,
        std::span<std::uint8_t> bytes,
        unsigned int            timeout) = 0;

    /**
     * @brief Run a control transaction on endpoint zero.
     * @param request Setup fields containing the direction.
     * @param bytes Borrowed buffer, writable for an IN request.
     * @param timeout Timeout in milliseconds. Zero allows an indefinite wait.
     * @return Byte count or the platform error.
     */
    virtual Result<std::size_t>
    Control(const ControlRequest& request, std::span<std::uint8_t> bytes, unsigned int timeout) = 0;
};

/**
 * @brief Retrieve a complete configuration descriptor through USB control requests.
 * @param connection Open platform connection.
 * @param index Descriptor index in the USB device descriptor.
 * @return Configuration bytes or the read or format error.
 * @throws std::bad_alloc If descriptor bytes cannot be allocated.
 */
Result<std::vector<std::uint8_t>> ReadConfiguration(Connection& connection, std::uint8_t index);

}  // namespace XOS::Usb::Detail

#endif  // XOS_USB_BACKEND_CONNECTION_H
