/**
 * @file timer-tests.cc
 * @brief Exercises millisecond deadlines, reentrant callbacks, and bounded dispatch.
 */

#include "common/timer/timer.h"

#include <algorithm>
#include <cstdio>
#include <future>
#include <map>
#include <limits>
#include <memory>
#include <random>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <vector>

namespace {

using XOS::Common::Timer;

/**
 * @brief Test-local monotonic clock in milliseconds.
 */
std::uint64_t now = 0;

/**
 * @brief Return the test's current time.
 * @return Milliseconds advanced by the test.
 */
std::uint64_t ReadTime() noexcept {
    return now;
}

/**
 * @brief Require a condition in debug and release builds.
 * @param condition Condition that must hold.
 * @param message Diagnostic for a failed check.
 * @throws std::runtime_error If condition is false.
 */
void Require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Exercise nested tick, self-cancellation, cancellation of another due callback, and reuse.
 * @param backend Deadline queue to exercise.
 */
void TestReentry(Timer::Backend backend) {
    now = 100;
    Timer         timer(backend, ReadTime);
    Timer         other(backend, ReadTime);
    Timer::Handle interval;
    Timer::Handle sibling;
    Timer::Handle future;
    Timer::Handle added;
    unsigned      calls = 0;

    interval = timer.SetInterval(
        [&, owned = std::string_view("live")] {
            Require(timer.IsValid(interval), "The running interval should still be active");
            Require(timer.Cancel(interval), "The interval should cancel itself");
            Require(!timer.Cancel(interval), "Repeated self-cancellation should fail");
            Require(owned == "live", "Self-cancellation must preserve callback captures");
            Require(timer.Cancel(sibling), "An already-due sibling can be canceled");
            Require(timer.Cancel(future), "A future timer can be canceled from a callback");

            added = timer.SetTimeout([&] { ++calls; }, -1);
            Require(added && added != future, "A reused slot must produce a new handle");
            Require(timer.IsValid(added) && timer.Size() == 1, "The new timer should be active");
            Require(!timer.Cancel(future), "The stale handle must leave the recycled slot alone");
            Require(timer.Tick() == 0, "Nested ticks must return without running callbacks");
            ++calls;
        },
        1);
    sibling = timer.SetTimeout([&] { throw std::runtime_error("Canceled sibling ran"); }, 2);
    future = timer.SetTimeout([&] { throw std::runtime_error("Canceled future timer ran"); }, 1000);
    const auto foreign = other.SetTimeout([] {});
    Require(other.IsValid(foreign), "The other queue should own its own registration");
    Require(!other.Cancel(interval) && !timer.IsValid(foreign), "Foreign handles are invalid");
    Require(!timer.SetTimeout({}, 1) && !timer.Cancel({}), "Empty callbacks and handles fail");

    now = 102;
    Require(timer.Tick() == 1 && calls == 1, "Only the first due callback should run");
    Require(!timer.IsValid(interval), "The self-canceled interval should be invalid");
    Require(timer.Tick() == 1 && calls == 2, "The added timeout should run on the next tick");
    Require(timer.Size() == 0 && !timer.IsValid(added), "Completed timeouts are removed");
}

/**
 * @brief Verify that a one-shot has expired before it registers a replacement.
 * @param backend Deadline queue to exercise.
 */
void TestOneShotReplacement(Timer::Backend backend) {
    now = 800;
    Timer         timer(backend, ReadTime);
    Timer::Handle original;
    Timer::Handle replacement;
    bool          invoked = false;

    original = timer.SetTimeout([&] {
        Require(!timer.Cancel(original), "A running one-shot registration has already expired");
        replacement = timer.SetTimeout([&] { invoked = true; }, 5);
        Require(timer.IsValid(replacement), "A new registration should survive slot reuse");
    });

    Require(timer.Tick() == 1 && !invoked, "The replacement must wait for its own deadline");
    now += 4;
    Require(timer.Tick() == 0 && timer.IsValid(replacement), "The replacement ran early");
    ++now;
    Require(timer.Tick() == 1 && invoked, "The replacement must survive the original invocation");
}

/**
 * @brief Verify interval persistence, skipped periods, exception handling, and late ticks.
 * @param backend Deadline queue to exercise.
 */
void TestIntervalsAndErrors(Timer::Backend backend) {
    now = 10;
    Timer      timer(backend, ReadTime);
    int        observed = 0;
    const auto interval = timer.SetInterval([&, count = 0]() mutable { observed = ++count; }, 0);

    Require(timer.Tick() == 0, "Zero interval must use a positive period");
    now = 1000;
    Require(timer.Tick() == 1 && observed == 1, "An interval should run once after a long pause");
    Require(timer.Tick() == 0, "A second tick at the same timestamp must not repeat it");
    ++now;
    Require(timer.Tick() == 1 && observed == 2, "Mutable callback state must survive rearming");
    Require(timer.Cancel(interval), "The rearmed interval should be cancelable");

    const auto failing =
        timer.SetTimeout([] { throw std::runtime_error("expected callback exception"); });
    const auto survivor = timer.SetTimeout([&] { ++observed; }, 1);
    ++now;
    try {
        timer.Tick();
        throw std::runtime_error("Callback exception was swallowed");
    } catch (const std::runtime_error& error) {
        Require(error.what() == std::string_view("expected callback exception"), error.what());
    }
    Require(!timer.IsValid(failing) && timer.IsValid(survivor), "Remaining callbacks stay queued");
    Require(timer.Tick() == 1 && observed == 3, "Dispatch must resume after an exception");

    now             = std::numeric_limits<std::uint64_t>::max() - 1;
    const auto last = timer.SetInterval([&] { ++observed; }, 1);
    Require(last && !timer.SetTimeout([] {}, 2), "Unrepresentable deadlines must be rejected");
    ++now;
    Require(timer.Tick() == 1 && observed == 4, "The maximum timestamp is still usable");
    Require(!timer.IsValid(last), "An unrepresentable repeat retires the registration");
}

/**
 * @brief Destroy an active queue from a callback and verify dispatch stops safely.
 * @param backend Deadline queue to exercise.
 */
void TestDestroyFromCallback(Timer::Backend backend) {
    now                = 1000;
    auto       timer   = std::make_unique<Timer>(backend, ReadTime);
    const auto destroy = timer->SetTimeout([&] { timer.reset(); });
    const auto pending =
        timer->SetTimeout([] { throw std::runtime_error("Destroyed queue ran"); }, 1);
    ++now;
    Require(destroy && pending && timer->Tick() == 1 && !timer, "Destruction should stop dispatch");
}

/**
 * @brief Cancel a running interval and register another timer from a different caller thread.
 * @param backend Deadline queue to exercise.
 */
void TestOverlappingCalls(Timer::Backend backend) {
    now = 300;
    Timer              timer(backend, ReadTime);
    std::promise<void> started;
    std::promise<void> resume;
    auto               running = started.get_future();
    auto               release = resume.get_future();

    const auto interval = timer.SetInterval(
        [&] {
            started.set_value();
            release.wait();
        },
        1);
    Require(static_cast<bool>(interval), "The concurrency fixture requires an active interval");

    // The test supplies a second caller. The scheduler creates no threads.
    ++now;
    std::size_t invoked = 0;
    std::thread caller([&] { invoked = timer.Tick(); });
    running.wait();
    const bool active   = timer.IsValid(interval);
    const bool canceled = timer.Cancel(interval);
    const auto added    = timer.SetTimeout([] {});
    const auto overlap  = timer.Tick();
    resume.set_value();
    caller.join();

    Require(active && canceled && overlap == 0, "Overlapping calls must serialize dispatch");
    Require(invoked == 1 && !timer.IsValid(interval), "A canceled interval must not rearm");
    Require(added && timer.Tick() == 1 && timer.Size() == 0, "The new timer runs on the next tick");
}

/**
 * @brief Exercise bounded progress across many wheel boundaries against known deadlines.
 * @param backend Deadline queue to exercise.
 */
void TestDeadlinesAndBudget(Timer::Backend backend) {
    now = 15;
    Timer                      timer(backend, ReadTime);
    std::vector<std::uint64_t> expected;
    std::vector<std::uint64_t> observed;
    std::mt19937_64            random(109);
    constexpr std::size_t      kCount  = 4096;
    constexpr std::size_t      kBudget = 7;

    // Mix timers spanning milliseconds to years and remove entries from across the queue.
    for (std::size_t i = 0; i < kCount; ++i) {
        const auto mask     = (std::uint64_t{1} << (i % 62)) - 1;
        const auto delay    = random() & mask;
        const auto deadline = now + delay;
        const auto handle   = timer.SetTimeout(
            [&, deadline] {
                Require(now >= deadline, "A callback ran before its millisecond deadline");
                observed.push_back(deadline);
            },
            static_cast<std::int64_t>(delay));
        Require(static_cast<bool>(handle), "Registration should succeed");
        if (i % 3 == 0) {
            Require(timer.Cancel(handle), "Arbitrary queued entries should be removable");
        } else {
            expected.push_back(deadline);
        }
    }

    std::sort(expected.begin(), expected.end());
    for (const auto deadline : expected) {
        now               = deadline;
        const auto target = std::upper_bound(expected.begin(), expected.end(), now);
        const auto count  = static_cast<std::size_t>(target - expected.begin());
        for (std::size_t attempts = 0; observed.size() < count; ++attempts) {
            Require(attempts < kCount, "Due timers must make progress with a small budget");
            Require(timer.Tick(kBudget) <= kBudget, "A tick exceeded the callback budget");
        }
    }
    Require(expected == observed && timer.Size() == 0, "Callbacks must match the known deadlines");
}

/**
 * @brief A small callable whose copy can invoke a user-defined lifecycle hook.
 */
struct CopyHook {
    /**
     * @brief Bind to a hook that outlives all copies of this object.
     * @param hook Hook invoked on copy if callable.
     */
    explicit CopyHook(Timer::Callback& hook) noexcept : hook_(&hook) {
    }

    /**
     * @brief Copy the callable and run its lifecycle hook.
     * @param other Callable to copy.
     */
    CopyHook(const CopyHook& other) noexcept : hook_(other.hook_) {
        if (*hook_) {
            (*hook_)();
        }
    }

    /**
     * @brief Leave invocation inert so the test can distinguish it from copying.
     */
    void operator()() const noexcept {
    }

    /**
     * @brief Borrowed copy hook.
     */
    Timer::Callback* hook_;
};

/**
 * @brief Verify equal-deadline FIFO, including recycled slots and nested zero-delay registrations.
 * @param backend Deadline queue to exercise.
 */
void TestEqualDeadlineReentry(Timer::Backend backend) {
    now = 64;
    Timer            timer(backend, ReadTime);
    std::vector<int> calls;
    Timer::Handle    sibling;
    Timer::Handle    added;
    const auto       recycled = timer.SetTimeout([] {}, 1000);
    const auto       first    = timer.SetTimeout([&] {
        calls.push_back(1);
        Require(
            timer.Cancel(sibling), "Earlier registration must precede its same-deadline sibling");
        const auto canceled =
            timer.SetTimeout([] { throw std::runtime_error("Canceled child ran"); });
        Require(timer.Cancel(canceled), "Cancel a child from the same callback that created it");
        added = timer.SetTimeout([&] { calls.push_back(3); });
        Require(
            added && !timer.Cancel(canceled), "A stale child handle cannot cancel its replacement");
        Require(timer.Tick() == 0, "Nested ticks must keep the outer registration cutoff");
    });
    sibling = timer.SetTimeout([] { throw std::runtime_error("Canceled sibling ran"); });
    Require(timer.Cancel(recycled), "The unused first slot should be recycled");
    const auto tail = timer.SetTimeout([&] { calls.push_back(2); });

    Require(first && sibling && tail, "The FIFO fixture needs three registrations");
    Require(timer.Tick() == 2 && calls == std::vector<int>{1, 2}, "FIFO must survive slot reuse");
    Require(
        added && timer.Tick(1) == 1 && calls == std::vector<int>{1, 2, 3},
        "A zero-delay child may run with a one-step budget on the next tick");
}

/**
 * @brief Verify that arrivals during a partial wheel cascade preserve older registrations.
 * @param backend Deadline queue to exercise.
 */
void TestArrivalDuringCascade(Timer::Backend backend) {
    now = 0;
    Timer            timer(backend, ReadTime);
    std::vector<int> calls;

    const auto boundary = timer.SetTimeout(
        [&] {
            calls.push_back(1);
            const auto immediate = timer.SetTimeout([&] { calls.push_back(2); });
            const auto later     = timer.SetTimeout([&] { calls.push_back(5); }, 3);
            Require(
                immediate && later && timer.Tick(1) == 0,
                "The new callbacks wait for an outer tick");
        },
        64);
    const auto earliest = timer.SetTimeout([&] { calls.push_back(3); }, 67);
    const auto next     = timer.SetTimeout([&] { calls.push_back(4); }, 67);
    Require(boundary && earliest && next, "The cascade fixture needs three registrations");

    now = 64;
    Require(
        timer.Tick(1) == 1 && calls == std::vector<int>{1}, "One step should claim the boundary");
    now = 67;
    for (std::size_t attempts = 0; timer.Size() > 0; ++attempts) {
        Require(attempts < 8, "A partial cascade must make progress");
        if (attempts == 0) {
            const auto newest = timer.SetTimeout([&] { calls.push_back(6); });
            Require(static_cast<bool>(newest), "New arrivals may share a migrated deadline");
        }
        timer.Tick(1);
    }
    Require(
        calls == std::vector<int>{1, 2, 3, 4, 5, 6},
        "Migration must preserve deadline and FIFO order");
}

/**
 * @brief Exercise null pointers, function references and both callable storage paths.
 * @param backend Deadline queue to exercise.
 */
void TestCallbackStorage(Timer::Backend backend) {
    now = 0;
    Timer timer(backend, ReadTime);
    void (*empty)() = nullptr;
    Require(!timer.SetTimeout(empty) && !timer.SetInterval(empty, 1), "Reject null targets");
    Require(timer.SetTimeout(ReadTime) && timer.Tick() == 1, "Accept a function reference");

    std::size_t value = 0;
    const auto  counter =
        timer.SetInterval([&value, count = std::size_t{0}]() mutable { value = ++count; }, 1);
    for (std::size_t i = 1; i <= 4; ++i) {
        now = i;
        Require(timer.Tick() == 1 && value == i, "Rearming must preserve mutable captures");
    }
    Require(timer.Cancel(counter), "Cancel the inline callable");

    /**
     * @brief Require alignment beyond that of the inline callback buffer.
     */
    class alignas(64) AlignedTarget {
    public:

        /**
         * @brief Record the address used for invocation.
         */
        void operator()() const noexcept {
            *aligned_ = reinterpret_cast<std::uintptr_t>(this) % alignof(AlignedTarget) == 0;
        }

        /**
         * @brief Test result written during invocation.
         */
        bool* aligned_;
    };

    bool aligned = false;
    Require(
        timer.SetTimeout(AlignedTarget{&aligned}) && timer.Tick() == 1 && aligned,
        "Indirect storage must preserve extended alignment");
}

/**
 * @brief Verify callback construction and capture destruction can reenter without holding a lock.
 * @param backend Deadline queue to exercise.
 */
void TestCaptureLifecycle(Timer::Backend backend) {
    now = 200;
    Timer           timer(backend, ReadTime);
    Timer::Callback copyAction;
    Timer::Callback owned  = CopyHook(copyAction);
    unsigned        copies = 0;
    copyAction             = [&] {
        ++copies;
        static_cast<void>(timer.Size());
    };

    const auto copied = timer.SetTimeout(owned, 2);
    Require(
        copied && copies > 0, "An lvalue callback should copy before taking the scheduler lock");
    Require(timer.Cancel(copied), "The copied callable must remain cancelable");

    Timer::Handle fromDestructor;
    std::size_t   observed = 1;
    auto          capture  = std::shared_ptr<int>(new int(7), [&](int* ignored) {
        delete ignored;
        observed       = timer.Size();
        fromDestructor = timer.SetTimeout([] {});
    });
    const auto    canceled = timer.SetTimeout([value = std::move(capture)] { (void)value; }, 100);
    Require(timer.Cancel(canceled), "Cancel the callback owning the final capture reference");
    Require(
        observed == 0 && fromDestructor && timer.Tick() == 1,
        "Capture destruction should see cancellation published and may schedule again");

    const auto moveOnly = timer.SetTimeout([value = std::make_unique<int>(7), &observed] {
        observed = static_cast<std::size_t>(*value);
    });
    Require(moveOnly && timer.Tick() == 1 && observed == 7, "Move-only captures are supported");

    Timer::Handle running;
    Timer::Handle cleanupTimer;
    std::size_t   nested  = 1;
    auto          cleanup = std::shared_ptr<void>(nullptr, [&](void*) {
        cleanupTimer = timer.SetTimeout([&] { ++observed; });
        nested       = timer.Tick();
    });
    running               = timer.SetInterval(
        [&, ownedCleanup = std::move(cleanup)] {
            (void)ownedCleanup;
            Require(timer.Cancel(running), "Self-cancellation must retire the interval");
            Require(!cleanupTimer, "Its captures must stay alive during invocation");
        },
        1);
    Require(static_cast<bool>(running), "The cleanup fixture requires an interval");
    ++now;
    Require(
        timer.Tick() == 1 && nested == 0 && cleanupTimer,
        "Interval capture cleanup may register work without recursively dispatching it");
    Require(timer.Tick(1) == 1 && observed == 8, "Cleanup registration must survive the next tick");

    auto owner = std::make_unique<Timer>(backend, ReadTime);
    copyAction = [&] { owner.reset(); };
    Require(
        !owner->SetTimeout(owned) && !owner,
        "Callable copying may close its queue before registration");
}

/**
 * @brief Verify a self-canceled, throwing interval cannot corrupt its recycled slot.
 * @param backend Deadline queue to exercise.
 */
void TestThrowAfterReplacement(Timer::Backend backend) {
    now = 400;
    Timer            timer(backend, ReadTime);
    Timer::Handle    interval;
    Timer::Handle    replacement;
    std::vector<int> calls;
    interval = timer.SetInterval(
        [&] {
            Require(
                timer.Cancel(interval), "The interval must cancel its own current registration");
            replacement = timer.SetTimeout([&] { calls.push_back(3); });
            Require(
                replacement && !timer.Cancel(interval), "The replacement owns a fresh generation");
            throw std::runtime_error("after replacement");
        },
        1);
    const auto sibling = timer.SetTimeout([&] { calls.push_back(2); }, 2);
    now += 2;
    try {
        timer.Tick();
        throw std::runtime_error("expected throw did not occur");
    } catch (const std::runtime_error& error) {
        Require(error.what() == std::string_view("after replacement"), error.what());
    }

    Require(
        timer.IsValid(sibling) && timer.IsValid(replacement),
        "Exception must retain other registrations");
    timer.Tick();
    Require(
        calls == std::vector<int>{2, 3} && timer.Size() == 0,
        "Outer ticks must recover in queue order");
}

/**
 * @brief Compare interleaved registrations, cancellations and bounded ticks against an ordered
 * model.
 * @param backend Deadline queue to exercise.
 */
void TestInterleavedModel(Timer::Backend backend) {
    now = 0;
    Timer           timer(backend, ReadTime);
    std::mt19937_64 random(0x5CD8CB);
    using Key = std::pair<std::uint64_t, std::size_t>;
    std::map<Key, Timer::Handle> expected;
    std::vector<Key>             registered;
    std::vector<Timer::Handle>   handles;
    std::uint64_t                latest = now;

    for (std::size_t step = 0; step < 20'000; ++step) {
        const auto action = random() % 5;
        if (action < 3) {
            // Repeated deadlines and wheel boundaries make ties common in the model.
            const auto delay = random() % 34;
            latest           = std::max(latest, now);
            const Key  key{latest + delay, registered.size()};
            const auto handle = timer.SetTimeout(
                [&, key] {
                    Require(
                        !expected.empty() && expected.begin()->first == key,
                        "Observed callback differs from the model's earliest FIFO registration");
                    Require(
                        key.first <= latest, "The model observed a callback before its deadline");
                    expected.erase(expected.begin());
                },
                static_cast<std::int64_t>(delay));
            Require(static_cast<bool>(handle), "Model registration failed");
            expected.emplace(key, handle);
            registered.push_back(key);
            handles.push_back(handle);
        } else if (action == 3 && !registered.empty()) {
            const auto index  = random() % registered.size();
            const bool active = expected.erase(registered[index]) != 0;
            Require(
                timer.IsValid(handles[index]) == active, "Handle validity differs from the model");
            Require(timer.Cancel(handles[index]) == active, "Cancellation differs from the model");
        } else {
            // A custom clock can regress. Its prior observations still bound new deadlines.
            if (step % 8 == 0 && now > 0) {
                --now;
            } else {
                now += random() % 7;
            }
            if (!expected.empty()) {
                latest = std::max(latest, now);
            }
            timer.Tick(1 + random() % 8);
        }
        Require(timer.Size() == expected.size(), "The active timer count differs from the model");
        auto expectedDelay = static_cast<std::uint64_t>(Timer::NO_WAKEUP);
        if (!expected.empty()) {
            latest           = std::max(latest, now);
            const auto first = expected.begin()->first.first;
            expectedDelay    = first > latest ? first - latest : 0;
        }
        Require(timer.NextDelay() == expectedDelay, "The wakeup delay differs from the model");
    }

    now    = latest + 34;
    latest = now;
    for (std::size_t attempts = 0; !expected.empty(); ++attempts) {
        Require(attempts < registered.size(), "The model backlog must drain with bounded work");
        timer.Tick(16);
    }
    Require(timer.Size() == 0, "Draining the model must clear the timer queue");
}

/**
 * @brief Query the remaining wait across cancellation, exact expiry, and callback reentry.
 * @param backend Deadline queue to exercise.
 */
void TestNextDelay(Timer::Backend backend) {
    now = 100;
    Timer        timer(backend, ReadTime);
    const Timer& observer = timer;
    unsigned     calls    = 0;
    Require(observer.NextDelay() == Timer::NO_WAKEUP, "An empty queue waits indefinitely");

    const auto canceled = timer.SetTimeout([] {}, 7);
    const auto delayed  = timer.SetTimeout([&] { ++calls; }, 10);
    const auto tied     = timer.SetTimeout([&] { ++calls; }, 10);
    Require(
        canceled && delayed && tied && observer.NextDelay() == 7,
        "The delay must use the earliest pending deadline");
    now += 3;
    Require(observer.NextDelay() == 4 && calls == 0, "Reading delay must not invoke callbacks");
    Require(
        timer.Cancel(canceled) && observer.NextDelay() == 7,
        "Cancel must reveal the next deadline");
    Require(
        timer.Cancel(tied) && observer.NextDelay() == 7,
        "One canceled tie must leave the other live");

    now += 7;
    Require(observer.NextDelay() == 0 && calls == 0, "A timer at its deadline must report zero");
    ++now;
    Require(
        observer.NextDelay() == 0 && timer.Tick() == 1 && calls == 1,
        "An overdue timer must report zero without underflow");
    Require(observer.NextDelay() == Timer::NO_WAKEUP, "A completed one-shot leaves no deadline");

    Timer::Handle child;
    const auto    interval = timer.SetInterval(
        [&] {
            Require(
                observer.NextDelay() == Timer::NO_WAKEUP, "A claimed interval has yet to rearm");
            child = timer.SetTimeout([&] { ++calls; });
            Require(
                child && observer.NextDelay() == 0 && timer.Tick() == 0,
                "A newly due child must be visible while dispatch stays non-reentrant");
        },
        2);
    Require(interval && observer.NextDelay() == 2, "An interval starts with its configured delay");
    now += 2;
    Require(timer.Tick() == 1 && observer.NextDelay() == 0, "The child becomes eligible next tick");
    Require(
        timer.Cancel(child) && observer.NextDelay() == 2, "The rearmed interval has a deadline");
    Require(timer.Cancel(interval), "Cancel the rearmed interval");

    now             = std::numeric_limits<std::uint64_t>::max() - 5;
    const auto last = timer.SetTimeout([] {}, 5);
    Require(
        last && observer.NextDelay() == 5, "The maximum timestamp is distinct from no deadline");
    now += 5;
    Require(observer.NextDelay() == 0 && timer.Tick() == 1, "The maximum timestamp must expire");
    Require(observer.NextDelay() == Timer::NO_WAKEUP, "The queue is empty after its last timer");
}

/**
 * @brief Query both sides of partially migrated wheel buckets without consuming the work budget.
 * @param backend Deadline queue to exercise.
 */
void TestNextDelayDuringCascade(Timer::Backend backend) {
    now = 0;
    Timer      timer(backend, ReadTime);
    const auto stale   = timer.SetTimeout([] {}, 65);
    const auto later   = timer.SetTimeout([] {}, 67);
    const auto earlier = timer.SetTimeout([] {}, 66);
    const auto distant = timer.SetTimeout([] {}, 256);
    Require(stale && later && earlier && distant, "The cascade fixture requires all registrations");
    Require(timer.Cancel(stale) && timer.NextDelay() == 66, "Repair a stale coarse-bucket minimum");

    now = 64;
    Require(
        timer.NextDelay() == 2 && timer.Tick(1) == 0,
        "A wheel boundary is not a callback deadline");
    Require(
        timer.NextDelay() == 2 && timer.NextDelay() == 2,
        "The source bucket can still contain the earliest timer");
    Require(
        timer.Cancel(earlier) && timer.NextDelay() == 3,
        "Cancel can move the earliest to a migrated bucket");
    const auto ready = timer.SetTimeout([] {});
    Require(
        ready && timer.NextDelay() == 0, "A direct arrival can be earlier than migrating timers");

    Require(
        timer.Tick(1) == 1 && timer.NextDelay() == 3,
        "Peeking must not take a timer out of the queue");
    Require(timer.Cancel(later) && timer.NextDelay() == 192, "Skip to the next nonempty level");
    Require(
        timer.Cancel(distant) && timer.NextDelay() == Timer::NO_WAKEUP,
        "Last cancellation clears the wait");
}

}  // namespace

namespace XOS::Common::Tests {

/**
 * @brief Run the same scheduler contract checks against both backends.
 * @throws std::runtime_error If dispatch differs from the expected scheduler behavior.
 */
void TestTimerSchedulers() {
    for (const auto backend : {Timer::Backend::HEAP, Timer::Backend::WHEEL}) {
        TestReentry(backend);
        TestOneShotReplacement(backend);
        TestIntervalsAndErrors(backend);
        TestDestroyFromCallback(backend);
        TestOverlappingCalls(backend);
        TestDeadlinesAndBudget(backend);
        TestEqualDeadlineReentry(backend);
        TestArrivalDuringCascade(backend);
        TestCallbackStorage(backend);
        TestCaptureLifecycle(backend);
        TestThrowAfterReplacement(backend);
        TestInterleavedModel(backend);
        TestNextDelay(backend);
        TestNextDelayDuringCascade(backend);
    }

    Timer timer;
    if (Timer::IsCurrentSystemSupported() == SystemSupport::UNSUPPORTED) {
        Require(
            !timer.SetTimeout([] {}) && timer.Tick() == 0 && timer.NextDelay() == Timer::NO_WAKEUP,
            "Unsupported system timing must leave the default queue inactive");
        return;
    }
    bool       invoked = false;
    const auto handle  = timer.SetTimeout([&] { invoked = true; });
    Require(handle && timer.Tick() == 1 && invoked, "System clock should drive zero-delay timers");
}

}  // namespace XOS::Common::Tests

#ifndef COMMON_TEST_EMBED_TIMER_SUITE
/**
 * @brief Run the scheduler regressions as a standalone test.
 * @return Zero on success or one after reporting a failed check.
 */
int main() {
    try {
        XOS::Common::Tests::TestTimerSchedulers();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "timer tests: %s\n", error.what());
        return 1;
    }
    return 0;
}
#endif
