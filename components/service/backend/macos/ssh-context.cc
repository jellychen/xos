/**
 * @file ssh-context.cc
 * @brief Loads the native P-256 identity and configures SSH listeners.
 */

#include "identity.h"
#include "../../identity-bytes.h"
#include "../../protocol/ssh/native-crypto.h"
#include "../../protocol/ssh/pem-key.h"

#include "../../../../common/functional/scope-exit.h"

namespace XOS::Service::Detail {

namespace {

/**
 * @brief Retains a native host key and stable callback state for accepted sessions.
 */
class AppleSshContext final : public SshContext {
public:

    /**
     * @brief Own a fixed P-256 host key and application handlers.
     * @param key Retained private key, adopted by this context.
     * @param auth Application authentication.
     * @param command Application exec handler.
     * @param files Optional virtual files.
     */
    AppleSshContext(
        SecKeyRef                          key,
        const EventLoop::SshAuthenticator& auth,
        const EventLoop::SshCommand&       command,
        const EventLoop::SftpFiles*        files)
        : key_(key), auth_(auth), command_(command), sftp_(files != nullptr) {
        if (files != nullptr) {
            files_ = *files;
        }
    }

    /**
     * @brief Release the retained host key.
     */
    ~AppleSshContext() override {
        CFRelease(key_);
    }

    /**
     * @brief Construct one SSH conversation with the shared listener identity.
     * @return Owned socket-session protocol state.
     */
    std::unique_ptr<SshSession> Start() const override {
        return StartSshSession(key_, auth_, command_, sftp_ ? &files_ : nullptr);
    }

private:

    /**
     * @brief Owned system key.
     */
    SecKeyRef key_;
    /**
     * @brief Login callback.
     */
    EventLoop::SshAuthenticator auth_;
    /**
     * @brief Optional exec callback.
     */
    EventLoop::SshCommand command_;
    /**
     * @brief Optional immutable SFTP files.
     */
    EventLoop::SftpFiles files_;
    /**
     * @brief True for an SFTP listener.
     */
    bool sftp_;
};

/**
 * @brief Load the host key from a PEM file or Apple certificate identity.
 * @param identity Requested host identity.
 * @param error Receives the key-load failure.
 * @return Owned Apple private key.
 */
SecKeyRef LoadHostKey(const TlsOptions& identity, std::error_code& error) {
    if (!IsPemHostKey(identity)) {
        const auto chain = LoadAppleIdentity(identity, error);
        if (chain == nullptr) {
            return nullptr;
        }
        Common::ScopeExit releaseChain([&]() noexcept { CFRelease(chain); });
        const auto        certificate =
            static_cast<SecIdentityRef>(const_cast<void*>(CFArrayGetValueAtIndex(chain, 0)));
        SecKeyRef key = nullptr;
        if (SecIdentityCopyPrivateKey(certificate, &key) == errSecSuccess && key != nullptr) {
            return key;
        }
        error = std::make_error_code(std::errc::invalid_argument);
        return nullptr;
    }

    auto bytes = ReadPemHostKey(identity, error);
    if (bytes.empty()) {
        return nullptr;
    }
    Common::ScopeExit clear([&]() noexcept { ClearIdentityBytes(bytes.data(), bytes.size()); });
    const auto        data =
        CFDataCreateWithBytesNoCopy(nullptr, bytes.data(), bytes.size(), kCFAllocatorNull);
    const void* keys[]{kSecAttrKeyType, kSecAttrKeyClass};
    const void* values[]{kSecAttrKeyTypeECSECPrimeRandom, kSecAttrKeyClassPrivate};
    const auto  attributes = CFDictionaryCreate(
        nullptr, keys, values, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    Common::ScopeExit release([&]() noexcept {
        if (data != nullptr) {
            CFRelease(data);
        }
        if (attributes != nullptr) {
            CFRelease(attributes);
        }
    });
    if (data == nullptr || attributes == nullptr) {
        error = std::make_error_code(std::errc::not_enough_memory);
        return nullptr;
    }
    const auto key = SecKeyCreateWithData(data, attributes, nullptr);
    if (key == nullptr) {
        error = std::make_error_code(std::errc::invalid_argument);
    }
    return key;
}

}  // namespace

/**
 * @brief Import and validate an ECDSA P-256 SSH host identity.
 * @param identity PKCS#12 host identity.
 * @param auth Application authentication.
 * @param command Application command callback.
 * @param files Optional read-only virtual files.
 * @param error Output setup failure.
 * @return Listener context on success.
 */
std::unique_ptr<SshContext> MakeSsh(
    const TlsOptions&                  identity,
    const EventLoop::SshAuthenticator& auth,
    const EventLoop::SshCommand&       command,
    const EventLoop::SftpFiles*        files,
    std::error_code&                   error) {
    const auto key = LoadHostKey(identity, error);
    if (key == nullptr) {
        return {};
    }
    Common::ScopeExit releaseKey([&]() noexcept { CFRelease(key); });
    if (SshCrypto::Public(key).empty() ||
        !SecKeyIsAlgorithmSupported(
            key, kSecKeyOperationTypeSign, kSecKeyAlgorithmECDSASignatureMessageX962SHA256)) {
        error = std::make_error_code(std::errc::invalid_argument);
        return {};
    }
    auto result = std::make_unique<AppleSshContext>(key, auth, command, files);
    releaseKey.Release();
    return result;
}

}  // namespace XOS::Service::Detail
