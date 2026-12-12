/**
 * @file native-error.h
 * @brief Translates a native WebRTC failure into an application recovery category.
 */

#ifndef XOS_RTC_NATIVE_ERROR_H
#define XOS_RTC_NATIVE_ERROR_H

#include "result.h"

#include <api/rtc_error.h>

#include <string_view>

namespace XOS::Rtc::Detail {

/**
 * @brief Retain the failing operation and native diagnostic.
 * @param operation Application-visible operation being performed.
 * @param failure Native rejection from that operation.
 * @return Owned diagnostic safe to inspect after the session is released.
 */
[[nodiscard]] inline Error FromNative(std::string_view operation, const webrtc::RTCError& failure) {
    using Native   = webrtc::RTCErrorType;
    ErrorCode code = ErrorCode::BACKEND;
    switch (failure.type()) {
    case Native::INVALID_PARAMETER:
    case Native::INVALID_RANGE:
    case Native::SYNTAX_ERROR:      code = ErrorCode::INVALID_ARGUMENT; break;
    case Native::INVALID_STATE:     code = ErrorCode::INVALID_STATE; break;
    case Native::NETWORK_ERROR:     code = ErrorCode::CONNECTION_FAILED; break;
    default:                        break;
    }
    return {code, std::string(operation) + ": " + failure.message()};
}

}

#endif
