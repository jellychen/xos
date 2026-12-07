/**
 * @file list.cc
 * @brief Prints identifiers and optional hardware details for visible USB devices.
 */

#include <components/usb/usb.h>

#include <iomanip>
#include <iostream>
#include <string_view>

namespace {

using namespace XOS::Usb;

/**
 * @brief Describe the negotiated USB signaling rate.
 * @param speed Rate reported by the backend.
 * @return Short display name for the speed.
 */
std::string_view DescribeSpeed(Speed speed) {
    switch (speed) {
    case Speed::LOW:           return "1.5 Mbit/s";
    case Speed::FULL:          return "12 Mbit/s";
    case Speed::HIGH:          return "480 Mbit/s";
    case Speed::SUPER:         return "5 Gbit/s";
    case Speed::SUPER_PLUS:    return "10 Gbit/s";
    case Speed::SUPER_PLUS_X2: return "20 Gbit/s";
    default:                   return "unknown speed";
    }
}

/**
 * @brief Name an endpoint's transfer type.
 * @param type Transfer type reported by its descriptor.
 * @return Short display name for the transfer type.
 */
std::string_view DescribeTransfer(TransferType type) {
    switch (type) {
    case TransferType::CONTROL:     return "control";
    case TransferType::ISOCHRONOUS: return "isochronous";
    case TransferType::BULK:        return "bulk";
    case TransferType::INTERRUPT:   return "interrupt";
    }
    return "unknown";
}

/**
 * @brief Print a device identifier, negotiated speed, and connection location.
 * @param info Cached descriptor and topology.
 */
void PrintDevice(const DeviceInfo& info) {
    std::cout << std::hex << std::setfill('0') << std::setw(4) << info.vendor_id_ << ':'
              << std::setw(4) << info.product_id_ << std::dec << std::setfill(' ') << "  bus "
              << static_cast<int>(info.bus_) << "  address " << static_cast<int>(info.address_)
              << "  " << DescribeSpeed(info.speed_);
    if (!info.GetPortPath().empty()) {
        std::cout << "  ports";
        for (const auto port : info.GetPortPath()) {
            std::cout << ' ' << static_cast<int>(port);
        }
    }
    std::cout << '\n';
}

/**
 * @brief Print one configuration and all of its interface and endpoint settings.
 * @param config Decoded USB configuration.
 */
void PrintConfiguration(const Configuration& config) {
    std::cout << "  Configuration " << static_cast<int>(config.value_) << "  "
              << config.max_power_milliamps_ << " mA  "
              << (config.self_powered_ ? "self-powered" : "bus-powered");
    if (config.remote_wakeup_) {
        std::cout << "  remote wakeup";
    }
    std::cout << '\n';
    for (const auto& interface : config.interfaces_) {
        std::cout << "    Interface " << static_cast<int>(interface.number_) << "  alternate "
                  << static_cast<int>(interface.alternate_setting_) << "  class/subclass/protocol "
                  << std::hex << static_cast<int>(interface.class_code_) << '/'
                  << static_cast<int>(interface.subclass_) << '/'
                  << static_cast<int>(interface.protocol_) << std::dec << '\n';
        for (const auto& endpoint : interface.endpoints_) {
            std::cout << "      Endpoint 0x" << std::hex << static_cast<int>(endpoint.address_)
                      << std::dec << "  " << (endpoint.IsIn() ? "IN " : "OUT ")
                      << DescribeTransfer(endpoint.type_) << "  " << endpoint.max_packet_size_
                      << " bytes  interval " << static_cast<int>(endpoint.interval_) << '\n';
        }
    }
}

/**
 * @brief Print descriptors with independent errors for each configuration.
 * @param device Device to inspect without opening or claiming it.
 */
void PrintConfigurations(const Device& device) {
    const auto& info = device.GetInfo();
    std::cout << "  USB bcd " << std::hex << info.usb_version_ << "  revision bcd "
              << info.device_version_ << "  device class/subclass/protocol "
              << static_cast<int>(info.device_class_) << '/'
              << static_cast<int>(info.device_subclass_) << '/'
              << static_cast<int>(info.device_protocol_) << std::dec << '\n';
    if (info.configuration_count_ == 0) {
        const auto configurations = device.GetConfigurations();
        if (!configurations) {
            std::cout << "  " << configurations.GetError().GetDiagnostic() << '\n';
        } else {
            for (const auto& configuration : configurations.GetValue()) {
                PrintConfiguration(configuration);
            }
        }
        return;
    }
    for (unsigned int index = 0; index < info.configuration_count_; ++index) {
        const auto read = device.GetConfiguration(static_cast<std::uint8_t>(index));
        if (!read) {
            std::cout << "  Configuration index " << index << "  "
                      << read.GetError().GetDiagnostic() << '\n';
            continue;
        }
        PrintConfiguration(read.GetValue());
    }
}

/**
 * @brief Print one optional descriptor, escaping ASCII controls supplied by the device.
 * @param name Display label for the descriptor.
 * @param result Retrieved descriptor or individual error, if advertised.
 */
void PrintString(const char* name, const std::optional<Result<std::string>>& result) {
    if (!result) {
        return;
    }
    std::cout << "  " << name << "  ";
    if (!*result) {
        std::cout << result->GetError().GetDiagnostic() << '\n';
        return;
    }
    for (const char character : result->GetValue()) {
        const auto byte = static_cast<unsigned char>(character);
        if (byte < 0x20 || byte == 0x7f) {
            std::cout << "\\x" << std::hex << std::setfill('0') << std::setw(2)
                      << static_cast<int>(byte) << std::dec << std::setfill(' ');
        } else {
            std::cout << character;
        }
    }
    std::cout << '\n';
}

}  // namespace

/**
 * @brief List visible USB devices with optional configuration and string descriptors.
 * @param argc Number of command-line arguments.
 * @param argv Command line accepting --details and --strings.
 * @return Zero on success, one for a discovery error, or two for invalid arguments.
 */
int main(int argc, char* argv[]) {
    bool details = false;
    bool strings = false;
    for (int index = 1; index < argc; ++index) {
        const std::string_view argument(argv[index]);
        if (argument == "--details") {
            details = true;
        } else if (argument == "--strings") {
            strings = true;
        } else {
            std::cerr << "Usage: usb_list [--details] [--strings]\n";
            return argument == "--help" ? 0 : 2;
        }
    }

    auto devices = ListDevices();
    if (!devices) {
        std::cerr << devices.GetError().GetDiagnostic() << '\n';
        return 1;
    }
    for (const auto& device : devices.GetValue()) {
        PrintDevice(device.GetInfo());
        if (details) {
            PrintConfigurations(device);
        }
        if (strings) {
            const auto read = device.ReadStrings();
            if (read) {
                PrintString("Manufacturer", read.GetValue().manufacturer_);
                PrintString("Product", read.GetValue().product_);
                PrintString("Serial number", read.GetValue().serial_);
            } else {
                std::cout << "  " << read.GetError().GetDiagnostic() << '\n';
            }
        }
    }
    if (devices.GetValue().empty()) {
        std::cout << "No USB devices are visible.\n";
    }
    return 0;
}
