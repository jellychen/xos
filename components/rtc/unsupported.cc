/**
 * @file unsupported.cc
 * @brief Keeps the RTC entry points available without a native WebRTC SDK.
 */

#include "session.h"

namespace XOS::Rtc {

/**
 * @brief Report the absence of a WebRTC backend without initializing any resources.
 * @return UNSUPPORTED for this build.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
    return XOS::SystemSupport::UNSUPPORTED;
}

/**
 * @brief Reject session creation before processing configuration or callbacks.
 * @param options Unused session options.
 * @return An unsupported error for every media selection.
 */
Result<std::unique_ptr<Session>> Session::Open([[maybe_unused]] const Options& options) {
    return Result<std::unique_ptr<Session>>::Failure(
        {ErrorCode::UNSUPPORTED,
         "RTC is unsupported on this target. No WebRTC backend is linked."});
}

/**
 * @brief Reject an outgoing call without contacting the signaling service.
 * @param exchange Unused signaling callback.
 * @param options Session options forwarded to Open().
 * @return The same unsupported error as Open().
 */
Result<std::unique_ptr<Session>> Session::Connect(
    [[maybe_unused]] const std::function<Result<std::string>(std::string_view)>& exchange,
    const Options&                                                               options) {
    return Open(options);
}

/**
 * @brief Reject an incoming call before parsing the offer or sending an answer.
 * @param offer Unused remote description.
 * @param sendAnswer Unused signaling callback.
 * @param options Session options forwarded to Open().
 * @return The same unsupported error as Open().
 */
Result<std::unique_ptr<Session>> Session::AcceptCall(
    [[maybe_unused]] std::string_view                                     offer,
    [[maybe_unused]] const std::function<Result<void>(std::string_view)>& sendAnswer,
    const Options&                                                        options) {
    return Open(options);
}

}
