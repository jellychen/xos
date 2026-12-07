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
namespace {

/**
 * @brief Reattach from a discarded task's destructor and verify the new registration still wakes.
 */
void CheckReattachDuringShutdown() {
    using namespace std::chrono_literals;
    using Task = SequencedTaskRunner::Task;
    auto old   = EventLooper::Create(EventLooper::Mode::HOST);
    CHECK(old);
    std::unique_ptr<EventLooper> replacement;
    const auto                   reattach = [&](bool*) noexcept {
        auto created = EventLooper::Create(EventLooper::Mode::HOST);
        CHECK(created);
        replacement = std::move(created).GetValue();
    };
    bool marker = false;
    CHECK(old.GetValue()->GetTaskRunner().TryPost(
        Task([guard = std::unique_ptr<bool, decltype(reattach)>(&marker, reattach)] {
            static_cast<void>(guard);
            CHECK(false);
        })));
    old.GetValue().reset();
    CHECK(replacement && EventLooper::Current() == replacement.get());
    bool dispatched = false;
    CHECK(replacement->GetTaskRunner().TryPost(
        Task([&] { CHECK(Timer::Current()->SetTimeout([&] { dispatched = true; }, 5)); })));
    const auto deadline = Deadline::After(3s);
    while (!dispatched) {
        CHECK(!deadline.IsExpired());
        CHECK(ALooper_pollOnce(100, nullptr, nullptr, nullptr) != ALOOPER_POLL_ERROR);
    }
}

}  // namespace

/**
 * @brief Check unsupported attachment, callback delivery, shutdown and reattachment.
 */
void TestAndroidEventLooper() {
    using namespace std::chrono_literals;
    using Task = SequencedTaskRunner::Task;
    CHECK(!ALooper_forThread());
    const auto unsupported = EventLooper::Create(EventLooper::Mode::HOST);
    CHECK(!unsupported && unsupported.GetError() == std::errc::operation_not_supported);
    CHECK(ALooper_prepare(0));
    CheckReattachDuringShutdown();

    {
        auto created = EventLooper::Create(EventLooper::Mode::HOST);
        CHECK(created);
        const auto runner = EventLooper::CurrentTaskRunner();
        auto&      timer  = *Timer::Current();
        const auto late   = timer.SetTimeout([] { CHECK(false); }, 30000);
        CHECK(late);
        // Let the host arm a long wait before a different thread inserts earlier work.
        CHECK(ALooper_pollOnce(0, nullptr, nullptr, nullptr) != ALOOPER_POLL_ERROR);
        bool        fired = false;
        std::thread producer([&] {
            std::this_thread::sleep_for(20ms);
            CHECK(runner.TryPost(Task([&] {
                CHECK(timer.SetTimeout(
                    [&] {
                        CHECK(timer.Cancel(late));
                        fired = true;
                    },
                    5));
            })));
        });
        const auto  deadline = Deadline::After(3s);
        while (!fired) {
            CHECK(!deadline.IsExpired());
            CHECK(ALooper_pollOnce(100, nullptr, nullptr, nullptr) != ALOOPER_POLL_ERROR);
        }
        producer.join();
    }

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
