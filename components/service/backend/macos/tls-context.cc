/**
 * @file tls-context.cc
 * @brief Imports a PKCS#12 identity in memory through Apple Security.
 */

#include "../../detail/tls-context.h"
#include "tls-session.h"
#include "identity.h"

#include "../../../../common/functional/scope-exit.h"

#include <Security/Security.h>

namespace XOS::Service::Detail {
namespace {

/**
 * @brief Retains an in-process Apple TLS identity chain.
 */
class AppleTlsContext final : public TlsContext {
public:

    /**
     * @brief Take ownership of the configured identity and certificate array.
     * @param identity Owned Core Foundation array.
     */
    explicit AppleTlsContext(CFArrayRef identity) : identity_(identity) {
    }

    /**
     * @brief Release the retained identity and certificates.
     */
    ~AppleTlsContext() override {
        CFRelease(identity_);
    }

    /**
     * @brief Construct TLS server state for an accepted connection.
     * @return Owned session or null if system configuration failed.
     */
    std::unique_ptr<TlsSession> Start() const override {
        auto session = std::make_unique<AppleTlsSession>(identity_);
        if (!session->IsValid()) {
            return {};
        }
        return session;
    }

private:

    /**
     * @brief Owned identity and intermediate certificates.
     */
    CFArrayRef identity_;
};

}  // namespace

/**
 * @brief Load an Apple TLS server identity.
 * @param options PKCS#12 bundle path and password.
 * @param error Output setup error.
 * @return Owned native server context.
 */
std::unique_ptr<TlsContext> MakeTls(const TlsOptions& options, std::error_code& error) {
    const auto identity = LoadAppleIdentity(options, error);
    if (identity == nullptr) {
        return {};
    }
    Common::ScopeExit release([&]() noexcept { CFRelease(identity); });
    auto              context = std::make_unique<AppleTlsContext>(identity);
    release.Release();
    return context;
}

}  // namespace XOS::Service::Detail
