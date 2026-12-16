/**
 * @file identity.mm
 * @brief Stores a device-local enrollment token in the Apple application keychain.
 */

#include "../../identity.h"

#import <Foundation/Foundation.h>
#import <Security/Security.h>

namespace XOS::HardwareCode {

/**
 * @brief Loads or enrolls one non-migrating token per application.
 * @param product Permanent product namespace.
 * @param hash Borrowed synchronous digest provider.
 * @return Installation request or no value when the keychain is inaccessible.
 */
std::optional<Code> Read(std::string_view product, Hash& hash) noexcept {
    @autoreleasepool {
        /*
         * The system scopes access to the signing team's default keychain access group.
         */
        NSDictionary* query = @{
            (__bridge id)kSecClass : (__bridge id)kSecClassGenericPassword,
            (__bridge id)kSecAttrService : @"XOS.HardwareCode.v1",
            (__bridge id)kSecAttrAccount : @"installation",
            (__bridge id)kSecReturnData : @YES
        };
        CFTypeRef  result = nullptr;
        OSStatus   status = SecItemCopyMatching((__bridge CFDictionaryRef)query, &result);
        Identifier seed{};
        if (status == errSecItemNotFound) {
            /*
             * Add only on absence. A locked keychain must never rotate the identity.
             */
            if (SecRandomCopyBytes(kSecRandomDefault, seed.size(), seed.data()) != errSecSuccess) {
                return {};
            }

            /*
             * Device-only accessibility prevents migration through a backup restore.
             */
            NSMutableDictionary* item = [query mutableCopy];
            [item removeObjectForKey:(__bridge id)kSecReturnData];
            item[(__bridge id)kSecAttrAccessible] =
                (__bridge id)kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly;
            item[(__bridge id)kSecValueData] = [NSData dataWithBytes:seed.data()
                                                              length:seed.size()];
            status                           = SecItemAdd((__bridge CFDictionaryRef)item, nullptr);
            if (status == errSecSuccess) {
                return Detail::FromInstallation(product, seed, hash);
            }
            if (status == errSecDuplicateItem) {
                status = SecItemCopyMatching((__bridge CFDictionaryRef)query, &result);
            }
        }

        /*
         * Transfer ownership even if a malformed record must be rejected.
         */
        NSData* data = CFBridgingRelease(result);
        if (status != errSecSuccess || ![data isKindOfClass:[NSData class]] ||
            data.length != seed.size()) {
            return {};
        }
        [data getBytes:seed.data() length:seed.size()];
        return Detail::FromInstallation(product, seed, hash);
    }
}
}
