/**
 * @file test-deadline.cc
 * @brief Exercises Common's time contracts.
 */

#include "../../../../common/diagnostics/check.h"
#include "../../../../common/time/deadline.h"

namespace XOS::Common::Tests {

/**
 * @brief Verify monotonic saturation and expiry at exact boundaries.
 */
void TestDeadline() {
    using TimePoint = XOS::Common::Deadline::TimePoint;
    using Duration  = XOS::Common::Deadline::Duration;
    constexpr TimePoint kNow(Duration(3));
    static_assert(XOS::Common::Deadline::After(Duration(5), kNow).Remaining(kNow) == Duration(5));
    static_assert(XOS::Common::Deadline::After(Duration(-1), kNow).IsExpired(kNow));
    static_assert(
        XOS::Common::Deadline::After(Duration::max(), kNow).GetTimePoint() == TimePoint::max());
    static_assert(
        XOS::Common::Deadline(TimePoint::max()).Remaining(TimePoint::min()) == Duration::max());
}

}  // namespace XOS::Common::Tests
