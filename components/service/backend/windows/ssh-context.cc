/**
 * @file ssh-context.cc
 * @brief Selects a Windows CNG P-256 host identity for SSH and SFTP listeners.
 */

#include "identity.h"
#include "../../identity-bytes.h"
#include "../../protocol/ssh/native-crypto.h"
#include "../../protocol/ssh/pem-key.h"

#include "../../../../common/functional/scope-exit.h"

#include <array>
#include <cstring>

namespace XOS::Service::Detail {
namespace {

/**
 * @brief Keeps the native Windows key and the listener callbacks alive for its sessions.
 */
class WindowsSshContext final : public SshContext {
public:

    /**
     * @brief Retain a P-256 host key from a Windows certificate.
     * @param identity Owned identity and store that keep the key alive.
     * @param key Acquired native host private key.
     * @param release True when the caller must release the certificate key.
     * @param algorithm Owned provider for a PEM key, or null.
     * @param auth Login callback.
     * @param command Optional exec callback.
     * @param files Optional immutable virtual SFTP files.
     */
    WindowsSshContext(
        std::unique_ptr<WindowsIdentity>   identity,
        SshHostKey                         key,
        bool                               release,
        BCRYPT_ALG_HANDLE                  algorithm,
        const EventLoop::SshAuthenticator& auth,
        const EventLoop::SshCommand&       command,
        const EventLoop::SftpFiles*        files)
        : identity_(std::move(identity)),
          key_(key),
          release_(release),
          algorithm_(algorithm),
          auth_(auth),
          command_(command),
          files_(files ? std::make_unique<EventLoop::SftpFiles>(*files) : nullptr) {
    }

    /**
     * @brief Release the private-key handle before its certificate store if ownership was
     * transferred.
     */
    ~WindowsSshContext() override {
        if (release_) {
            NCryptFreeObject(key_.certificate_);
        }
        if (key_.pem_ != nullptr) {
            BCryptDestroyKey(key_.pem_);
            BCryptCloseAlgorithmProvider(algorithm_, 0);
        }
    }

    /**
     * @brief Create an SSH session that borrows this listener's configuration.
     * @return Owned protocol session.
     */
    std::unique_ptr<SshSession> Start() const override {
        return StartSshSession(key_, auth_, command_, files_.get());
    }

private:

    /**
     * @brief Owned certificate store retaining private keys issued from memory.
     */
    std::unique_ptr<WindowsIdentity> identity_;

    /**
     * @brief Acquired CNG host key and its ownership flag.
     */
    SshHostKey        key_;
    bool              release_;
    BCRYPT_ALG_HANDLE algorithm_;

    /**
     * @brief Application callbacks and the optional SFTP snapshot.
     */
    EventLoop::SshAuthenticator                 auth_;
    EventLoop::SshCommand                       command_;
    std::unique_ptr<const EventLoop::SftpFiles> files_;
};

/**
 * @brief Import a PEM host key directly into an in-memory CNG ECDSA provider.
 * @param identity Requested PEM key.
 * @param auth Application login callback.
 * @param command Optional exec callback.
 * @param files Optional SFTP snapshot.
 * @param error Receives import failure.
 * @return Owned SSH configuration.
 */
std::unique_ptr<SshContext> FromPem(
    const TlsOptions&                  identity,
    const EventLoop::SshAuthenticator& auth,
    const EventLoop::SshCommand&       command,
    const EventLoop::SftpFiles*        files,
    std::error_code&                   error) {
    auto bytes = ReadPemHostKey(identity, error);
    if (bytes.empty()) {
        return {};
    }
    Common::ScopeExit        clear([&]() noexcept { ClearIdentityBytes(bytes.data(), bytes.size()); });
    const BCRYPT_ECCKEY_BLOB header{BCRYPT_ECDSA_PRIVATE_P256_MAGIC, 32};
    std::array<unsigned char, sizeof(header) + 96> blob{};
    Common::ScopeExit clearBlob([&]() noexcept { ClearIdentityBytes(blob.data(), blob.size()); });
    std::memcpy(blob.data(), &header, sizeof(header));
    std::memcpy(blob.data() + sizeof(header), bytes.data() + 1, bytes.size() - 1);
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    auto status = BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0);
    if (status < 0) {
        error = std::make_error_code(std::errc::operation_not_supported);
        return {};
    }
    Common::ScopeExit close([&]() noexcept { BCryptCloseAlgorithmProvider(algorithm, 0); });
    BCRYPT_KEY_HANDLE key = nullptr;
    status                = BCryptImportKeyPair(
        algorithm, nullptr, BCRYPT_ECCPRIVATE_BLOB, &key, blob.data(), blob.size(), 0);
    if (status < 0) {
        error = std::make_error_code(std::errc::invalid_argument);
        return {};
    }
    Common::ScopeExit destroy([&]() noexcept { BCryptDestroyKey(key); });
    // Check that the imported point and scalar agree before advertising the listener.
    std::array<unsigned char, 32> challenge{};
    std::array<unsigned char, 64> signature{};
    ULONG                         written = 0;
    if (BCryptSignHash(
            key,
            nullptr,
            challenge.data(),
            challenge.size(),
            signature.data(),
            signature.size(),
            &written,
            0) < 0 ||
        written != signature.size() ||
        BCryptVerifySignature(
            key, nullptr, challenge.data(), challenge.size(), signature.data(), written, 0) < 0) {
        error = std::make_error_code(std::errc::invalid_argument);
        return {};
    }
    auto result = std::make_unique<WindowsSshContext>(
        nullptr, SshHostKey{0, key}, false, algorithm, auth, command, files);
    destroy.Release();
    close.Release();
    return result;
}

}  // namespace

/**
 * @brief Load a P-256 host key from Windows and validate its signing capability.
 * @param identity Requested Windows certificate identity.
 * @param auth Login callback.
 * @param command Optional exec callback.
 * @param files Optional immutable virtual files.
 * @param error Receives credential errors.
 * @return Owned SSH listener context, or null on failure.
 */
std::unique_ptr<SshContext> MakeSsh(
    const TlsOptions&                  identity,
    const EventLoop::SshAuthenticator& auth,
    const EventLoop::SshCommand&       command,
    const EventLoop::SftpFiles*        files,
    std::error_code&                   error) {
    if (IsPemHostKey(identity)) {
        return FromPem(identity, auth, command, files, error);
    }
    auto selected = LoadWindowsIdentity(identity, error);
    if (!selected) {
        return {};
    }
    HCRYPTPROV_OR_NCRYPT_KEY_HANDLE key           = 0;
    DWORD                           specification = 0;
    BOOL                            release       = FALSE;
    if (!CryptAcquireCertificatePrivateKey(
            selected->certificate_,
            CRYPT_ACQUIRE_ONLY_NCRYPT_KEY_FLAG | CRYPT_ACQUIRE_SILENT_FLAG,
            nullptr,
            &key,
            &specification,
            &release)) {
        error = {static_cast<int>(GetLastError()), std::system_category()};
        return {};
    }
    Common::ScopeExit releaseKey([&]() noexcept {
        if (release) {
            NCryptFreeObject(key);
        }
    });
    // A certificate can expose its public point even when its key cannot sign.
    if (specification != CERT_NCRYPT_KEY_SPEC || SshCrypto::Public({key}).empty() ||
        SshCrypto::Sign({key}, std::string(32, '\0')).empty()) {
        error = std::make_error_code(std::errc::invalid_argument);
        return {};
    }
    auto result = std::make_unique<WindowsSshContext>(
        std::move(selected), SshHostKey{key}, release != FALSE, nullptr, auth, command, files);
    releaseKey.Release();
    return result;
}

}  // namespace XOS::Service::Detail
