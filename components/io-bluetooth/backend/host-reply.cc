/**
 * @file host-reply.cc
 * @brief Converts mobile host replies into portable Bluetooth results.
 */

#include "host-reply.h"

#include "packet-reader.h"

namespace XOS::Bluetooth::Detail {

/**
 * @brief Reads the three status fields and validates their enum ranges.
 * @param reply Result containing the host payload or an error.
 * @return Validated adapter state or a transport failure.
 */
Result<AdapterStatus> DecodeHostStatus(const Result<Bytes>& reply) {
    if (!reply) {
        return reply.GetError();
    }
    if (reply.Value().size() != 3) {
        return Error::SYSTEM_ERROR;
    }
    PacketReader reader(reply.Value());
    const auto   presence = static_cast<Presence>(reader.Byte());
    const auto   power    = static_cast<Power>(reader.Byte());
    const auto   access   = static_cast<Access>(reader.Byte());
    if (presence > Presence::ABSENT || power > Power::DISABLED || access > Access::DENIED) {
        return Error::SYSTEM_ERROR;
    }
    return AdapterStatus{presence, power, access};
}

/**
 * @brief Reads a list of devices and their advertised service UUIDs.
 * @param reply Result containing the host payload or an error.
 * @return Portable scan results or the original failure.
 */
Result<std::vector<Device>> DecodeHostDevices(const Result<Bytes>& reply) {
    if (!reply) {
        return reply.GetError();
    }
    try {
        PacketReader reader(reply.Value());
        // ID and name lengths, RSSI and UUID count require four integers per device.
        const auto          size = reader.Count(16);
        std::vector<Device> devices;
        devices.reserve(size);
        for (std::size_t index = 0; index < size; ++index) {
            Device device{
                .id_                  = reader.Text(),
                .name_                = reader.Text(),
                .rssi_                = reader.Integer(),
                .advertised_services_ = {}};
            const auto count = reader.Count(4);
            for (std::size_t service = 0; service < count; ++service) {
                device.advertised_services_.push_back(reader.Text());
            }
            devices.push_back(std::move(device));
        }
        return devices;
    } catch (const std::out_of_range&) {
        return Error::SYSTEM_ERROR;
    }
}

/**
 * @brief Reads the service and characteristic records, including GATT access flags.
 * @param reply Result containing the host payload or an error.
 * @return Portable GATT tree or the original failure.
 */
Result<std::vector<Service>> DecodeHostServices(const Result<Bytes>& reply) {
    if (!reply) {
        return reply.GetError();
    }
    try {
        PacketReader reader(reply.Value());
        // Each service and characteristic needs at least two framing integers.
        const auto           size = reader.Count(8);
        std::vector<Service> services;
        services.reserve(size);
        for (std::size_t index = 0; index < size; ++index) {
            Service    service{.uuid_ = reader.Text(), .characteristics_ = {}};
            const auto count = reader.Count(8);
            for (std::size_t item = 0; item < count; ++item) {
                auto       uuid  = reader.Text();
                const auto flags = reader.Integer();
                service.characteristics_.push_back(
                    {std::move(uuid),
                     (flags & 0x02) != 0,
                     (flags & 0x08) != 0,
                     (flags & 0x04) != 0,
                     (flags & 0x10) != 0,
                     (flags & 0x20) != 0});
            }
            services.push_back(std::move(service));
        }
        return services;
    } catch (const std::out_of_range&) {
        return Error::SYSTEM_ERROR;
    }
}

/**
 * @brief Reads the bytes returned by a characteristic read.
 * @param reply Result containing the host payload or an error.
 * @return Decoded bytes or a transport failure.
 */
Result<Bytes> DecodeHostValue(const Result<Bytes>& reply) {
    if (!reply) {
        return reply.GetError();
    }
    try {
        return PacketReader(reply.Value()).Value();
    } catch (const std::out_of_range&) {
        return Error::SYSTEM_ERROR;
    }
}

}  // namespace XOS::Bluetooth::Detail
