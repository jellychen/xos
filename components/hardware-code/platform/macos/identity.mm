/**
 * @file identity.mm
 * @brief Binds macOS enrollment to the platform and writable startup volume.
 */

#include "../../identity.h"

#include <cstring>

#import <CoreFoundation/CoreFoundation.h>
#import <IOKit/IOKitLib.h>
#include <sys/attr.h>
#include <unistd.h>

namespace XOS::HardwareCode {

/**
 * @brief Reads the hardware UUID and data volume UUID without shell commands.
 * @param product Permanent product namespace.
 * @param hash Synchronous SHA-256 provider.
 * @return Owned code or no value when either identity is inaccessible.
 */
std::optional<Code> Read(std::string_view product, Hash& hash) noexcept {
    /*
     * Matching consumes the dictionary. Release the service immediately after the lookup.
     */
    const auto service =
        IOServiceGetMatchingService(0, IOServiceMatching("IOPlatformExpertDevice"));
    if (!service) {
        return {};
    }

    /*
     * The copied property outlives the service and must be released even on a type mismatch.
     */
    const auto property =
        IORegistryEntryCreateCFProperty(service, CFSTR("IOPlatformUUID"), nullptr, 0);
    IOObjectRelease(service);
    if (!property) {
        return {};
    }

    /*
     * Require a complete UUID string before decoding the canonical bytes.
     */
    char       text[37]{};
    const bool valid =
        CFGetTypeID(property) == CFStringGetTypeID() &&
        CFStringGetCString(
            static_cast<CFStringRef>(property), text, sizeof(text), kCFStringEncodingASCII);
    CFRelease(property);
    if (!valid) {
        return {};
    }

    /*
     * The data volume survives sealed system snapshot updates. The first word is length.
     */
    const auto device = Detail::ParseId(text);
    attrlist   attributes{};
    attributes.bitmapcount = ATTR_BIT_MAP_COUNT;
    attributes.volattr     = ATTR_VOL_INFO | ATTR_VOL_UUID;
    std::array<std::uint32_t, 5> buffer{};
    if (!device ||
        getattrlist("/System/Volumes/Data", &attributes, buffer.data(), sizeof(buffer), 0) != 0 ||
        buffer[0] != sizeof(buffer)) {
        return {};
    }

    /*
     * Exclude the length word from the installation identity.
     */
    Identifier installation;
    std::memcpy(installation.data(), buffer.data() + 1, installation.size());
    return Derive(product, *device, installation, hash);
}
}
