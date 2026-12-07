/**
 * @file identity.cc
 * @brief Loads a Windows certificate and retains the backing store.
 */

#include "identity.h"

#include "../../../../common/functional/scope-exit.h"

#include <array>
#include <charconv>
#include <fstream>
#include <limits>

#include <ncrypt.h>

namespace XOS::Service::Detail {
namespace {

/**
 * @brief Read a Windows identity error with a fallback for providers that omit a Win32 status.
 * @return The recorded system error, or io_error.
 */
std::error_code IdentityError() {
    const auto code = GetLastError();
    return code == ERROR_SUCCESS ? std::make_error_code(std::errc::io_error)
                                 : std::error_code(static_cast<int>(code), std::system_category());
}

/**
 * @brief Find a persistent private key already provisioned in the current user's MY store.
 * @param thumbprint Forty hexadecimal digits, with optional spaces or colons.
 * @param error Output lookup or acquisition error.
 * @return Owned certificate and store.
 */
std::unique_ptr<WindowsIdentity> FromStore(std::string_view thumbprint, std::error_code& error) {
    std::string digits;
    for (const char byte : thumbprint) {
        if (byte != ' ' && byte != ':') {
            digits.push_back(byte);
        }
    }
    std::array<BYTE, 20> hash{};
    if (digits.size() != hash.size() * 2) {
        error = std::make_error_code(std::errc::invalid_argument);
        return {};
    }
    for (std::size_t index = 0; index < hash.size(); ++index) {
        const auto ptr           = digits.data() + index * 2;
        unsigned   value         = 0;
        const auto [end, result] = std::from_chars(ptr, ptr + 2, value, 16);
        if (result != std::errc{} || end != ptr + 2) {
            error = std::make_error_code(std::errc::invalid_argument);
            return {};
        }
        hash[index] = static_cast<BYTE>(value);
    }
    const auto store = CertOpenStore(
        CERT_STORE_PROV_SYSTEM_W,
        0,
        0,
        CERT_SYSTEM_STORE_CURRENT_USER | CERT_STORE_OPEN_EXISTING_FLAG | CERT_STORE_READONLY_FLAG,
        L"MY");
    if (store == nullptr) {
        error = IdentityError();
        return {};
    }
    CRYPT_HASH_BLOB identity{static_cast<DWORD>(hash.size()), hash.data()};
    const auto      cert = CertFindCertificateInStore(
        store, X509_ASN_ENCODING | PKCS_7_ASN_ENCODING, 0, CERT_FIND_SHA1_HASH, &identity, nullptr);
    if (cert == nullptr) {
        error = IdentityError();
        CertCloseStore(store, 0);
        return {};
    }
    Common::ScopeExit release([&]() noexcept {
        CertFreeCertificateContext(cert);
        CertCloseStore(store, 0);
    });
    auto              identityResult = std::make_unique<WindowsIdentity>(store, cert);
    release.Release();
    return identityResult;
}

}  // namespace

/**
 * @brief Adopt a Windows certificate store and selected certificate.
 * @param store Open Windows certificate store.
 * @param certificate Selected certificate context.
 */
WindowsIdentity::WindowsIdentity(HCERTSTORE store, PCCERT_CONTEXT certificate)
    : store_(store), certificate_(certificate) {
}

/**
 * @brief Release the selected certificate before closing its store.
 */
WindowsIdentity::~WindowsIdentity() {
    CertFreeCertificateContext(certificate_);
    CertCloseStore(store_, 0);
}

/**
 * @brief Import a user-supplied certificate identity without persisting a private key.
 * @param options PKCS#12 identity path and UTF-8 password.
 * @param error Receives a native I/O or TLS configuration error.
 * @return Owned certificate and store on success.
 */
std::unique_ptr<WindowsIdentity> LoadWindowsIdentity(
    const TlsOptions& options,
    std::error_code&  error) {
    if (!options.windows_thumbprint_.empty()) {
        return FromStore(options.windows_thumbprint_, error);
    }
    std::ifstream file(options.identity_, std::ios::binary | std::ios::ate);
    const auto    size = file.tellg();
    if (size <= 0 || size > 4 * 1024 * 1024) {
        error = std::make_error_code(std::errc::io_error);
        return {};
    }
    std::string bytes(static_cast<std::size_t>(size), '\0');
    file.seekg(0);
    if (!file.read(bytes.data(), static_cast<std::streamsize>(bytes.size()))) {
        error = std::make_error_code(std::errc::io_error);
        return {};
    }
    std::wstring      password;
    Common::ScopeExit clear([&]() noexcept {
        SecureZeroMemory(password.data(), password.size() * sizeof(wchar_t));
        SecureZeroMemory(bytes.data(), bytes.size());
    });
    if (!options.password_.empty()) {
        if (options.password_.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()) ||
            options.password_.find('\0') != options.password_.npos) {
            error = std::make_error_code(std::errc::invalid_argument);
            return {};
        }
        const int length = static_cast<int>(options.password_.size());
        const int wide   = MultiByteToWideChar(
            CP_UTF8, MB_ERR_INVALID_CHARS, options.password_.data(), length, nullptr, 0);
        if (wide <= 0) {
            error = std::make_error_code(std::errc::illegal_byte_sequence);
            return {};
        }
        password.resize(static_cast<std::size_t>(wide));
        if (MultiByteToWideChar(
                CP_UTF8,
                MB_ERR_INVALID_CHARS,
                options.password_.data(),
                length,
                password.data(),
                wide) != wide) {
            error = std::make_error_code(std::errc::illegal_byte_sequence);
            return {};
        }
    }
    CRYPT_DATA_BLOB bundle{static_cast<DWORD>(bytes.size()), reinterpret_cast<BYTE*>(bytes.data())};
    const auto      store = PFXImportCertStore(
        &bundle, password.c_str(), PKCS12_NO_PERSIST_KEY | PKCS12_ALWAYS_CNG_KSP);
    if (store == nullptr) {
        error = IdentityError();
        return {};
    }
    Common::ScopeExit closeStore([&]() noexcept { CertCloseStore(store, 0); });
    PCCERT_CONTEXT    cert = nullptr;
    while ((cert = CertEnumCertificatesInStore(store, cert)) != nullptr) {
        HCRYPTPROV_OR_NCRYPT_KEY_HANDLE key     = 0;
        DWORD                           kind    = 0;
        BOOL                            release = FALSE;
        if (CryptAcquireCertificatePrivateKey(
                cert,
                CRYPT_ACQUIRE_ONLY_NCRYPT_KEY_FLAG | CRYPT_ACQUIRE_SILENT_FLAG,
                nullptr,
                &key,
                &kind,
                &release)) {
            if (release != FALSE) {
                NCryptFreeObject(key);
            }
            break;
        }
    }
    if (cert == nullptr) {
        error = std::make_error_code(std::errc::invalid_argument);
        return {};
    }
    Common::ScopeExit releaseCert([&]() noexcept { CertFreeCertificateContext(cert); });
    auto              identityResult = std::make_unique<WindowsIdentity>(store, cert);
    releaseCert.Release();
    closeStore.Release();
    return identityResult;
}

}  // namespace XOS::Service::Detail
