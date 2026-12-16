/**
 * @file device-key.mm
 * @brief Signs a fresh possession challenge with a device-only Secure Enclave key.
 */

#include "../../device-key.h"

#import <Foundation/Foundation.h>
#import <Security/Security.h>

namespace XOS::HardwareCode::Detail {
namespace {

/**
 * @brief Retrieves a tagged private key or creates it on explicit enrollment.
 * @param scope SHA-256 product identifier.
 * @param enroll Allow creation only when the keychain reports absence.
 * @return ARC-owned private key object for this call or nil on failure.
 */
[[nodiscard]] id Open(const Code& scope, bool enroll) noexcept {
    /*
     * The query constrains the token as well as the application tag. A software key
     * with the same tag must never satisfy this lookup.
     */
    NSMutableData* tag = [[@"XOS.H2." dataUsingEncoding:NSUTF8StringEncoding] mutableCopy];
    [tag appendBytes:scope.data() length:scope.size()];
    NSDictionary* query = @{
        (__bridge id)kSecClass : (__bridge id)kSecClassKey,
        (__bridge id)kSecAttrKeyClass : (__bridge id)kSecAttrKeyClassPrivate,
        (__bridge id)kSecAttrKeyType : (__bridge id)kSecAttrKeyTypeECSECPrimeRandom,
        (__bridge id)kSecAttrTokenID : (__bridge id)kSecAttrTokenIDSecureEnclave,
        (__bridge id)kSecAttrApplicationTag : tag,
        (__bridge id)kSecReturnRef : @YES
    };
    CFTypeRef  result = nullptr;
    const auto status = SecItemCopyMatching((__bridge CFDictionaryRef)query, &result);
    if (status == errSecSuccess) {
        return CFBridgingRelease(result);
    }
    if (!enroll || status != errSecItemNotFound) {
        return nil;
    }

    /*
     * Require private-key usage and forbid backup migration. No biometric prompt is
     * requested during unattended startup validation.
     */
    id access = CFBridgingRelease(SecAccessControlCreateWithFlags(
        nullptr,
        kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly,
        kSecAccessControlPrivateKeyUsage,
        nullptr));
    if (!access) {
        return nil;
    }

    /*
     * Secure Enclave P-256 keys remain inside the token for their full lifetime.
     */
    NSDictionary* attributes = @{
        (__bridge id)kSecAttrKeyType : (__bridge id)kSecAttrKeyTypeECSECPrimeRandom,
        (__bridge id)kSecAttrKeySizeInBits : @256,
        (__bridge id)kSecAttrTokenID : (__bridge id)kSecAttrTokenIDSecureEnclave,
        (__bridge id)kSecPrivateKeyAttrs : @{
                                             (__bridge id)kSecAttrIsPermanent : @YES,
                                             (__bridge id)kSecAttrApplicationTag : tag,
                                             (__bridge id)kSecAttrAccessControl : access
        }
    };
    return CFBridgingRelease(SecKeyCreateRandomKey((__bridge CFDictionaryRef)attributes, nullptr));
}
}

/**
 * @brief Checks the token identity and verifies a signature with its public key.
 * @param scope Product digest used as a keychain namespace.
 * @param enroll Whether the caller allows creation of a missing enclave key.
 * @return Public key fingerprint only after a valid fresh challenge.
 */
std::optional<Code> ProveKey(const Code& scope, bool enroll) noexcept {
    @autoreleasepool {
        /*
         * Hold the ARC owners through the last borrowed Security framework call.
         */
        __attribute__((objc_precise_lifetime)) id owner = Open(scope, enroll);
        if (!owner) {
            return {};
        }

        /*
         * Confirm the key actually belongs to the requested hardware token.
         */
        SecKeyRef     key        = (__bridge SecKeyRef)owner;
        NSDictionary* attributes = CFBridgingRelease(SecKeyCopyAttributes(key));
        if (![attributes[(__bridge id)kSecAttrTokenID]
                isEqual:(__bridge id)kSecAttrTokenIDSecureEnclave]) {
            return {};
        }

        /*
         * Challenge bytes are generated locally and never accepted from a license file.
         */
        __attribute__((objc_precise_lifetime)) id publicOwner =
            CFBridgingRelease(SecKeyCopyPublicKey(key));
        Code challenge{};
        if (!publicOwner ||
            SecRandomCopyBytes(kSecRandomDefault, challenge.size(), challenge.data()) !=
                errSecSuccess) {
            return {};
        }

        /*
         * Verify the proof with exactly the key whose public representation is hashed.
         */
        SecKeyRef  publicKey = (__bridge SecKeyRef)publicOwner;
        NSData*    message   = [NSData dataWithBytes:challenge.data() length:challenge.size()];
        const auto algorithm = kSecKeyAlgorithmECDSASignatureDigestX962SHA256;
        NSData*    signature = CFBridgingRelease(
            SecKeyCreateSignature(key, algorithm, (__bridge CFDataRef)message, nullptr));
        if (!signature || !SecKeyVerifySignature(
                              publicKey,
                              algorithm,
                              (__bridge CFDataRef)message,
                              (__bridge CFDataRef)signature,
                              nullptr)) {
            return {};
        }

        /*
         * P-256 public representation is an uncompressed point of exactly 65 bytes.
         */
        NSData* bytes = CFBridgingRelease(SecKeyCopyExternalRepresentation(publicKey, nullptr));
        Code    fingerprint{};
        if (bytes.length != 65 ||
            !ComputeSha256({static_cast<const std::uint8_t*>(bytes.bytes), 65}, fingerprint)) {
            return {};
        }
        return fingerprint;
    }
}
}
