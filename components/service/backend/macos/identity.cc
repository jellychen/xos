/**
 * @file identity.cc
 * @brief Imports an in-memory PKCS#12 identity and certificate chain.
 */

#include "identity.h"

#include "../../../../common/functional/scope-exit.h"

#include <fstream>

#include <Security/Security.h>

namespace XOS::Service::Detail {

/**
 * @brief Load the specified identity without writing to the system keychain.
 * @param options PKCS#12 bundle path and its password.
 * @param error Receives a platform or credential error.
 * @return Owned identity array on success.
 */
CFArrayRef LoadAppleIdentity(const TlsOptions& options, std::error_code& error) {
    if (__builtin_available(macOS 15, iOS 18, tvOS 18, watchOS 11, visionOS 2, *)) {
        std::ifstream file(options.identity_, std::ios::binary | std::ios::ate);
        const auto    size = file.tellg();
        if (size <= 0 || size > 4 * 1024 * 1024) {
            error = std::make_error_code(std::errc::io_error);
            return nullptr;
        }
        std::string bytes(static_cast<std::size_t>(size), '\0');
        file.seekg(0);
        if (!file.read(bytes.data(), static_cast<std::streamsize>(bytes.size()))) {
            error = std::make_error_code(std::errc::io_error);
            return nullptr;
        }

        const auto source = CFDataCreateWithBytesNoCopy(
            nullptr, reinterpret_cast<const UInt8*>(bytes.data()), bytes.size(), kCFAllocatorNull);
        const auto pass = CFStringCreateWithBytes(
            nullptr,
            reinterpret_cast<const UInt8*>(options.password_.data()),
            options.password_.size(),
            kCFStringEncodingUTF8,
            false);
        Common::ScopeExit releaseInputs([&]() noexcept {
            if (source != nullptr) {
                CFRelease(source);
            }
            if (pass != nullptr) {
                CFRelease(pass);
            }
        });
        if (source == nullptr || pass == nullptr) {
            error = std::make_error_code(std::errc::invalid_argument);
            return nullptr;
        }
        const void* keys[]{kSecImportExportPassphrase, kSecImportToMemoryOnly};
        const void* values[]{pass, kCFBooleanTrue};
        const auto  settings = CFDictionaryCreate(
            nullptr,
            keys,
            values,
            2,
            &kCFTypeDictionaryKeyCallBacks,
            &kCFTypeDictionaryValueCallBacks);
        if (settings == nullptr) {
            error = std::make_error_code(std::errc::not_enough_memory);
            return nullptr;
        }
        CFArrayRef items  = nullptr;
        const auto status = SecPKCS12Import(source, settings, &items);
        CFRelease(settings);
        Common::ScopeExit releaseItems([&]() noexcept {
            if (items != nullptr) {
                CFRelease(items);
            }
        });
        if (status != errSecSuccess || items == nullptr || CFArrayGetCount(items) != 1) {
            error = std::make_error_code(std::errc::invalid_argument);
            return nullptr;
        }

        const auto item     = static_cast<CFDictionaryRef>(CFArrayGetValueAtIndex(items, 0));
        const auto identity = CFDictionaryGetValue(item, kSecImportItemIdentity);
        const auto chain =
            static_cast<CFArrayRef>(CFDictionaryGetValue(item, kSecImportItemCertChain));
        if (identity == nullptr) {
            error = std::make_error_code(std::errc::invalid_argument);
            return nullptr;
        }
        const auto credentials = CFArrayCreateMutable(nullptr, 0, &kCFTypeArrayCallBacks);
        if (credentials == nullptr) {
            error = std::make_error_code(std::errc::not_enough_memory);
            return nullptr;
        }
        Common::ScopeExit releaseCredentials([&]() noexcept { CFRelease(credentials); });
        CFArrayAppendValue(credentials, identity);
        if (chain != nullptr && CFArrayGetCount(chain) > 1) {
            CFArrayAppendArray(credentials, chain, CFRangeMake(1, CFArrayGetCount(chain) - 1));
        }
        releaseCredentials.Release();
        return credentials;
    }
    error = std::make_error_code(std::errc::operation_not_supported);
    return nullptr;
}

}  // namespace XOS::Service::Detail
