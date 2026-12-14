/**
 * @file system-support.h
 * @brief Animation system capability query.
 */

#ifndef XOS_RAF_SYSTEM_SUPPORT_H
#define XOS_RAF_SYSTEM_SUPPORT_H

#include "../../common/types/system-support.h"

namespace XOS::Animation {

/**
 * @brief Report native frame and display capabilities without scheduling work.
 * @return Full, partial or unavailable support in the current build and system.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}

#endif
