/**
 * @file device-key.cc
 * @brief Proves possession of a persistent TPM-backed Windows CNG signing key.
 */

#include "../../device-key.h"

#include <windows.h>
#include <bcrypt.h>
#include <ncrypt.h>

namespace XOS::HardwareCode::Detail {
namespace {

/**
 * @brief Owns the CNG handles for one independent challenge.
 */
struct Handles {
    /**
     * @brief Platform provider and its per-user product key, released in reverse order.
     */
    NCRYPT_PROV_HANDLE provider_ = 0;
    NCRYPT_KEY_HANDLE  key_      = 0;

    /**
     * @brief Releases handles without deleting a persisted activation key.
     */
    ~Handles() {
        if (key_) {
            NCryptFreeObject(key_);
        }
        if (provider_) {
            NCryptFreeObject(provider_);
        }
    }
};

/**
 * @brief Opens only the platform provider and never overwrites a user key.
 * @param handles Fresh handle storage owned by the caller.
 * @param scope Product digest for the per-user key name.
 * @param enroll Allow first-time creation if no persisted key exists.
 * @return True only for an opened or finalized hardware key.
 */
[[nodiscard]] bool Open(Handles& handles, const Code& scope, bool enroll) noexcept {
    if (NCryptOpenStorageProvider(&handles.provider_, MS_PLATFORM_CRYPTO_PROVIDER, 0) !=
        ERROR_SUCCESS) {
        return false;
    }

    /*
     * Restrict key names to the protocol prefix and hexadecimal digest.
     */
    constexpr wchar_t kHex[]   = L"0123456789abcdef";
    wchar_t           name[72] = L"XOS.H2.";
    for (std::size_t i = 0; i < scope.size(); ++i) {
        name[7 + i * 2] = kHex[scope[i] >> 4];
        name[8 + i * 2] = kHex[scope[i] & 15];
    }

    /*
     * Never interpret denial, cancellation or a locked TPM as an absent key.
     */
    const auto status =
        NCryptOpenKey(handles.provider_, &handles.key_, name, 0, NCRYPT_SILENT_FLAG);
    if (status == ERROR_SUCCESS) {
        return true;
    }
    if (!enroll || (status != NTE_BAD_KEYSET && status != NTE_NOT_FOUND)) {
        return false;
    }
    if (NCryptCreatePersistedKey(
            handles.provider_, &handles.key_, NCRYPT_ECDSA_P256_ALGORITHM, name, 0, 0) !=
        ERROR_SUCCESS) {
        return false;
    }
    return NCryptFinalizeKey(handles.key_, NCRYPT_SILENT_FLAG) == ERROR_SUCCESS;
}
}

/**
 * @brief Checks the hardware provider, export policy and a fresh ECDSA challenge.
 * @param scope Product key namespace.
 * @param enroll Whether a missing key may be created.
 * @return SHA-256 of the P-256 public blob or no value on any provider failure.
 */
std::optional<Code> ProveKey(const Code& scope, bool enroll) noexcept {
    /*
     * The provider must explicitly report hardware support and forbid key export.
     */
    Handles handles;
    DWORD   implementation = 0;
    DWORD   policy         = 0;
    DWORD   size           = 0;
    if (!Open(handles, scope, enroll) ||
        NCryptGetProperty(
            handles.provider_,
            NCRYPT_IMPL_TYPE_PROPERTY,
            reinterpret_cast<PBYTE>(&implementation),
            sizeof(implementation),
            &size,
            0) != ERROR_SUCCESS ||
        size != sizeof(implementation) || !(implementation & NCRYPT_IMPL_HARDWARE_FLAG) ||
        NCryptGetProperty(
            handles.key_,
            NCRYPT_EXPORT_POLICY_PROPERTY,
            reinterpret_cast<PBYTE>(&policy),
            sizeof(policy),
            &size,
            0) != ERROR_SUCCESS ||
        size != sizeof(policy) || policy != 0) {
        return {};
    }

    /*
     * Export only the public coordinates. The header distinguishes ECDSA from ECDH.
     */
    std::array<BYTE, sizeof(BCRYPT_ECCKEY_BLOB) + 64> blob{};
    BCRYPT_ECCKEY_BLOB                                header{};
    if (NCryptExportKey(
            handles.key_,
            0,
            BCRYPT_ECCPUBLIC_BLOB,
            nullptr,
            blob.data(),
            static_cast<DWORD>(blob.size()),
            &size,
            0) != ERROR_SUCCESS ||
        size != blob.size()) {
        return {};
    }
    CopyMemory(&header, blob.data(), sizeof(header));
    if (header.dwMagic != BCRYPT_ECDSA_PUBLIC_P256_MAGIC || header.cbKey != 32) {
        return {};
    }

    /*
     * A new random digest prevents reuse of a previous local signature.
     */
    Code                 challenge{};
    std::array<BYTE, 64> signature{};
    if (BCryptGenRandom(nullptr, challenge.data(), 32, BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0 ||
        NCryptSignHash(
            handles.key_,
            nullptr,
            challenge.data(),
            32,
            signature.data(),
            64,
            &size,
            NCRYPT_SILENT_FLAG) != ERROR_SUCCESS ||
        size != 64 ||
        NCryptVerifySignature(
            handles.key_,
            nullptr,
            challenge.data(),
            32,
            signature.data(),
            size,
            NCRYPT_SILENT_FLAG) != ERROR_SUCCESS) {
        return {};
    }

    /*
     * Only the hash of the public key leaves this operation.
     */
    Code fingerprint{};
    if (!ComputeSha256(blob, fingerprint)) {
        return {};
    }
    return fingerprint;
}
}
