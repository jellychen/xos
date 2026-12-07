/**
 * @file tls-context.cc
 * @brief Acquires Schannel credentials from an existing system identity or PKCS#12.
 */

#include "../../detail/tls-context.h"
#include "identity.h"
#include "tls-session.h"

#include "../../../../common/functional/scope-exit.h"

namespace XOS::Service::Detail {
namespace {

/**
 * @brief Owns an in-memory certificate store and inbound SSPI credentials.
 */
class SchannelContext final : public TlsContext {
public:

    /**
     * @brief Take ownership of the credential handles.
     * @param identity Owned Windows certificate and its store.
     * @param credential Acquired Schannel server credential handle.
     */
    SchannelContext(std::unique_ptr<WindowsIdentity> identity, CredHandle credential)
        : identity_(std::move(identity)), credential_(credential) {
    }

    /**
     * @brief Release the credentials before releasing their certificate store.
     */
    ~SchannelContext() override {
        FreeCredentialsHandle(&credential_);
    }

    /**
     * @brief Construct per-client TLS state from the retained credentials.
     * @return Owned TLS record context.
     */
    std::unique_ptr<TlsSession> Start() const override {
        return std::make_unique<SchannelSession>(credential_);
    }

private:

    /**
     * @brief Keeps the certificate and its key available to the TLS provider.
     */
    std::unique_ptr<WindowsIdentity> identity_;

    /**
     * @brief Borrowed by native sessions through SSPI's non-const API.
     */
    mutable CredHandle credential_;
};

/**
 * @brief Adopt a certificate and store for a Windows TLS listener.
 * @param identity Owned certificate and its store.
 * @param error Output acquisition error.
 * @return Owned native TLS context.
 */
std::unique_ptr<TlsContext> Acquire(
    std::unique_ptr<WindowsIdentity> identity,
    std::error_code&                 error) {
    auto          certificate = identity->certificate_;
    SCHANNEL_CRED policy{};
    policy.dwVersion             = SCHANNEL_CRED_VERSION;
    policy.cCreds                = 1;
    policy.paCred                = &certificate;
    policy.grbitEnabledProtocols = SP_PROT_TLS1_2_SERVER;
    policy.dwFlags               = SCH_USE_STRONG_CRYPTO | SCH_CRED_NO_SYSTEM_MAPPER;
    CredHandle credential{};
    TimeStamp  expires{};
    const auto status = AcquireCredentialsHandleW(
        nullptr,
        const_cast<wchar_t*>(UNISP_NAME_W),
        SECPKG_CRED_INBOUND,
        nullptr,
        &policy,
        nullptr,
        nullptr,
        &credential,
        &expires);
    if (status != SEC_E_OK) {
        error = {static_cast<int>(status), std::system_category()};
        return {};
    }
    Common::ScopeExit releaseCredential([&]() noexcept { FreeCredentialsHandle(&credential); });
    auto              result = std::make_unique<SchannelContext>(std::move(identity), credential);
    releaseCredential.Release();
    return result;
}

}  // namespace

/**
 * @brief Load a Windows identity and acquire inbound TLS credentials.
 * @param options PKCS#12 bundle or Windows certificate thumbprint.
 * @param error Receives identity or Schannel configuration errors.
 * @return Owned Schannel listener context.
 */
std::unique_ptr<TlsContext> MakeTls(const TlsOptions& options, std::error_code& error) {
    auto identity = LoadWindowsIdentity(options, error);
    return identity ? Acquire(std::move(identity), error) : nullptr;
}

}  // namespace XOS::Service::Detail
