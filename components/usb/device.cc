/**
 * @file device.cc
 * @brief Manages retained USB device references and reads endpoint metadata.
 */

#include "device.h"

#include "backend/descriptor.h"
#include "backend/discovery.h"

#include <array>
#include <numeric>
#include <utility>

namespace XOS::Usb {

namespace {

/**
 * @brief Fetch the raw identity when the OS inventory lacks full descriptor metadata.
 * @param connection Borrowed open USB connection.
 * @return Parsed device descriptor or the request or format error.
 */
Result<DeviceInfo> ReadRawDeviceInfo(Detail::Connection& connection) {
    std::array<std::uint8_t, 18> descriptor{};
    const auto                   response = connection.Control(
        {.request_type_ = 0x80, .request_ = 6, .value_ = 0x0100}, descriptor, 1000);
    if (!response) {
        return Result<DeviceInfo>::Failure(response.GetError());
    }
    if (response.GetValue() != descriptor.size()) {
        return Result<DeviceInfo>::Failure({ErrorCode::IO, "Read USB device descriptor"});
    }
    return Detail::ParseDevice(descriptor);
}

/**
 * @brief Read every configuration using one connection when the OS only exposes a partial identity.
 * @param device Native identity retained by the device.
 * @return Configurations in descriptor order or an open or descriptor error.
 */
Result<std::vector<Configuration>> ReadConfigurationsThroughConnection(
    const Detail::DeviceState& device) {
    auto connection = device.Open();
    if (!connection) {
        return Result<std::vector<Configuration>>::Failure(connection.GetError());
    }
    auto&      platform = *connection.GetValue();
    const auto identity = ReadRawDeviceInfo(platform);
    if (!identity) {
        return Result<std::vector<Configuration>>::Failure(identity.GetError());
    }
    std::vector<Configuration> configurations;
    const auto&                info = identity.GetValue();
    configurations.reserve(info.configuration_count_);
    for (unsigned int index = 0; index < info.configuration_count_; ++index) {
        const auto raw = Detail::ReadConfiguration(platform, static_cast<std::uint8_t>(index));
        if (!raw) {
            return Result<std::vector<Configuration>>::Failure(raw.GetError());
        }
        auto configuration = Detail::ParseConfiguration(raw.GetValue(), info);
        if (!configuration) {
            return Result<std::vector<Configuration>>::Failure(configuration.GetError());
        }
        configurations.push_back(std::move(configuration).GetValue());
    }
    return Result<std::vector<Configuration>>::Success(std::move(configurations));
}

}  // namespace

/**
 * @brief Store a retained device and its metadata.
 * @param device Owning device reference retaining its originating context.
 * @param info Cached device descriptor and topology.
 */
Device::Device(std::shared_ptr<const Detail::DeviceState>&& device, const DeviceInfo& info) noexcept
    : device_(std::move(device)), info_(info) {
}

/**
 * @brief Access metadata captured during USB enumeration.
 * @return Metadata valid during this reference's lifetime.
 */
const DeviceInfo& Device::GetInfo() const noexcept {
    return info_;
}

/**
 * @brief Create a public device from a backend identity and cached metadata.
 * @param info Cached metadata for this device.
 * @param state Owning identity discovered by the backend.
 * @return Device reference valid independently of discovery.
 */
Device Detail::DeviceState::Make(
    const DeviceInfo&                    info,
    std::shared_ptr<const DeviceState>&& state) noexcept {
    return Device(std::move(state), info);
}

/**
 * @brief Read every cached configuration in descriptor order.
 * @return Complete configuration list or the first descriptor error.
 * @throws std::bad_alloc If the snapshot cannot be allocated.
 */
Result<std::vector<Configuration>> Device::GetConfigurations() const {
    if (!device_) {
        return Result<std::vector<Configuration>>::Failure(
            {ErrorCode::DISCONNECTED, "List USB configurations"});
    }
    if (info_.configuration_count_ == 0 && info_.control_packet_size_ == 0) {
        return ReadConfigurationsThroughConnection(*device_);
    }
    std::vector<Configuration> configurations;
    configurations.reserve(info_.configuration_count_);
    for (unsigned int index = 0; index < info_.configuration_count_; ++index) {
        auto configuration = GetConfiguration(static_cast<std::uint8_t>(index));
        if (!configuration) {
            return Result<std::vector<Configuration>>::Failure(configuration.GetError());
        }
        configurations.push_back(std::move(configuration).GetValue());
    }
    return Result<std::vector<Configuration>>::Success(std::move(configurations));
}

/**
 * @brief Collect endpoint addresses from the structured configuration snapshot.
 * @param configurationIndex Zero-based configuration descriptor index.
 * @return Endpoints or the original configuration lookup error.
 * @throws std::bad_alloc If the endpoint list cannot be allocated.
 */
Result<std::vector<Endpoint>> Device::GetEndpoints(std::uint8_t configurationIndex) const {
    auto configuration = GetConfiguration(configurationIndex);
    if (!configuration) {
        return Result<std::vector<Endpoint>>::Failure(configuration.GetError());
    }
    std::vector<Endpoint> endpoints;
    const auto&           interfaces = configuration.GetValue().interfaces_;
    endpoints.reserve(
        std::accumulate(
            interfaces.begin(),
            interfaces.end(),
            std::size_t{},
            [](std::size_t count, const InterfaceSetting& setting) {
                return count + setting.endpoints_.size();
            }));
    for (const auto& interface : configuration.GetValue().interfaces_) {
        endpoints.insert(endpoints.end(), interface.endpoints_.begin(), interface.endpoints_.end());
    }
    return Result<std::vector<Endpoint>>::Success(std::move(endpoints));
}

/**
 * @brief Read available identity strings through a single temporary device connection.
 * @param languageId USB language ID, or zero to use the first advertised language.
 * @return Independent results for the advertised strings or the error opening the device.
 * @throws std::bad_alloc If the owning connection or string data cannot be allocated.
 */
Result<DeviceStrings> Device::ReadStrings(std::uint16_t languageId) const {
    if (!device_) {
        return Result<DeviceStrings>::Failure({ErrorCode::DISCONNECTED, "Read USB identity"});
    }
    auto       identity   = info_;
    const auto hasStrings = [&] {
        return identity.manufacturer_index_ || identity.product_index_ || identity.serial_index_;
    };
    const bool needsDescriptor = !hasStrings() && identity.control_packet_size_ == 0;
    if (!hasStrings() && !needsDescriptor) {
        return Result<DeviceStrings>::Success({});
    }
    auto connection = Open();
    if (!connection) {
        return Result<DeviceStrings>::Failure(connection.GetError());
    }
    auto& handle = connection.GetValue();
    if (needsDescriptor) {
        // Several OS enumeration APIs omit these indices until the device has been opened.
        const auto parsed = ReadRawDeviceInfo(*handle.connection_);
        if (!parsed) {
            return Result<DeviceStrings>::Failure(parsed.GetError());
        }
        identity = parsed.GetValue();
    }
    if (!hasStrings()) {
        return Result<DeviceStrings>::Success({});
    }
    const auto language =
        languageId == 0 ? handle.ReadStringLanguage() : Result<std::uint16_t>::Success(languageId);
    const auto read = [&](std::uint8_t index) -> std::optional<Result<std::string>> {
        if (index == 0) {
            return std::nullopt;
        }
        if (!language) {
            return Result<std::string>::Failure(language.GetError());
        }
        return handle.ReadString(index, language.GetValue());
    };
    return Result<DeviceStrings>::Success({
        .manufacturer_ = read(identity.manufacturer_index_),
        .product_      = read(identity.product_index_),
        .serial_       = read(identity.serial_index_),
    });
}

/**
 * @brief Read and decode the requested platform configuration.
 * @param index Zero-based USB descriptor index.
 * @return Configuration or an I/O error.
 * @throws std::bad_alloc If the snapshot cannot be allocated.
 */
Result<Configuration> Device::GetConfiguration(std::uint8_t index) const {
    if (!device_) {
        return Result<Configuration>::Failure({ErrorCode::DISCONNECTED, "Read USB configuration"});
    }
    if (info_.configuration_count_ != 0 && index >= info_.configuration_count_) {
        return Result<Configuration>::Failure({ErrorCode::NOT_FOUND, "Read USB configuration"});
    }
    const auto bytes = device_->ConfigurationBytes(index);
    if (!bytes) {
        return Result<Configuration>::Failure(bytes.GetError());
    }
    return Detail::ParseConfiguration(bytes.GetValue(), info_);
}

/**
 * @brief Open the same device identity returned by enumeration.
 * @return Owning device handle or the platform error.
 * @throws std::bad_alloc If connection state cannot be allocated.
 */
Result<DeviceHandle> Device::Open() const {
    if (!device_) {
        return Result<DeviceHandle>::Failure({ErrorCode::DISCONNECTED, "Open USB device"});
    }
    auto connection = device_->Open();
    if (!connection) {
        return Result<DeviceHandle>::Failure(connection.GetError());
    }
    return Result<DeviceHandle>::Success(DeviceHandle(std::move(connection).GetValue()));
}

}  // namespace XOS::Usb
