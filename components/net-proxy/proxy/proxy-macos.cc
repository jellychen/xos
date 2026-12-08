/**
 * @file proxy-macos.cc
 * @brief Applies a reversible HTTP proxy to the primary macOS network service.
 */

#include "proxy-backend.h"

#include "common/functional/scope-exit.h"

#include <memory>
#include <type_traits>
#include <utility>

#include <SystemConfiguration/SystemConfiguration.h>
#include <arpa/inet.h>

namespace XOS::NetProxy::Detail {
namespace {

/**
 * @brief Owns a Core Foundation reference returned by a Create or Copy function.
 */
template <class Ref>
using CfRef = std::unique_ptr<std::remove_pointer_t<Ref>, decltype(&CFRelease)>;

/**
 * @brief Share a Core Foundation reference already owned by the caller.
 * @param object Owned reference returned by a Create or Copy function.
 * @return Shared reference with the Core Foundation deleter.
 * @throws std::bad_alloc If allocation of the ownership record fails.
 */
template <class Ref>
auto Share(Ref object) {
    return std::shared_ptr<std::remove_pointer_t<Ref>>(object, CFRelease);
}

/**
 * @brief Report a SystemConfiguration failure using a portable category where possible.
 * @return Permission, busy, or I/O error.
 */
std::error_code PreferencesError() noexcept {
    switch (SCError()) {
    case kSCStatusAccessError: return std::make_error_code(std::errc::permission_denied);
    case kSCStatusPrefsBusy:
    case kSCStatusLocked:      return std::make_error_code(std::errc::device_or_resource_busy);
    case kSCStatusStale:       return std::make_error_code(std::errc::resource_unavailable_try_again);
    case kSCStatusNoKey:       return std::make_error_code(std::errc::no_such_device);
    default:                   return std::make_error_code(std::errc::io_error);
    }
}

/**
 * @brief Find the active network service rather than selecting an inactive configuration.
 * @return Owned service identifier for the primary IPv4 or IPv6 network.
 */
CfRef<CFStringRef> GetPrimaryService() noexcept {
    for (const auto key :
         {CFSTR("State:/Network/Global/IPv4"), CFSTR("State:/Network/Global/IPv6")}) {
        const CfRef<CFPropertyListRef> state(SCDynamicStoreCopyValue(nullptr, key), CFRelease);
        if (state && CFGetTypeID(state.get()) == CFDictionaryGetTypeID()) {
            const auto service = static_cast<CFStringRef>(CFDictionaryGetValue(
                static_cast<CFDictionaryRef>(state.get()), CFSTR("PrimaryService")));
            if (service != nullptr && CFGetTypeID(service) == CFStringGetTypeID()) {
                return {static_cast<CFStringRef>(CFRetain(service)), CFRelease};
            }
        }
    }
    return {nullptr, CFRelease};
}

/**
 * @brief Retrieve a service's proxy protocol in a preferences transaction.
 * @param prefs Open preferences session.
 * @param serviceId Identifier of the service whose settings are managed.
 * @return Owned protocol reference, or null if the service or protocol is absent.
 */
CfRef<SCNetworkProtocolRef> GetProtocol(SCPreferencesRef prefs, CFStringRef serviceId) noexcept {
    const CfRef<SCNetworkServiceRef> service(SCNetworkServiceCopy(prefs, serviceId), CFRelease);
    return {
        service ? SCNetworkServiceCopyProtocol(service.get(), kSCNetworkProtocolTypeProxies)
                : nullptr,
        CFRelease};
}

/**
 * @brief Derive manual proxy settings from the existing dictionary.
 * @param previous Baseline dictionary preserving unrelated protocol keys.
 * @param options Validated endpoint and bypass entries.
 * @return Owned dictionary or null if a Core Foundation allocation failed.
 */
CfRef<CFMutableDictionaryRef> MakeSettings(
    CFDictionaryRef     previous,
    const ProxyOptions& options) noexcept {
    CfRef<CFMutableDictionaryRef> settings(
        previous
            ? CFDictionaryCreateMutableCopy(nullptr, 0, previous)
            : CFDictionaryCreateMutable(
                  nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks),
        CFRelease);
    const CfRef<CFStringRef> host(
        CFStringCreateWithCString(nullptr, options.host_.c_str(), kCFStringEncodingASCII),
        CFRelease);
    const int                enabled  = 1;
    const int                disabled = 0;
    const int                port     = options.port_;
    const CfRef<CFNumberRef> on(CFNumberCreate(nullptr, kCFNumberIntType, &enabled), CFRelease);
    const CfRef<CFNumberRef> off(CFNumberCreate(nullptr, kCFNumberIntType, &disabled), CFRelease);
    const CfRef<CFNumberRef> number(CFNumberCreate(nullptr, kCFNumberIntType, &port), CFRelease);
    const CfRef<CFMutableArrayRef> bypass(
        CFArrayCreateMutable(nullptr, 0, &kCFTypeArrayCallBacks), CFRelease);
    if (!settings || !host || !on || !off || !number || !bypass) {
        return {nullptr, CFRelease};
    }
    for (const auto& entry : options.bypass_) {
        const CfRef<CFStringRef> value(
            CFStringCreateWithCString(nullptr, entry.c_str(), kCFStringEncodingASCII), CFRelease);
        if (!value) {
            return {nullptr, CFRelease};
        }
        CFArrayAppendValue(bypass.get(), value.get());
    }
    CFDictionarySetValue(settings.get(), kSCPropNetProxiesHTTPEnable, on.get());
    CFDictionarySetValue(settings.get(), kSCPropNetProxiesHTTPProxy, host.get());
    CFDictionarySetValue(settings.get(), kSCPropNetProxiesHTTPPort, number.get());
    CFDictionarySetValue(settings.get(), kSCPropNetProxiesHTTPSEnable, on.get());
    CFDictionarySetValue(settings.get(), kSCPropNetProxiesHTTPSProxy, host.get());
    CFDictionarySetValue(settings.get(), kSCPropNetProxiesHTTPSPort, number.get());
    CFDictionarySetValue(settings.get(), kSCPropNetProxiesProxyAutoConfigEnable, off.get());
    CFDictionarySetValue(settings.get(), kSCPropNetProxiesProxyAutoDiscoveryEnable, off.get());
    CFDictionarySetValue(settings.get(), kSCPropNetProxiesSOCKSEnable, off.get());
    CFDictionarySetValue(settings.get(), kSCPropNetProxiesExcludeSimpleHostnames, off.get());
    CFDictionarySetValue(settings.get(), kSCPropNetProxiesExceptionsList, bypass.get());
    return settings;
}

/**
 * @brief Persist one service's proxy state while holding the preferences lock.
 * @param prefs Locked preferences session.
 * @param protocol Target service proxy protocol.
 * @param configuration Dictionary to store, or null to clear the configuration.
 * @param enabled Whether the proxy protocol is enabled for this service.
 * @return Success or the first native failure.
 */
std::error_code Commit(
    SCPreferencesRef     prefs,
    SCNetworkProtocolRef protocol,
    CFDictionaryRef      configuration,
    bool                 enabled) noexcept {
    if (!SCNetworkProtocolSetConfiguration(protocol, configuration) ||
        !SCNetworkProtocolSetEnabled(protocol, enabled) || !SCPreferencesCommitChanges(prefs)) {
        return PreferencesError();
    }
    return {};
}

/**
 * @brief Check that a stored service state matches a retained snapshot.
 * @param protocol Native proxy protocol borrowed during the comparison.
 * @param configuration Expected dictionary or null for absent settings.
 * @param enabled Expected enabled state.
 * @return True if both the dictionary and enabled state match.
 */
bool Matches(SCNetworkProtocolRef protocol, CFDictionaryRef configuration, bool enabled) noexcept {
    if (protocol == nullptr ||
        static_cast<bool>(SCNetworkProtocolGetEnabled(protocol)) != enabled) {
        return false;
    }
    const auto current = SCNetworkProtocolGetConfiguration(protocol);
    return current == configuration ||
           (current != nullptr && configuration != nullptr && CFEqual(current, configuration));
}

}  // namespace

/**
 * @brief Check whether an active network service is visible.
 * @return True when the system reports a primary service.
 */
bool SupportsProxy() noexcept {
    return static_cast<bool>(GetPrimaryService());
}

/**
 * @brief Set a manual proxy and retain a snapshot of the primary service.
 * @param options Validated manual proxy options.
 * @return Restoration callback or a transaction error.
 * @throws std::bad_alloc If snapshot ownership cannot be allocated.
 */
Result<RestoreProxy> ApplyProxy(const ProxyOptions& options) {
    in6_addr address{};
    if (options.host_.find(':') != std::string::npos &&
        inet_pton(AF_INET6, options.host_.c_str(), &address) != 1) {
        return Result<RestoreProxy>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    auto primary = GetPrimaryService();
    if (!primary) {
        return Result<RestoreProxy>::Failure(std::make_error_code(std::errc::no_such_device));
    }
    const CfRef<SCPreferencesRef> prefs(
        SCPreferencesCreate(nullptr, CFSTR("XOS Net Proxy"), nullptr), CFRelease);
    if (!prefs || !SCPreferencesLock(prefs.get(), false)) {
        return Result<RestoreProxy>::Failure(PreferencesError());
    }

    const Common::ScopeExit unlock(
        [session = prefs.get()]() noexcept { static_cast<void>(SCPreferencesUnlock(session)); });
    SCPreferencesSynchronize(prefs.get());
    const auto protocol = GetProtocol(prefs.get(), primary.get());
    if (!protocol) {
        return Result<RestoreProxy>::Failure(
            std::make_error_code(std::errc::operation_not_supported));
    }
    const auto oldSettings = SCNetworkProtocolGetConfiguration(protocol.get());
    const bool oldEnabled  = SCNetworkProtocolGetEnabled(protocol.get());
    auto       desired     = MakeSettings(oldSettings, options);
    if (!desired) {
        return Result<RestoreProxy>::Failure(std::make_error_code(std::errc::not_enough_memory));
    }

    // Retain the previous dictionary independently of subsequent preferences changes.
    const auto   saved   = oldSettings ? Share(static_cast<CFDictionaryRef>(CFRetain(oldSettings)))
                                       : std::shared_ptr<const __CFDictionary>{};
    const auto   applied = Share(desired.release());
    RestoreProxy restore = [serviceId = Share(primary.release()),
                            saved,
                            applied,
                            oldEnabled,
                            activationPending = false]() mutable {
        const CfRef<SCPreferencesRef> session(
            SCPreferencesCreate(nullptr, CFSTR("XOS Net Proxy"), nullptr), CFRelease);
        if (!session || !SCPreferencesLock(session.get(), false)) {
            return PreferencesError();
        }
        const Common::ScopeExit unlockRestore(
            [prefs = session.get()]() noexcept { static_cast<void>(SCPreferencesUnlock(prefs)); });
        SCPreferencesSynchronize(session.get());
        const auto currentProtocol = GetProtocol(session.get(), serviceId.get());
        if (!Matches(
                currentProtocol.get(),
                activationPending ? saved.get() : applied.get(),
                activationPending ? oldEnabled : true)) {
            return std::make_error_code(std::errc::state_not_recoverable);
        }

        // A commit can succeed before an apply fails. Retry only the unfinished step.
        if (!activationPending) {
            if (const auto error =
                    Commit(session.get(), currentProtocol.get(), saved.get(), oldEnabled);
                error) {
                return error;
            }
            activationPending = true;
        }
        return SCPreferencesApplyChanges(session.get()) ? std::error_code{} : PreferencesError();
    };
    if (const auto error = Commit(prefs.get(), protocol.get(), applied.get(), true); error) {
        return Result<RestoreProxy>::Failure(error);
    }
    if (!SCPreferencesApplyChanges(prefs.get())) {
        const auto error = PreferencesError();

        // Restore the earlier stored values before releasing exclusive access.
        if (const auto rollback = Commit(prefs.get(), protocol.get(), saved.get(), oldEnabled);
            rollback) {
            return Result<RestoreProxy>::Failure(rollback);
        }
        return Result<RestoreProxy>::Failure(
            SCPreferencesApplyChanges(prefs.get()) ? error : PreferencesError());
    }
    return Result<RestoreProxy>::Success(std::move(restore));
}

}  // namespace XOS::NetProxy::Detail
