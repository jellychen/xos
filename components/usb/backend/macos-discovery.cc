/**
 * @file macos-discovery.cc
 * @brief Enumerates registry USB service entries and retrieves cached IOKit descriptors.
 */

#include "descriptor.h"
#include "discovery.h"
#include "macos-connection.h"

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <optional>

namespace XOS::Usb::Detail {
namespace {

/**
 * @brief Read a nonnegative USB registry property without opening the device.
 * @param properties Borrowed registry property dictionary.
 * @param key USB property name.
 * @return Numeric descriptor property, or an empty value.
 */
std::optional<std::uint32_t> ReadNumber(CFDictionaryRef properties, CFStringRef key) {
    const auto   value  = CFDictionaryGetValue(properties, key);
    std::int64_t number = 0;
    if (!value || CFGetTypeID(value) != CFNumberGetTypeID() ||
        !CFNumberGetValue(static_cast<CFNumberRef>(value), kCFNumberSInt64Type, &number) ||
        number < 0 || number > UINT32_MAX) {
        return std::nullopt;
    }
    return static_cast<std::uint32_t>(number);
}

/**
 * @brief Build a matching dictionary, letting IOKit filter VID and PID before enumeration.
 * @param filter Optional identifiers for a first-match scan.
 * @return Owned dictionary to transfer to IOServiceGetMatchingServices.
 */
CFMutableDictionaryRef MatchUsb(const DeviceFilter* filter) {
    auto matching = IOServiceMatching("IOUSBHostDevice");
    if (!matching || !filter) {
        return matching;
    }
    const auto vendor  = static_cast<int>(filter->vendor_id_);
    const auto product = static_cast<int>(filter->product_id_);
    const auto vid     = CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &vendor);
    const auto pid     = CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &product);
    if (vid && pid) {
        const void* keys[]     = {CFSTR("idVendor"), CFSTR("idProduct")};
        const void* values[]   = {vid, pid};
        const auto  properties = CFDictionaryCreate(
            kCFAllocatorDefault,
            keys,
            values,
            2,
            &kCFTypeDictionaryKeyCallBacks,
            &kCFTypeDictionaryValueCallBacks);
        if (properties) {
            CFDictionarySetValue(matching, CFSTR(kIOPropertyMatchKey), properties);
            CFRelease(properties);
        }
    }
    if (vid) {
        CFRelease(vid);
    }
    if (pid) {
        CFRelease(pid);
    }
    return matching;
}

/**
 * @brief Holds an IOKit device service beyond the lifetime of the enumeration iterator.
 */
class MacDevice final : public DeviceState {
public:

    /**
     * @brief Retain a device service for later opens.
     * @param service Borrowed IOKit service.
     */
    explicit MacDevice(io_service_t service) : service_(service) {
        IOObjectRetain(service_);
    }

    /**
     * @brief Release the retained IOKit service.
     */
    ~MacDevice() override {
        IOObjectRelease(service_);
    }

    /**
     * @brief Open the retained IOKit device.
     * @return Owning IOKit USB connection or a device error.
     */
    Result<std::unique_ptr<Connection>> Open() const override {
        return OpenMacDevice(service_);
    }

    /**
     * @brief Copy the configuration descriptor cached by the USB system driver.
     * @param index Zero-based configuration descriptor index.
     * @return Descriptor bytes or the IOKit read error.
     */
    Result<std::vector<std::uint8_t>> ConfigurationBytes(std::uint8_t index) const override {
        auto queried = QueryMacInterface<IOUSBDeviceInterface500>(
            service_, kIOUSBDeviceUserClientTypeID, kIOUSBDeviceInterfaceID500);
        if (!queried) {
            return Result<std::vector<std::uint8_t>>::Failure(queried.GetError());
        }
        const auto&                     device     = queried.GetValue();
        IOUSBConfigurationDescriptorPtr descriptor = nullptr;
        const auto                      code =
            (*device)->GetConfigurationDescriptorPtr(device.get(), index, &descriptor);
        if (code != kIOReturnSuccess || !descriptor) {
            return Result<std::vector<std::uint8_t>>::Failure(
                MacError(code, "Read USB configuration"));
        }
        const auto* bytes  = reinterpret_cast<const std::uint8_t*>(descriptor);
        const auto  length = ReadLittle16(bytes + 2);
        return Result<std::vector<std::uint8_t>>::Success(
            std::vector<std::uint8_t>(bytes, bytes + length));
    }

private:

    /**
     * @brief Retained IOUSBHostDevice service.
     */
    io_service_t service_;
};

/**
 * @brief Decode descriptors made available through the device registry.
 * @param properties Borrowed IOKit registry properties.
 * @return Cached metadata, or no value when USB identifiers are unavailable.
 */
std::optional<DeviceInfo> ReadInfo(CFDictionaryRef properties) {
    const auto vendor  = ReadNumber(properties, CFSTR("idVendor"));
    const auto product = ReadNumber(properties, CFSTR("idProduct"));
    if (!vendor || !product || *vendor > 65535 || *product > 65535) {
        return std::nullopt;
    }
    const auto field    = [&](CFStringRef key) { return ReadNumber(properties, key).value_or(0); };
    const auto location = field(CFSTR("locationID"));
    const auto speed    = ReadNumber(properties, CFSTR("Device Speed"));
    DeviceInfo info{
        .vendor_id_      = static_cast<std::uint16_t>(*vendor),
        .product_id_     = static_cast<std::uint16_t>(*product),
        .device_version_ = static_cast<std::uint16_t>(field(CFSTR("bcdDevice"))),
        .usb_version_    = static_cast<std::uint16_t>(field(CFSTR("bcdUSB"))),
        .bus_            = static_cast<std::uint8_t>(location >> 24),
        .address_        = static_cast<std::uint8_t>(field(CFSTR("USB Address"))),
        .speed_          = speed && *speed < 6 ? static_cast<Speed>(*speed + 1) : Speed::UNKNOWN,
        .control_packet_size_ = static_cast<std::uint8_t>(field(CFSTR("bMaxPacketSize0"))),
        .device_class_        = static_cast<std::uint8_t>(field(CFSTR("bDeviceClass"))),
        .device_subclass_     = static_cast<std::uint8_t>(field(CFSTR("bDeviceSubClass"))),
        .device_protocol_     = static_cast<std::uint8_t>(field(CFSTR("bDeviceProtocol"))),
        .configuration_count_ = static_cast<std::uint8_t>(field(CFSTR("bNumConfigurations"))),
        .manufacturer_index_  = static_cast<std::uint8_t>(field(CFSTR("iManufacturer"))),
        .product_index_       = static_cast<std::uint8_t>(field(CFSTR("iProduct"))),
        .serial_index_        = static_cast<std::uint8_t>(field(CFSTR("iSerialNumber"))),
    };
    for (int shift = 20; shift >= 0; shift -= 4) {
        const auto port = static_cast<std::uint8_t>((location >> shift) & 0x0f);
        if (port == 0) {
            break;
        }
        info.port_path_[info.port_depth_++] = port;
    }
    return info;
}

}  // namespace

/**
 * @brief Report that IOKit USB host support is built.
 * @return True.
 */
bool HasNativeBackend() noexcept {
    return true;
}

/**
 * @brief Enumerate IOKit USB services without opening device interfaces.
 * @param filter Optional VID and PID restriction.
 * @param complete Optional output indicating whether enumeration completed without skipped records.
 * @return Visible devices or the IOKit discovery error.
 */
Result<std::vector<Device>> Scan(const DeviceFilter* filter, bool* complete) {
    if (complete) {
        *complete = true;
    }

    auto matching = MatchUsb(filter);
    if (!matching) {
        return Result<std::vector<Device>>::Failure({ErrorCode::OUT_OF_MEMORY, "List USB devices"});
    }
    io_iterator_t iterator = IO_OBJECT_NULL;
    const auto    code     = IOServiceGetMatchingServices(kIOMainPortDefault, matching, &iterator);
    if (code != kIOReturnSuccess) {
        return Result<std::vector<Device>>::Failure(MacError(code, "List USB devices"));
    }
    std::vector<Device> devices;
    try {
        while (const auto service = IOIteratorNext(iterator)) {
            CFMutableDictionaryRef raw = nullptr;
            const auto             status =
                IORegistryEntryCreateCFProperties(service, &raw, kCFAllocatorDefault, 0);
            const std::
                unique_ptr<std::remove_pointer_t<CFMutableDictionaryRef>, decltype(&CFRelease)>
                       properties(raw, &CFRelease);
            const auto info = status == kIOReturnSuccess && properties ? ReadInfo(properties.get())
                                                                       : std::nullopt;
            if (!info && complete) {
                // A transient registry lookup failure must not become a retained inventory.
                *complete = false;
            }
            if (!info || (filter && !filter->Matches(info->vendor_id_, info->product_id_))) {
                IOObjectRelease(service);
                continue;
            }
            std::shared_ptr<MacDevice> retained;
            try {
                retained = std::make_shared<MacDevice>(service);
            } catch (...) {
                IOObjectRelease(service);
                throw;
            }
            IOObjectRelease(service);
            devices.push_back(DeviceState::Make(*info, std::move(retained)));
            if (filter) {
                break;
            }
        }
    } catch (...) {
        IOObjectRelease(iterator);
        throw;
    }
    IOObjectRelease(iterator);
    return Result<std::vector<Device>>::Success(std::move(devices));
}

/**
 * @brief Report that descriptor adoption is not an IOKit USB operation.
 * @param value Unused descriptor.
 * @return An unsupported operation.
 */
Result<std::unique_ptr<Connection>> Wrap([[maybe_unused]] std::intptr_t value) {
    return Result<std::unique_ptr<Connection>>::Failure(
        {ErrorCode::UNSUPPORTED, "Open USB system descriptor"});
}

}  // namespace XOS::Usb::Detail
