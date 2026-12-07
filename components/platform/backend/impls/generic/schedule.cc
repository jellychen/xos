/**
 * @file schedule.cc
 * @brief Supplies the fallback schedule adapter for platforms without scheduling support.
 */

#include "../../schedule-internal.h"

namespace XOS::Platform::Internal {

/**
 * @brief Returns the immutable set of scheduling operations implemented by this target.
 * @return Reference to the immutable schedule adapter for this target.
 */
const ScheduleAdapter& NativeScheduleAdapter() {
    static const ScheduleAdapter adapter;
    return adapter;
}

}  // namespace XOS::Platform::Internal
