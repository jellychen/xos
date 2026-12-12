/**
 * @file discovery.cc
 * @brief High-level publish-and-scan API that remains usable without multicast.
 */

#include "discovery.h"
#include "lanhello.h"
#include "scan-dispatch.h"
#include "system-support.h"

#include <utility>

#if defined(XOS_LANHELLO_NATIVE)
#include <limits>
#endif

#if defined(XOS_LANHELLO_LEGACY_API)
#include <stdexcept>
#endif

namespace XOS::LanHello {

/**
 * @brief Owns a native publication when the build has a multicast backend.
 */
struct Discovery::State {
#if defined(XOS_LANHELLO_NATIVE)
    /**
     * @brief Publication whose identifier is excluded from scans.
     */
    Advertiser advertiser_;

    /**
     * @brief Start a publication that can recover from network errors after startup.
     * @param name Display name.
     * @param port TCP application port.
     */
    State(std::string_view name, std::uint16_t port) : advertiser_(name, port, true) {
    }
#endif
};

/**
 * @brief Check whether the current build and operating system can provide discovery.
 * @return True when the native backend's required interface enumeration is available.
 */
bool IsSupported() noexcept {
    return IsCurrentSystemSupported() == SystemSupport::SUPPORTED;
}

/**
 * @brief Start local publication when a multicast backend is available.
 * @param name UTF-8 display name.
 * @param port TCP listener port in the range 1 through 65535.
 * @throws std::invalid_argument If the native backend rejects the name or port.
 * @throws std::system_error If the native identity or worker cannot be created.
 */
Discovery::Discovery([[maybe_unused]] std::string_view name, [[maybe_unused]] int port) {
#if defined(XOS_LANHELLO_NATIVE)
    if (!IsSupported()) {
        return;
    }
    if (port < 1 || port > std::numeric_limits<std::uint16_t>::max()) {
        throw std::invalid_argument("LanHello: port must be between 1 and 65535");
    }
    try {
        state_ = std::make_unique<State>(name, static_cast<std::uint16_t>(port));
    } catch (const std::system_error& failure) {
        /*
         * A runtime may expose the SDK declarations but lack a required system primitive.
         * Only a missing capability produces an inactive object. Preserve other diagnostics.
         */
        if (failure.code() != std::errc::operation_not_supported &&
            failure.code() != std::errc::function_not_supported &&
            failure.code() != std::errc::not_supported) {
            throw;
        }
    }
#endif
}

/**
 * @brief Release the publication if a native backend started it.
 */
Discovery::~Discovery() = default;

/**
 * @brief Run a blocking scan with explicit error reporting.
 * @param timeout Nonnegative discovery window.
 * @return Devices or the error that prevented discovery.
 */
ScanResult Discovery::TryScan(std::chrono::milliseconds timeout) const {
    return ScanAsync(timeout).GetResult();
}

#if defined(XOS_LANHELLO_LEGACY_API)
/**
 * @brief Run a blocking scan that filters this publication's identity.
 * @param timeout Time allowed for the scan.
 * @return Other devices observed on the local network.
 * @throws std::invalid_argument If the timeout is negative.
 * @throws std::system_error If discovery fails or multicast is unsupported.
 */
std::vector<Device> Discovery::Scan(std::chrono::milliseconds timeout) const {
    return ScanAsync(timeout).Get();
}
#endif

/**
 * @brief Start an independently owned scan.
 * @param timeout Time allowed for the scan.
 * @return Task completed by the shared I/O loop or an inline result.
 */
ScanTask Discovery::ScanAsync(std::chrono::milliseconds timeout) const {
    if (!state_) {
        return ScanTask(std::make_error_code(std::errc::operation_not_supported));
    }
    return ScanTask(timeout, Id());
}

/**
 * @brief Submit a callback-based scan with an independently owned cancellation handle.
 * @param callback Completion callback, transferred to the reactor when submitted.
 * @param timeout Maximum discovery window.
 * @return Handle that can cancel the scan until completion.
 */
Cancellation Discovery::ScanAsync(ScanCallback callback, std::chrono::milliseconds timeout) const {
    Cancellation cancel;
    if (state_) {
        Detail::SubmitScan(timeout, Id(), cancel, std::move(callback), true);
    } else if (callback) {
        Detail::DeliverScan(
            callback, {{}, std::make_error_code(std::errc::operation_not_supported)});
    }
    return cancel;
}

/**
 * @brief Read the identifier assigned to this publication.
 * @return A borrowed identifier, or empty without a backend.
 */
std::string_view Discovery::Id() const noexcept {
#if defined(XOS_LANHELLO_NATIVE)
    if (state_) {
        return state_->advertiser_.Id();
    }
#endif
    return {};
}

/**
 * @brief Read the current publication status.
 * @return Error code from the publisher, or operation_not_supported without a backend.
 */
std::error_code Discovery::PublicationError() const {
#if defined(XOS_LANHELLO_NATIVE)
    if (state_) {
        return state_->advertiser_.Error();
    }
#endif
    return std::make_error_code(std::errc::operation_not_supported);
}

}  // namespace XOS::LanHello
