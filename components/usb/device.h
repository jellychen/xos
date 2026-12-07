/**
 * @file device.h
 * @brief Identifies an enumerated USB device and opens a connection to it.
 */

#ifndef XOS_USB_DEVICE_H
#define XOS_USB_DEVICE_H

#include "configuration.h"
#include "device-handle.h"
#include "device-info.h"
#include "device-strings.h"
#include "endpoint.h"

#include <memory>
#include <vector>

namespace XOS::Usb {

class Context;

namespace Detail {
class DeviceState;
}  // namespace Detail

/**
 * @brief A copyable reference to an enumerated USB device.
 * @details Holds its native identity independently of the context that discovered it.
 */
class Device final {
public:

    /**
     * @brief Access the cached device descriptor and topology.
     * @return Metadata valid for the lifetime of this reference.
     */
    [[nodiscard]] const DeviceInfo& GetInfo() const noexcept;

    /**
     * @brief Read cached configuration metadata without opening or claiming the device.
     * @param index Zero-based descriptor index, distinct from the configuration value.
     * @return Configuration, alternate settings, and endpoints, or a descriptor error.
     * @throws std::bad_alloc If the configuration snapshot cannot be allocated.
     */
    [[nodiscard]] Result<Configuration> GetConfiguration(std::uint8_t index = 0) const;

    /**
     * @brief Read all configurations advertised by this device.
     * @return Configurations in descriptor order, or the first descriptor error.
     * @throws std::bad_alloc If the snapshot cannot be allocated.
     */
    [[nodiscard]] Result<std::vector<Configuration>> GetConfigurations() const;

    /**
     * @brief Open the device and read the advertised identity strings as UTF-8.
     * @param languageId USB language identifier. Zero uses the first language the device
     * advertises.
     * @return Strings with independent descriptor results, or an error opening the device.
     * @throws std::bad_alloc If the connection or string data cannot be allocated.
     */
    [[nodiscard]] Result<DeviceStrings> ReadStrings(std::uint16_t languageId = 0) const;

    /**
     * @brief List endpoints from every interface and alternate setting in a configuration.
     * @param configurationIndex Zero-based descriptor index.
     * @return Endpoint list, or a descriptor retrieval error.
     * @throws std::bad_alloc If the endpoint list cannot be allocated.
     */
    [[nodiscard]] Result<std::vector<Endpoint>> GetEndpoints(
        std::uint8_t configurationIndex = 0) const;

    /**
     * @brief Open this particular physical device.
     * @return An owning connection, or an error such as access denied or device disconnected.
     * @throws std::bad_alloc If the owning connection cannot be allocated.
     */
    [[nodiscard]] Result<DeviceHandle> Open() const;

private:

    friend class Detail::DeviceState;

    /**
     * @brief Keep an enumeration identity and its cached USB descriptor.
     * @param device Owning native identity.
     * @param info Snapshot of the device descriptor.
     */
    Device(std::shared_ptr<const Detail::DeviceState>&& device, const DeviceInfo& info) noexcept;

    /**
     * @brief Device identity owned independently of the enumeration.
     */
    std::shared_ptr<const Detail::DeviceState> device_;

    /**
     * @brief Metadata cached when the device was enumerated.
     */
    DeviceInfo info_;
};

}  // namespace XOS::Usb

#endif  // XOS_USB_DEVICE_H
