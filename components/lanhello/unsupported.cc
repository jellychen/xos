/**
 * @file unsupported.cc
 * @brief Compatibility entry points for a desktop build without multicast.
 */

#include "lanhello.h"

#if defined(XOS_LANHELLO_LEGACY_API) && !defined(XOS_LANHELLO_NATIVE)

namespace XOS::LanHello {

/**
 * @brief Completes the legacy advertiser type without allocating socket state.
 */
struct Advertiser::State {};

/**
 * @brief Fail an attempt to create a legacy advertiser without a native backend.
 * @param name Unused display name.
 * @param port Unused TCP port.
 * @throws std::system_error Always with operation_not_supported.
 */
Advertiser::Advertiser(
    [[maybe_unused]] std::string_view name,
    [[maybe_unused]] std::uint16_t    port) {
    throw std::system_error(std::make_error_code(std::errc::operation_not_supported));
}

/**
 * @brief Release a legacy advertiser's state.
 */
Advertiser::~Advertiser() = default;

/**
 * @brief Describe the unset identifier of the unsupported legacy advertiser.
 * @return Empty view.
 */
std::string_view Advertiser::Id() const noexcept {
    return {};
}

/**
 * @brief Describe the unsupported legacy advertiser.
 * @return operation_not_supported.
 */
std::error_code Advertiser::Error() const {
    return std::make_error_code(std::errc::operation_not_supported);
}

/**
 * @brief Report that a legacy synchronous scan requires a native backend.
 * @param timeout Unused discovery window.
 * @param excludeId Unused identifier.
 * @param cancellation Unused cancellation request.
 * @return No value.
 * @throws std::system_error Always with operation_not_supported.
 */
std::vector<Device> Discover(
    [[maybe_unused]] std::chrono::milliseconds timeout,
    [[maybe_unused]] std::string_view          excludeId,
    [[maybe_unused]] const Cancellation*       cancellation) {
    throw std::system_error(std::make_error_code(std::errc::operation_not_supported));
}

/**
 * @brief Return a ready legacy future carrying the unsupported error.
 * @param timeout Unused discovery window.
 * @param excludeId Unused identifier.
 * @param cancellation Unused cancellation request.
 * @return Ready future that reports operation_not_supported through get.
 */
std::future<std::vector<Device>> DiscoverAsync(
    [[maybe_unused]] std::chrono::milliseconds timeout,
    [[maybe_unused]] std::string_view          excludeId,
    [[maybe_unused]] const Cancellation*       cancellation) {
    std::promise<std::vector<Device>> result;
    auto                              ready = result.get_future();
    result.set_exception(std::make_exception_ptr(
        std::system_error(std::make_error_code(std::errc::operation_not_supported))));
    return ready;
}

}  // namespace XOS::LanHello

#endif
