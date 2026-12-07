/**
 * @file test-event-looper.cc
 * @brief Verifies cross-thread tasks and timers on a real Android ALooper.
 */

#include "../../../../../common/diagnostics/check.h"
#include "../../../../../common/thread/event-looper.h"
#include "../../../../../common/timer/timer.h"
#include "../event-looper-pressure.h"

#include <android/looper.h>

namespace XOS::Common::Tests {

/**
 * @brief Check unsupported attachment, callback delivery, shutdown and reattachment.
 */
void TestAndroidEventLooper() {
    CHECK(!ALooper_forThread());
    const auto unsupported = EventLooper::Create(EventLooper::Mode::HOST);
    CHECK(!unsupported && unsupported.GetError() == std::errc::operation_not_supported);
    CHECK(ALooper_prepare(0));

    for (int iteration = 0; iteration < 2; ++iteration) {
        auto created = EventLooper::Create(EventLooper::Mode::HOST, 32);
        CHECK(created);
        auto& loop = *created.GetValue();
        CHECK(loop.GetHostDescriptor() == -1);
        const auto run = loop.Run();
        CHECK(!run && run.GetError() == std::errc::operation_not_supported);
        CheckEventLooperPressure(loop, [&](const auto& done) {
            const auto deadline = Deadline::After(std::chrono::seconds(5));
            while (!done()) {
                CHECK(!deadline.IsExpired());
                CHECK(ALooper_pollOnce(100, nullptr, nullptr, nullptr) != ALOOPER_POLL_ERROR);
            }
        });
        CHECK(!loop.GetTaskRunner().TryPost(SequencedTaskRunner::Task([] { CHECK(false); })));
    }
}

}  // namespace XOS::Common::Tests
