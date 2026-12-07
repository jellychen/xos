/**
 * @file descriptor.cc
 * @brief Validates and decodes native USB descriptor bytes.
 */

#include "descriptor.h"

#include <array>
#include <utility>

namespace XOS::Usb::Detail {

/**
 * @brief Decode a device's version, identity, class, and descriptor counts.
 * @param bytes On-wire USB device descriptor.
 * @return Parsed fields or an I/O error.
 */
Result<DeviceInfo> ParseDevice(std::span<const std::uint8_t> bytes) {
    if (bytes.size() < 18 || bytes[0] != 18 || bytes[1] != 1) {
        return Result<DeviceInfo>::Failure({ErrorCode::IO, "Read USB device descriptor"});
    }
    return Result<DeviceInfo>::Success({
        .vendor_id_           = ReadLittle16(bytes.data() + 8),
        .product_id_          = ReadLittle16(bytes.data() + 10),
        .device_version_      = ReadLittle16(bytes.data() + 12),
        .usb_version_         = ReadLittle16(bytes.data() + 2),
        .control_packet_size_ = bytes[7],
        .device_class_        = bytes[4],
        .device_subclass_     = bytes[5],
        .device_protocol_     = bytes[6],
        .configuration_count_ = bytes[17],
        .manufacturer_index_  = bytes[14],
        .product_index_       = bytes[15],
        .serial_index_        = bytes[16],
    });
}

/**
 * @brief Parse a configuration without following malformed lengths from a peripheral.
 * @param bytes Complete configuration response.
 * @param info Device metadata used to decode the maximum bus power.
 * @return Parsed configuration or an I/O error.
 * @throws std::bad_alloc If metadata cannot be reserved.
 */
Result<Configuration> ParseConfiguration(
    std::span<const std::uint8_t> bytes,
    const DeviceInfo&             info) {
    constexpr Error kMalformed{ErrorCode::IO, "Read USB configuration descriptor"};
    if (bytes.size() < 9 || bytes[0] < 9 || bytes[1] != 2) {
        return Result<Configuration>::Failure(kMalformed);
    }
    const std::size_t length = ReadLittle16(bytes.data() + 2);
    if (length < bytes[0] || length > bytes.size()) {
        return Result<Configuration>::Failure(kMalformed);
    }
    const bool superspeed = info.speed_ >= Speed::SUPER ||
                            (info.speed_ == Speed::UNKNOWN && info.usb_version_ >= 0x0300);
    Configuration config{
        .value_               = bytes[5],
        .string_index_        = bytes[6],
        .self_powered_        = (bytes[7] & 0x40) != 0,
        .remote_wakeup_       = (bytes[7] & 0x20) != 0,
        .max_power_milliamps_ = static_cast<std::uint16_t>(bytes[8] * (superspeed ? 8 : 2)),
        .interfaces_          = {},
    };
    config.interfaces_.reserve(bytes[4]);
    bytes = bytes.first(length).subspan(bytes[0]);

    // Class-specific records can appear between interface and endpoint descriptors.
    while (!bytes.empty()) {
        if (bytes.size() < 2 || bytes[0] < 2 || bytes[0] > bytes.size()) {
            return Result<Configuration>::Failure(kMalformed);
        }
        const auto record = bytes.first(bytes[0]);
        if (record[1] == 4) {
            if (record.size() < 9) {
                return Result<Configuration>::Failure(kMalformed);
            }
            auto& setting = config.interfaces_.emplace_back(
                InterfaceSetting{
                    .number_            = record[2],
                    .alternate_setting_ = record[3],
                    .class_code_        = record[5],
                    .subclass_          = record[6],
                    .protocol_          = record[7],
                    .string_index_      = record[8],
                    .endpoints_         = {},
                });
            setting.endpoints_.reserve(record[4]);
        } else if (record[1] == 5) {
            if (record.size() < 7 || config.interfaces_.empty()) {
                return Result<Configuration>::Failure(kMalformed);
            }
            auto& setting = config.interfaces_.back();
            setting.endpoints_.push_back({
                .configuration_     = config.value_,
                .interface_number_  = setting.number_,
                .alternate_setting_ = setting.alternate_setting_,
                .address_           = record[2],
                .type_              = static_cast<TransferType>(record[3] & 3),
                .max_packet_size_ =
                    static_cast<std::uint16_t>(ReadLittle16(record.data() + 4) & 0x7ff),
                .interval_ = record[6],
            });
        }
        bytes = bytes.subspan(record.size());
    }
    return Result<Configuration>::Success(std::move(config));
}

}  // namespace XOS::Usb::Detail
