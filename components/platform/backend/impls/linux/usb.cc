/**
 * @file usb.cc
 * @brief Reads host USB device descriptors from the Linux sysfs inventory.
 */

#include "../../backend-internal.h"
#include "../../peripheral-native.h"

#include <charconv>
#include <fstream>

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Reads one USB numeric descriptor exported by the kernel.
 * @param path Descriptor path underneath the USB device entry.
 * @return The hexadecimal ID, or an empty value when it is unavailable.
 */
std::optional<std::uint16_t> UsbId(const std::filesystem::path& path) {
    std::string text;
    std::getline(std::ifstream(path), text);
    std::uint16_t id        = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), id, 16);
    return error == std::errc{} && end == text.data() + text.size()
               ? std::optional<std::uint16_t>(id)
               : std::nullopt;
}

}  // namespace

/**
 * @brief Lists USB devices rather than alternate interfaces or root controllers.
 * @return Device addresses and descriptors, or an error scanning sysfs.
 */
Result<UsbStatus> ReadNativeUsbStatus() {
    std::error_code                     error;
    std::filesystem::directory_iterator entry("/sys/bus/usb/devices", error), end;
    UsbStatus                           status;
    if (error == std::errc::no_such_file_or_directory) {
        return status;
    }
    for (; !error && entry != end; entry.increment(error)) {
        const auto path = entry->path();
        auto       name = path.filename().native();
        if (name.starts_with("usb") || name.find(':') != std::string::npos) {
            continue;
        }
        const auto vendor  = UsbId(path / "idVendor");
        const auto product = UsbId(path / "idProduct");
        if (!vendor && !product) {
            continue;
        }
        std::string address;
        // Include the bus address so replacing a device in the same port is observable.
        std::getline(std::ifstream(path / "devnum"), address);
        if (!address.empty()) {
            name += "/" + address;
        }
        status.devices_.push_back({std::move(name), vendor, product});
    }
    return error ? Result<UsbStatus>(FileError(error)) : Result<UsbStatus>(std::move(status));
}

}  // namespace XOS::Platform::Internal
