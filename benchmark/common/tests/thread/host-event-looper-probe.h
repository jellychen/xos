/**
 * @file host-event-looper-probe.h
 * @brief Exercises two dispatch batches on an application-owned event pump.
 */

#ifndef BENCHMARK_COMMON_THREAD_HOST_EVENT_LOOPER_PROBE_H
#define BENCHMARK_COMMON_THREAD_HOST_EVENT_LOOPER_PROBE_H

#include "../../../../common/diagnostics/check.h"
#include "../../../../common/thread/event-looper.h"
#include "../../../../common/timer/timer.h"

#include <array>
#include <chrono>
#include <thread>
#include <utility>

namespace XOS::Common::Tests {

/**
 * @brief Tracks delivery and ownership across multiple native wakeups.
 */
struct HostEventLooperProbe {
    static constexpr std::size_t producer_count_     = 4;   ///< Independent posting threads.
    static constexpr std::size_t posts_per_producer_ = 16;  ///< Tasks and timers per producer.

    EventLooper&                          loop_;        ///< Active host loop.
    std::function<void()>                 complete_;    ///< Test result on the owner.
    std::array<unsigned, producer_count_> received_{};  ///< Expected order for each producer.
    Timer::Handle                         sentinel_;    ///< Far deadline displaced by short timers.
    std::size_t                           remaining_ = producer_count_ * posts_per_producer_;

    /**
     * @brief Check owner-thread dispatch, then stop after the last short timer is delivered.
     */
    void OnTimer() {
        CHECK(EventLooper::Current() == &loop_ && Timer::Current());
        if (--remaining_ == 0) {
            for (const auto count : received_) {
                CHECK(count == posts_per_producer_);
            }
            CHECK(Timer::Current()->Cancel(sentinel_));
            loop_.Quit();
            CHECK(!loop_.GetTaskRunner().TryPost(SequencedTaskRunner::Task([] { CHECK(false); })));
            complete_();
        }
    }
};

/**
 * @brief Submit tasks on multiple threads and register short timers on the native owner.
 * @param loop Attached backend. Its application must drive the native message loop.
 * @param complete Called on the owner after successful delivery and shutdown.
 */
inline void StartHostEventLooperProbe(EventLooper& loop, std::function<void()>&& complete) {
    using Probe = HostEventLooperProbe;
    using namespace std::chrono_literals;
    auto        probe = std::make_shared<Probe>(Probe{loop, std::move(complete), {}, {}});
    auto* const timer = Timer::Current();
    CHECK(timer);
    probe->sentinel_ = timer->SetTimeout([] { CHECK(false); }, 4000);
    CHECK(probe->sentinel_);
    const auto                                      runner = EventLooper::CurrentTaskRunner();
    std::array<std::thread, Probe::producer_count_> producers;
    const auto                                      due = Deadline::After(20ms).GetTimePoint();
    for (std::size_t producer = 0; producer < producers.size(); ++producer) {
        producers[producer] = std::thread([runner, probe, due, producer] {
            CHECK(!runner.RunsTasksInCurrentSequence() && !Timer::Current());
            for (std::size_t id = 0; id < Probe::posts_per_producer_; ++id) {
                CHECK(runner.TryPostAt(
                    SequencedTaskRunner::Task([runner, probe, due, producer, id] {
                        CHECK(runner.RunsTasksInCurrentSequence());
                        CHECK(EventLooper::Current() == &probe->loop_);
                        CHECK(Deadline::Clock::now() >= due);
                        CHECK(probe->received_[producer]++ == id);
                        const auto earliest = Deadline::After(3ms);
                        CHECK(
                            Timer::Current()->SetTimeout(
                                [probe, earliest] {
                                    CHECK(earliest.IsExpired());
                                    probe->OnTimer();
                                },
                                4));
                    }),
                    due));
            }
        });
    }
    for (auto& producer : producers) {
        producer.join();
    }
}

}  // namespace XOS::Common::Tests

#endif  // BENCHMARK_COMMON_THREAD_HOST_EVENT_LOOPER_PROBE_H
