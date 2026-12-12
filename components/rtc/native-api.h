/**
 * @file native-api.h
 * @brief Selects the utility namespace used by the target WebRTC headers.
 */

#ifndef XOS_RTC_NATIVE_API_H
#define XOS_RTC_NATIVE_API_H

/*
 * xmake's release mode sets NDEBUG after target flags. The OHOS SDK uses debug
 * layouts in WebRTC and Abseil, so restore its configuration before any headers.
 */
#if defined(XOS_RTC_WEBRTC_M120) && defined(NDEBUG)
#undef NDEBUG
#endif

#include <api/scoped_refptr.h>

namespace XOS::Rtc::Detail {

/*
 * The OpenHarmony port predates the upstream move of rtc_base types into webrtc.
 * Keep source and binary types identical on both sides of the native API.
 */
#if defined(XOS_RTC_WEBRTC_M120)
namespace NativeRtc = ::rtc;
#else
namespace NativeRtc = ::webrtc;
#endif

}

#endif
