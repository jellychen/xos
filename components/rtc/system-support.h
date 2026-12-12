/**
 * @file system-support.h
 * @brief Reports whether the linked RTC component can open a session.
 */

#ifndef XOS_RTC_SYSTEM_SUPPORT_H
#define XOS_RTC_SYSTEM_SUPPORT_H

#include "../../common/types/system-support.h"

namespace XOS::Rtc {

/**
 * @brief Check the linked backend without starting a worker, device or network connection.
 * @return SUPPORTED with a native WebRTC backend or UNSUPPORTED without one.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}

#endif
