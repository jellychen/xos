/**
 * @file keychain.cc
 * @brief Isolated generic-password records for macOS protected files.
 */

#include "../platform.h"

#include "../../fs/key-store.h"

#include <cerrno>
#include <new>
#include <utility>

#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>

#ifdef STRATA_HAS_OPENSSL
namespace XOS::Strata::Platform {

namespace {

/**
 * @brief Retains only a service name. The login Keychain owns each secret.
 */
class Keychain final {
public:

    /**
     * @brief Use a distinct Keychain service for this trusted volume.
     * @param scope Stable unique name dedicated to this volume.
     */
    explicit Keychain(const std::string& scope) : service_("XOS.Strata." + scope) {
    }

    /**
     * @brief Install a unique secret without replacing an existing record.
     * @param id Opaque external key identifier.
     * @param key Secret bytes owned by the caller.
     * @return Zero on success or a positive errno.
     */
    int Create(const std::string& id, const Secret& key) noexcept {
        return Request(id, &key, nullptr);
    }

    /**
     * @brief Copy an existing secret from the trusted provider.
     * @param id Opaque external key identifier.
     * @param key Receives the requested secret without transferring vault ownership.
     * @return Zero on success or a positive errno.
     */
    int Load(const std::string& id, Secret& key) noexcept {
        return Request(id, nullptr, &key);
    }

    /**
     * @brief Permanently retire the identified external secret.
     * @param id Opaque external key identifier.
     * @return Zero on success or a positive errno.
     */
    int Destroy(const std::string& id) noexcept {
        return Request(id, nullptr, nullptr);
    }

private:

    /**
     * @brief Perform exactly one Keychain operation and release all Core Foundation objects.
     * @param id Opaque external key identifier.
     * @param input Secret to insert, or null for read or removal.
     * @param output Receives the requested key, null to insert or delete.
     * @return Zero on success or a positive errno.
     */
    int Request(const std::string& id, const Secret* input, Secret* output) noexcept {
        if (id.size() != 64 || id.find_first_not_of("0123456789abcdef") != id.npos) {
            return EINVAL;
        }

        /*
         * Restrict every query to this service and the exact generated account name.
         */
        auto service = CFStringCreateWithCString(nullptr, service_.c_str(), kCFStringEncodingUTF8);
        auto account = CFStringCreateWithCString(nullptr, id.c_str(), kCFStringEncodingASCII);
        auto query   = CFDictionaryCreateMutable(
            nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);

        /*
         * Keep allocation failure as the default until all query inputs are owned.
         */
        OSStatus status = errSecAllocate;
        if (service && account && query) {
            CFDictionarySetValue(query, kSecClass, kSecClassGenericPassword);
            CFDictionarySetValue(query, kSecAttrService, service);
            CFDictionarySetValue(query, kSecAttrAccount, account);
            CFDictionarySetValue(query, kSecAttrSynchronizable, kCFBooleanFalse);

            if (input) {
                /*
                 * Copy only key material of the expected fixed length.
                 */
                auto data = CFDataCreate(nullptr, input->data(), input->size());
                if (data) {
                    CFDictionarySetValue(query, kSecValueData, data);
                    status = SecItemAdd(query, nullptr);
                    CFRelease(data);
                }
            } else if (output) {
                CFDictionarySetValue(query, kSecReturnData, kCFBooleanTrue);

                /*
                 * Release the returned Keychain object even on a type or size mismatch.
                 */
                CFTypeRef value = nullptr;
                status          = SecItemCopyMatching(query, &value);

                if (status == errSecSuccess) {
                    /*
                     * Copy only key material of the expected fixed length.
                     */
                    auto data = static_cast<CFDataRef>(value);
                    if (!data || CFGetTypeID(data) != CFDataGetTypeID() ||
                        CFDataGetLength(data) != static_cast<CFIndex>(output->size())) {
                        status = errSecDecode;
                    } else {
                        CFDataGetBytes(data, CFRangeMake(0, output->size()), output->data());
                    }
                }

                if (value) {
                    CFRelease(value);
                }
            } else {
                status = SecItemDelete(query);
            }
        }

        if (service) {
            CFRelease(service);
        }

        if (account) {
            CFRelease(account);
        }

        if (query) {
            CFRelease(query);
        }

        switch (status) {
        case errSecSuccess:       return 0;
        case errSecAllocate:      return ENOMEM;
        case errSecDuplicateItem: return EEXIST;
        case errSecItemNotFound:  return ENOENT;
        default:                  return EACCES;
        }
    }

    /**
     * @brief Keychain service dedicated to a trusted volume scope.
     */
    std::string service_;
};

}

/**
 * @brief Open a scoped native secret provider when available.
 * @param scope Stable unique name dedicated to this volume.
 * @return Owned provider to delete after closing the volume, or null with errno set.
 */
KeyStore* OpenKeyStore(const std::string& scope) {
    if (scope.empty() || scope.find('\0') != scope.npos) {
        errno = EINVAL;
        return {};
    }

    auto vault = new (std::nothrow) Keychain(scope);
    auto store = vault ? new (std::nothrow) KeyStore(vault, true) : nullptr;
    if (!store) {
        delete vault;
        errno = ENOMEM;
    }
    return store;
}

}
#endif
