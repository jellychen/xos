/**
 * @file unsupported.cc
 * @brief Verifies the public RTC API on targets without a WebRTC backend.
 */

#include "components/rtc/session.h"

#include <cstdlib>

namespace {

using namespace XOS::Rtc;

/**
 * @brief Require a typed, diagnostic failure without a live endpoint.
 * @param result Return value from one of the session entry points.
 * @return True for the unsupported category with a readable diagnostic.
 */
bool IsUnsupported(const Result<std::unique_ptr<Session>>& result) {
    return !result && result.GetError().code_ == ErrorCode::UNSUPPORTED &&
           !result.GetError().message_.empty();
}

}

/**
 * @brief Verify every preset, including invalid inputs and callbacks with side effects.
 * @return Zero if support queries and all call paths agree without invoking callbacks.
 */
int main() {
    if (IsCurrentSystemSupported() != XOS::SystemSupport::UNSUPPORTED ||
        !IsUnsupported(Session::Connect({})) || !IsUnsupported(Session::AcceptCall("", {}))) {
        return EXIT_FAILURE;
    }

    /*
     * A platform without RTC must leave application signaling and media consumers idle.
     */
    bool called   = false;
    auto exchange = [&](std::string_view) {
        called = true;
        return Result<std::string>::Success("answer");
    };
    auto sendAnswer = [&](std::string_view) {
        called = true;
        return Result<void>::Success();
    };
    for (auto options :
         {Options{}, Options::DataOnly(), Options::VoiceCall(), Options::VideoCall()}) {
        options.on_state_ = [&](State) { called = true; };
        options.on_data_  = [&](std::span<const std::uint8_t>) { called = true; };
        options.on_video_ = [&](std::span<const std::uint8_t>, int, int) { called = true; };
        if (!IsUnsupported(Session::Open(options)) ||
            !IsUnsupported(Session::Connect(exchange, options)) ||
            !IsUnsupported(Session::AcceptCall("offer", sendAnswer, options)) || called) {
            return EXIT_FAILURE;
        }
    }
    return EXIT_SUCCESS;
}
