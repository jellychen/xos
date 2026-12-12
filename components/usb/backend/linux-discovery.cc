/**
 * @file linux-discovery.cc
 * @brief Enumerates Linux USB devices without opening privileged usbfs nodes.
 */

#include "descriptor.h"
#include "discovery.h"
#include "linux-connection.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <cstdio>
#include <fcntl.h>
#include <filesystem>
#include <string>
#include <string_view>
#include <unistd.h>

namespace XOS::Usb::Detail {
namespace {

namespace Files = std::filesystem;

/**
 * @brief Read a small sysfs attribute into caller-provided storage.
 * @param path Path to the attribute exposed by usbcore.
 * @param bytes Destination storage.
 * @return Byte count or an errno-derived failure.
 */
Result<std::size_t> ReadAttribute(const char* path, std::span<std::uint8_t> bytes) {
    const int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return Result<std::size_t>::Failure(LinuxError(errno, "Read USB sysfs attribute"));
    }
    const auto size = read(fd, bytes.data(), bytes.size());
    const int  code = errno;
    close(fd);
    if (size < 0) {
        return Result<std::size_t>::Failure(LinuxError(code, "Read USB sysfs attribute"));
    }
    return Result<std::size_t>::Success(static_cast<std::size_t>(size));
}

/**
 * @brief Read a decimal sysfs attribute, allowing a suffix such as a fractional rate.
 * @param path Path to a numerical attribute.
 * @return Decimal integer or zero when unavailable.
 */
unsigned int ReadNumber(const char* path) {
    std::array<std::uint8_t, 24> bytes{};
    const auto                   size = ReadAttribute(path, bytes);
    if (!size) {
        return 0;
    }
    unsigned int result = 0;
    const auto*  text   = reinterpret_cast<const char*>(bytes.data());
    std::from_chars(text, text + size.GetValue(), result);
    return result;
}

/**
 * @brief Convert a decimal USB speed in megabits per second.
 * @param rate Reported sysfs speed. 1 stands for the integral part of 1.5 Mbit/s.
 * @return Portable signaling speed.
 */
Speed DecodeSpeed(unsigned int rate) {
    switch (rate) {
    case 1:     return Speed::LOW;
    case 12:    return Speed::FULL;
    case 480:   return Speed::HIGH;
    case 5000:  return Speed::SUPER;
    case 10000: return Speed::SUPER_PLUS;
    case 20000: return Speed::SUPER_PLUS_X2;
    default:    return Speed::UNKNOWN;
    }
}

/**
 * @brief Owns the sysfs path and usbfs address of a visible device.
 */
class LinuxDevice final : public DeviceState {
public:

    /**
     * @brief Preserve topology and identity for use after enumeration.
     * @param path Device directory in sysfs.
     * @param info USB descriptor and address snapshot.
     */
    LinuxDevice(const Files::path& path, const DeviceInfo& info) : path_(path), info_(info) {
    }

    /**
     * @brief Open the matching usbfs device file and check that its wire identity still matches.
     * @return OS connection or a permission, disconnect, or open error.
     */
    Result<std::unique_ptr<Connection>> Open() const override {
        std::array<char, 32> node{};
        std::snprintf(
            node.data(),
            node.size(),
            "/dev/bus/usb/%03u/%03u",
            static_cast<unsigned int>(info_.bus_),
            static_cast<unsigned int>(info_.address_));
        const int fd = open(node.data(), O_RDWR | O_CLOEXEC);
        if (fd < 0) {
            return Result<std::unique_ptr<Connection>>::Failure(
                LinuxError(errno, "Open USB device"));
        }
        std::array<std::uint8_t, 18> descriptor{};
        const auto                   length = pread(fd, descriptor.data(), descriptor.size(), 0);
        const auto                   current =
            length == static_cast<ssize_t>(descriptor.size())
                                  ? ParseDevice(descriptor)
                                  : Result<DeviceInfo>::Failure({ErrorCode::DISCONNECTED, "Open USB device"});
        if (!current || current.GetValue().vendor_id_ != info_.vendor_id_ ||
            current.GetValue().product_id_ != info_.product_id_) {
            close(fd);
            return Result<std::unique_ptr<Connection>>::Failure(
                {ErrorCode::DISCONNECTED, "Open USB device"});
        }
        return Result<std::unique_ptr<Connection>>::Success(AdoptLinuxDescriptor(fd));
    }

    /**
     * @brief Retrieve a configuration from sysfs without opening or claiming the USB device.
     * @param index Zero-based USB configuration descriptor index.
     * @return Wire bytes for the selected configuration or a descriptor error.
     */
    Result<std::vector<std::uint8_t>> ConfigurationBytes(std::uint8_t index) const override {
        using Bytes = Result<std::vector<std::uint8_t>>;
        constexpr Error kMalformed{ErrorCode::IO, "Read USB configuration descriptor"};
        const auto      descriptors = path_ / "descriptors";
        const int       fd          = open(descriptors.c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0) {
            return Bytes::Failure(LinuxError(errno, "Read USB descriptors"));
        }

        // The sysfs attribute is seekable. Read only the headers of preceding configurations.
        const auto closeFile = [](const int* opened) { close(*opened); };
        const std::unique_ptr<const int, decltype(closeFile)> owner(&fd, closeFile);
        off_t                                                 offset = 18;
        for (unsigned int current = 0; current <= index; ++current) {
            std::array<std::uint8_t, 9> header{};
            const auto                  size = pread(fd, header.data(), header.size(), offset);
            if (size < 0) {
                return Bytes::Failure(LinuxError(errno, "Read USB descriptors"));
            }
            if (size != static_cast<ssize_t>(header.size()) || header[0] < 9 || header[1] != 2) {
                return Bytes::Failure(kMalformed);
            }
            const auto length = ReadLittle16(header.data() + 2);
            if (length < header[0]) {
                return Bytes::Failure(kMalformed);
            }
            if (current != index) {
                offset += length;
                continue;
            }

            std::vector<std::uint8_t> data(length);
            std::copy(header.begin(), header.end(), data.begin());
            // Sysfs can return one page at a time for a large descriptor.
            std::size_t readBytes = header.size();
            while (readBytes < data.size()) {
                const auto remaining = data.size() - readBytes;
                const auto count     = pread(
                    fd, data.data() + readBytes, remaining, offset + static_cast<off_t>(readBytes));
                if (count < 0 && errno == EINTR) {
                    continue;
                }
                if (count <= 0) {
                    return Bytes::Failure(
                        count < 0 ? LinuxError(errno, "Read USB descriptors") : kMalformed);
                }
                readBytes += static_cast<std::size_t>(count);
            }
            return Bytes::Success(std::move(data));
        }
        return Bytes::Failure({ErrorCode::NOT_FOUND, "Read USB configuration descriptor"});
    }

private:

    /**
     * @brief sysfs directory representing the original physical connection.
     */
    Files::path path_;

    /**
     * @brief USB descriptor and bus address captured during discovery.
     */
    DeviceInfo info_;
};

}  // namespace

/**
 * @brief Report that Linux USB host support is built.
 * @return True.
 */
bool HasNativeBackend() noexcept {
    return true;
}

/**
 * @brief Read descriptors from sysfs and stop on the first match when filtered.
 * @param output Caller-owned result storage.
 * @param filter Optional vendor and product filter.
 * @param complete Optional output indicating whether enumeration completed without skipped records.
 * @return Success or the platform discovery error.
 */
Result<void> Scan(DiscoveryOutput output, const DeviceFilter* filter, bool* complete) {
    if (complete) {
        *complete = true;
    }

    std::error_code           code;
    Files::directory_iterator current("/sys/bus/usb/devices", code);
    if (code) {
        if (code == std::errc::no_such_file_or_directory || code == std::errc::not_a_directory) {
            return Result<void>::Failure({ErrorCode::UNSUPPORTED, "List USB devices"});
        }
        return Result<void>::Failure(LinuxError(code.value(), "List USB devices"));
    }
    // Reuse one path buffer for the attributes of all devices in this scan.
    std::string attributePath;
    for (const Files::directory_iterator end; current != end; current.increment(code)) {
        const auto&            path = current->path();
        const std::string_view entry(path.native());
        const auto             name = entry.substr(entry.find_last_of('/') + 1);
        // USB interfaces use a colon before the configuration and interface numbers.
        if (name.find(':') != std::string_view::npos) {
            continue;
        }
        attributePath.assign(entry);
        attributePath.push_back('/');
        const auto prefix = attributePath.size();
        attributePath.append("descriptors");
        std::array<std::uint8_t, 18> descriptor{};
        const auto                   length = ReadAttribute(attributePath.c_str(), descriptor);
        if (!length || length.GetValue() != descriptor.size()) {
            continue;
        }
        auto parsed = ParseDevice(descriptor);
        if (!parsed) {
            continue;
        }
        auto& info = parsed.GetValue();
        if (filter && !filter->Matches(info.vendor_id_, info.product_id_)) {
            continue;
        }
        attributePath.replace(prefix, std::string::npos, "busnum");
        const auto bus = ReadNumber(attributePath.c_str());
        attributePath.replace(prefix, std::string::npos, "devnum");
        const auto address = ReadNumber(attributePath.c_str());
        if (bus == 0 || bus > 255 || address == 0 || address > 255) {
            continue;
        }
        info.bus_     = static_cast<std::uint8_t>(bus);
        info.address_ = static_cast<std::uint8_t>(address);
        attributePath.replace(prefix, std::string::npos, "speed");
        info.speed_          = DecodeSpeed(ReadNumber(attributePath.c_str()));
        const auto separator = name.find('-');
        if (separator != std::string_view::npos) {
            const char* position = name.data() + separator + 1;
            const char* end      = name.data() + name.size();
            while (position < end && info.port_depth_ < info.port_path_.size()) {
                unsigned int port       = 0;
                const auto   parsedPort = std::from_chars(position, end, port);
                if (parsedPort.ec != std::errc{} || port == 0 || port > 255) {
                    break;
                }
                info.port_path_[info.port_depth_++] = static_cast<std::uint8_t>(port);
                if (parsedPort.ptr == end || *parsedPort.ptr != '.') {
                    break;
                }
                position = parsedPort.ptr + 1;
            }
        }
        output.Add(DeviceState::Make(info, std::make_shared<LinuxDevice>(path, info)));
        if (filter) {
            break;
        }
    }
    if (code) {
        return Result<void>::Failure(LinuxError(code.value(), "List USB devices"));
    }
    return Result<void>::Success();
}

}  // namespace XOS::Usb::Detail
