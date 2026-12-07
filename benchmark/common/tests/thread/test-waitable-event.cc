/**
 * @file test-waitable-event.cc
 * @brief Tests multi-event selection, signal delivery and timed registration cleanup.
 */

#include "../../../../common/thread/waitable-event.h"
#include "../../../../common/thread/run-loop.h"
#include "../../../../common/thread/waitable-event-watcher.h"
#include "../../../../common/diagnostics/check.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <memory>
#include <mutex>
#include <thread>

namespace XOS::Common::Detail {

/**
 * @brief Observes registration so delivery followed by reset can be tested deterministically.
 */
class WaitableEventTestPeer final {
public:

    /**
     * @brief Wait for the specified minimum number of registered waiters.
     * @param event Event whose wait list is being tested.
     * @param multiple Require at least two registrations when true, otherwise one.
     */
    static void WaitForRegistration(WaitableEvent& event, bool multiple = false) {
        const auto limit = Deadline::After(std::chrono::seconds(5));
        for (;;) {
            {
                const std::lock_guard lock(event.mutex_);
                if (event.first_waiter_ &&
                    (!multiple || event.first_waiter_ != event.last_waiter_)) {
                    return;
                }
            }
            CHECK(!limit.IsExpired());
            std::this_thread::yield();
        }
    }

    /**
     * @brief Observe whether a timed wait left a registration behind.
     * @param event Event whose list is being tested.
     * @return True if a registration is still linked.
     */
    [[nodiscard]] static bool HasRegistration(WaitableEvent& event) {
        const std::lock_guard lock(event.mutex_);
        return event.first_waiter_ != nullptr;
    }
};

}  // namespace XOS::Common::Detail

namespace XOS::Common::Tests {
namespace {

using namespace std::chrono_literals;
using Mode = WaitableEvent::ResetMode;

/**
 * @brief Choose the lowest pending input index and consume only automatic signals.
 */
void CheckPendingSignals() {
    const Deadline   expired(Deadline::TimePoint::min());
    WaitableEvent    automatic(Mode::AUTOMATIC, true);
    WaitableEvent    manual(Mode::MANUAL, true);
    const std::array events{&manual, &automatic, &manual, &automatic};

    CHECK(WaitableEvent::WaitMany(events) == 0);
    CHECK(manual.IsSignaled() && manual.IsSignaled());
    manual.Reset();
    CHECK(WaitableEvent::WaitManyUntil(events, expired) == 1);
    CHECK(!WaitableEvent::WaitManyUntil(events, expired));
    automatic.Signal();
    const std::array only{&automatic};
    CHECK(WaitableEvent::WaitMany(only) == 0 && !automatic.IsSignaled());
}

/**
 * @brief Deliver a manual signal to grouped and single waits before reset can clear it.
 */
void CheckManualDeliveryBeforeReset() {
    WaitableEvent    manual(Mode::MANUAL);
    WaitableEvent    other(Mode::AUTOMATIC);
    const std::array both{&other, &manual};
    std::thread      grouped(
        [&] { CHECK(WaitableEvent::WaitManyUntil(both, Deadline::After(5s)) == 1); });
    std::thread single([&] { CHECK(manual.WaitUntil(Deadline::After(5s))); });
    Detail::WaitableEventTestPeer::WaitForRegistration(manual, true);
    manual.Signal();
    manual.Reset();
    grouped.join();
    single.join();
    CHECK(!manual.IsSignaled() && !other.IsSignaled());
}

/**
 * @brief Choose the oldest eligible waiter for automatic delivery across both APIs.
 */
void CheckAutomaticWaiterOrder() {
    WaitableEvent    automatic(Mode::AUTOMATIC);
    WaitableEvent    other(Mode::AUTOMATIC);
    WaitableEvent    singleDone(Mode::MANUAL);
    const std::array both{&automatic, &other};
    std::thread      single([&] {
        CHECK(automatic.WaitUntil(Deadline::After(5s)));
        singleDone.Signal();
    });
    Detail::WaitableEventTestPeer::WaitForRegistration(automatic);
    std::thread grouped(
        [&] { CHECK(WaitableEvent::WaitManyUntil(both, Deadline::After(5s)) == 1); });
    Detail::WaitableEventTestPeer::WaitForRegistration(automatic, true);
    automatic.Signal();
    CHECK(singleDone.WaitUntil(Deadline::After(5s)));
    other.Signal();
    grouped.join();
    single.join();
    CHECK(!automatic.IsSignaled() && !other.IsSignaled());
}

/**
 * @brief Keep asynchronous and blocking consumers in one FIFO for an automatic event.
 */
void CheckMixedWaiterOrder() {
    WaitableEvent        automatic(Mode::AUTOMATIC);
    WaitableEvent        other(Mode::AUTOMATIC);
    RunLoop              loop(1);
    WaitableEventWatcher watcher;
    const auto           runner = loop.GetTaskRunner();
    const std::array     both{&automatic, &other};
    bool                 delivered = false;
    CHECK(watcher.StartWatching(
        automatic,
        WaitableEventWatcher::EventCallback([&](WaitableEvent*) { delivered = true; }),
        runner));
    std::thread grouped(
        [&] { CHECK(WaitableEvent::WaitManyUntil(both, Deadline::After(5s)) == 0); });
    Detail::WaitableEventTestPeer::WaitForRegistration(automatic, true);
    automatic.Signal();
    CHECK(loop.RunUntilIdle() == 1 && delivered);
    CHECK(Detail::WaitableEventTestPeer::HasRegistration(automatic));
    automatic.Signal();
    grouped.join();
    CHECK(!automatic.IsSignaled());
}

/**
 * @brief Race two signals against a waiter shared by both events.
 */
void CheckCompetingSignals() {
    WaitableEvent    first(Mode::AUTOMATIC);
    WaitableEvent    second(Mode::AUTOMATIC);
    WaitableEvent    start(Mode::MANUAL);
    const std::array events{&first, &second};
    std::thread      signalFirst([&] {
        start.Wait();
        first.Signal();
    });
    std::thread      signalSecond([&] {
        start.Wait();
        second.Signal();
    });
    std::size_t      winner = events.size();
    std::thread      grouped([&] {
        const auto result = WaitableEvent::WaitManyUntil(events, Deadline::After(5s));
        CHECK(result);
        winner = *result;
    });
    Detail::WaitableEventTestPeer::WaitForRegistration(first);
    Detail::WaitableEventTestPeer::WaitForRegistration(second);
    start.Signal();
    grouped.join();
    signalFirst.join();
    signalSecond.join();
    CHECK(winner < events.size());
    CHECK(!events[winner]->IsSignaled() && events[1 - winner]->IsSignaled());
}

/**
 * @brief Wait on overlapping sets in opposite orders without blocking one another.
 */
void CheckOverlappingWaits() {
    WaitableEvent    first(Mode::AUTOMATIC);
    WaitableEvent    second(Mode::AUTOMATIC);
    WaitableEvent    start(Mode::MANUAL);
    const std::array left{&first, &second};
    const std::array right{&second, &first};
    WaitableEvent*   leftWinner  = nullptr;
    WaitableEvent*   rightWinner = nullptr;
    std::thread      waitLeft([&] {
        start.Wait();
        const auto result = WaitableEvent::WaitManyUntil(left, Deadline::After(5s));
        CHECK(result);
        leftWinner = left[*result];
    });
    std::thread      waitRight([&] {
        start.Wait();
        const auto result = WaitableEvent::WaitManyUntil(right, Deadline::After(5s));
        CHECK(result);
        rightWinner = right[*result];
    });
    start.Signal();
    Detail::WaitableEventTestPeer::WaitForRegistration(first, true);
    Detail::WaitableEventTestPeer::WaitForRegistration(second, true);
    first.Signal();
    second.Signal();
    waitLeft.join();
    waitRight.join();
    CHECK(leftWinner != rightWinner);
    CHECK(!first.IsSignaled() && !second.IsSignaled());
}

/**
 * @brief Remove timed-out registrations and support input sizes beyond native wait limits.
 */
void CheckTimeoutAndLargeSets() {
    WaitableEvent    first(Mode::AUTOMATIC);
    WaitableEvent    second(Mode::AUTOMATIC);
    const std::array both{&first, &second};
    const auto       limit = Deadline::After(4ms);
    CHECK(!WaitableEvent::WaitManyUntil(both, limit) && limit.IsExpired());
    CHECK(!Detail::WaitableEventTestPeer::HasRegistration(first));
    CHECK(!Detail::WaitableEventTestPeer::HasRegistration(second));
    first.Signal();
    CHECK(first.IsSignaled());

    constexpr std::size_t                              kCount = 72;
    std::array<std::unique_ptr<WaitableEvent>, kCount> owned;
    std::array<WaitableEvent*, kCount>                 events;
    for (std::size_t index = 0; index < events.size(); ++index) {
        owned[index]  = std::make_unique<WaitableEvent>(Mode::AUTOMATIC);
        events[index] = owned[index].get();
    }
    events.back()->Signal();
    CHECK(WaitableEvent::WaitMany(events) == events.size() - 1);
    CHECK(!events.back()->IsSignaled());
}

}  // namespace

/**
 * @brief Run multi-event ordering, delivery and timeout regressions.
 */
void TestWaitableEventMany() {
    CheckPendingSignals();
    CheckManualDeliveryBeforeReset();
    CheckAutomaticWaiterOrder();
    CheckMixedWaiterOrder();
    CheckCompetingSignals();
    CheckOverlappingWaits();
    CheckTimeoutAndLargeSets();
}

}  // namespace XOS::Common::Tests
