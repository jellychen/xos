/**
 * @file event-bus-tests.cc
 * @brief Exercises event routing, token lifetime, reentrancy, and concurrent delivery.
 */

#include "components/subscriber/event-bus.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

#if defined(__STDCPP_THREADS__) && (!defined(__wasm__) || defined(__wasm_atomics__))
#define XOS_SUBSCRIBER_TEST_THREADS
#include <latch>
#include <thread>
#endif

namespace {

using XOS::Subscriber::EventBus;
using XOS::Subscriber::Subscription;

/**
 * @brief Report a failing test in builds with or without exception support.
 * @param message Diagnostic identifying the failed property.
 */
[[noreturn]] void Fail(const char* message) {
    std::fprintf(stderr, "%s\n", message);
    std::exit(EXIT_FAILURE);
}

/**
 * @brief Keep assertions enabled in debug and release runs.
 * @param condition Property required for the test to pass.
 * @param message Diagnostic identifying the failed property.
 */
void Require(bool condition, const char* message) {
    if (!condition) {
        Fail(message);
    }
}

/**
 * @brief Verify that the shared bus routes the original payload and honors token lifetime.
 */
void TestRoutingAndLifetime() {
    // Use an independent bus and a foreign event type to check isolation in both directions.
    EventBus bus;
    auto&    global   = EventBus::Global();
    auto     payload  = std::make_unique<int>(7);
    int      received = 0;
    {
        auto token = global.Subscribe<std::unique_ptr<int>>(
            [&, offset = std::make_unique<int>(2)](const std::unique_ptr<int>& value) {
                Require(&value == &payload, "Publish copied the event");
                received += *value + *offset;
            });
        auto moved = std::move(token);
        Require(!token.IsActive() && moved.IsActive(), "Move did not transfer the registration");
        bus.Publish(payload);
        global.Publish(*payload);
        Require(received == 0, "Delivery crossed a bus or type boundary");
        global.Publish(payload);
        Require(received == 9, "Shared bus missed the event");
    }
    global.Publish(payload);
    Require(received == 9, "Destroying the token did not unsubscribe");

    // An expired registry leaves its remaining tokens safe to query and cancel.
    Subscription expired;
    {
        EventBus temporary;
        expired = temporary.Subscribe<int>([](int) {});
        Require(expired.IsActive(), "New token is inactive");
    }
    expired.Unsubscribe();
    Require(!expired.IsActive(), "Token survived destruction of its bus");
}

/**
 * @brief Verify that new registrations resume delivery after the last listener leaves.
 */
void TestEmptyBusTransitions() {
    EventBus bus;
    int      received = 0;
    auto     first    = bus.Subscribe<int>([&](int value) { received += value; });
    bus.Publish(1);
    first.Unsubscribe();
    bus.Publish(2);
    auto second = bus.Subscribe<long>([&](long value) { received += static_cast<int>(value); });
    bus.Publish(4L);
    bus.Close();
    bus.Publish(8L);
    Require(received == 5 && !second.IsActive(), "Invalid empty bus transition");
}

/**
 * @brief Verify that shrinking and regrowing a listener list preserves registration order.
 */
void TestListenerListTransitions() {
    EventBus         bus;
    std::vector<int> calls;
    auto             first = bus.Subscribe<int>([&](int) { calls.push_back(1); });
    auto             last  = bus.Subscribe<int>([&](int) { calls.push_back(2); });

    // Publish twice to establish a cached snapshot before shrinking its authoritative list.
    bus.Publish(0);
    bus.Publish(0);
    first.Unsubscribe();
    bus.Publish(0);
    first = bus.Subscribe<int>([&](int) { calls.push_back(3); });
    bus.Publish(0);
    first.Unsubscribe();
    bus.Publish(0);
    Require(calls == std::vector{1, 2, 1, 2, 2, 2, 3, 2}, "Listener-list order changed");
}

/**
 * @brief Verify self-removal, removal of a pending listener, and nested same-type publishes.
 */
void TestReentrantDelivery() {
    EventBus         bus;
    std::vector<int> calls;
    Subscription     first;
    Subscription     removed;
    Subscription     added;

    // The first callback changes the live list before taking a new dispatch snapshot.
    first          = bus.Subscribe<int>([&](int value) {
        calls.push_back(value);
        first.Unsubscribe();
        removed.Unsubscribe();
        added = bus.Subscribe<int>([&](int addedValue) { calls.push_back(addedValue + 100); });
        bus.Publish(value + 1);
    });
    removed        = bus.Subscribe<int>([](int) { Fail("Cancelled listener ran"); });
    auto remaining = bus.Subscribe<int>([&](int value) { calls.push_back(value + 10); });

    bus.Publish(1);
    bus.Publish(3);
    Require(calls == std::vector{1, 12, 102, 11, 13, 103}, "Invalid reentrant delivery order");
}

/**
 * @brief Verify null function pointers are rejected in either exception mode.
 */
void TestNullCallback() {
    EventBus bus;
    void (*const invalid)(const int&) = nullptr;
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    try {
        static_cast<void>(bus.Subscribe<int>(invalid));
    } catch (const std::invalid_argument&) {
        return;
    }
    Fail("Subscribe accepted a null callback");
#else
    Require(!bus.Subscribe<int>(invalid).IsActive(), "Subscribe accepted a null callback");
#endif
}

/**
 * @brief Verify that capture destruction can reenter the bus during token replacement.
 */
void TestCaptureDestruction() {
    EventBus bus;
    int      received = 0;
    auto     observer = bus.Subscribe<int>([&](int value) { received += value; });
    // Replacing the old token releases its last capture and publishes from the deleter.
    auto capture  = std::shared_ptr<int>(new int(5), [&](int* value) {
        bus.Publish(*value);
        delete value;
    });
    auto replaced = bus.Subscribe<long>([capture = std::move(capture)](long) {});
    // Repeated publishes prime the reusable snapshot before replacing the token.
    auto retained = bus.Subscribe<long>([](long) {});
    bus.Publish(0L);
    bus.Publish(0L);
    replaced = bus.Subscribe<unsigned>([](unsigned) {});
    Require(received == 5 && replaced.IsActive(), "Replacing a token did not release its callback");
}

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
/**
 * @brief Verify that delivery continues when a callback throws.
 */
void TestCallbackFailure() {
    EventBus bus;
    int      received = 0;
    auto     failing  = bus.Subscribe<int>([](int value) { throw value; });
    auto     observer = bus.Subscribe<int>([&](int value) { received = value; });
    try {
        bus.Publish(42);
    } catch (int value) {
        Require(value == 42 && received == 42, "Callback failure interrupted delivery");
        return;
    }
    Fail("Publish dropped the callback exception");
}
#endif

#if defined(XOS_SUBSCRIBER_TEST_THREADS)
/**
 * @brief Verify concurrent entry and cancellation while two snapshots are in flight.
 */
void TestConcurrentCancellation() {
    EventBus         bus;
    std::latch       entered(2);
    std::latch       release(1);
    std::atomic<int> finished{0};
    std::atomic<int> cancelledCalls{0};

    // Both publishers must enter the same callback before either can complete.
    auto        blocking  = bus.Subscribe<int>([&](int) {
        entered.count_down();
        release.wait();
        ++finished;
    });
    auto        cancelled = bus.Subscribe<int>([&](int) { ++cancelledCalls; });
    std::thread first([&] { bus.Publish(1); });
    std::thread second([&] { bus.Publish(2); });
    entered.wait();

    // Repeated cancellation on the same stable token must be safe and must return
    // before the already selected callbacks are released.
    std::thread canceller([&] {
        blocking.Unsubscribe();
        cancelled.Unsubscribe();
    });
    blocking.Unsubscribe();
    cancelled.Unsubscribe();
    canceller.join();
    const bool stillActive = blocking.IsActive() || cancelled.IsActive();
    release.count_down();
    first.join();
    second.join();
    Require(!stillActive && finished == 2 && cancelledCalls == 0, "Concurrent cancellation failed");
}

/**
 * @brief Stress same-type registration changes while several threads publish.
 */
void TestConcurrentRegistration() {
    EventBus                 bus;
    constexpr int            kThreadCount  = 4;
    constexpr int            kPublishCount = 1000;
    std::atomic<int>         delivered{0};
    auto                     stable = bus.Subscribe<int>([&](int) { ++delivered; });
    std::latch               start(kThreadCount);
    std::vector<std::thread> workers;
    for (int index = 0; index < kThreadCount; ++index) {
        workers.emplace_back([&] {
            start.arrive_and_wait();
            for (int iteration = 0; iteration < kPublishCount; ++iteration) {
                auto transient = bus.Subscribe<int>([](int) {});
                bus.Publish(iteration);
            }
        });
    }
    for (auto& worker : workers) {
        worker.join();
    }
    Require(
        delivered == kThreadCount * kPublishCount, "A stable listener missed concurrent events");
}

/**
 * @brief Race assignment, construction, cancellation, lookup, and publishing on one token.
 */
void TestConcurrentTokenTransfers() {
    EventBus         bus;
    Subscription     token;
    constexpr int    kIterations = 2000;
    std::atomic<int> calls{0};
    std::latch       start(3);

    // Each thread uses the same public token throughout the race.
    std::thread assigning([&] {
        start.arrive_and_wait();
        for (int iteration = 0; iteration < kIterations; ++iteration) {
            token = bus.Subscribe<int>([&](int) { ++calls; });
        }
    });
    std::thread moving([&] {
        start.arrive_and_wait();
        for (int iteration = 0; iteration < kIterations; ++iteration) {
            Subscription captured(std::move(token));
            token = std::move(captured);
        }
    });
    std::thread cancelling([&] {
        start.arrive_and_wait();
        for (int iteration = 0; iteration < kIterations; ++iteration) {
            if (token.IsActive()) {
                token.Unsubscribe();
            }
            bus.Publish(iteration);
        }
    });
    assigning.join();
    moving.join();
    cancelling.join();

    // Replacing or moving a token must never leave a listener without an owner.
    token.Unsubscribe();
    const int before = calls.load();
    bus.Publish(0);
    Require(!token.IsActive() && calls == before, "Concurrent token transfers leaked a listener");
}
#endif

/**
 * @brief Destroy a bus from its callback and verify teardown-time reentry is safe.
 */
void TestDestroyDuringDelivery() {
    auto  owner             = std::make_unique<EventBus>();
    auto* bus               = owner.get();
    bool  released          = false;
    bool  activeDuringClose = true;

    // A capture released by shutdown can reenter the bus while its destructor is running.
    auto resource = std::shared_ptr<int>(new int(3), [&](int* value) {
        released = true;
        bus->Close();
        bus->Publish(*value);
        activeDuringClose = bus->Subscribe<int>([](int) {}).IsActive();
        delete value;
    });
    auto cleanup  = bus->Subscribe<long>([owned = std::move(resource)](long) {});
    auto destroy  = bus->Subscribe<int>([&](int) { owner.reset(); });
    auto pending  = bus->Subscribe<int>([](int) { Fail("Closed bus delivered"); });

    bus->Publish(1);
    Require(released && !activeDuringClose, "Close did not safely release the callback capture");
    Require(
        !cleanup.IsActive() && !destroy.IsActive() && !pending.IsActive(),
        "Closing the bus left a registration active");
}

/**
 * @brief Verify that user-defined copy constructors can destroy the bus during adaptation.
 */
void TestDestroyDuringAdaptation() {
    /**
     * @brief A callable and event payload that resets its bus owner when copied.
     */
    struct ResetOnCopy {
        /**
         * @brief Owner to reset during adaptation.
         */
        std::unique_ptr<EventBus>& bus_;

        /**
         * @brief Borrow the selected owner without resetting it yet.
         * @param owner Owner to reset when a copy is made.
         */
        explicit ResetOnCopy(std::unique_ptr<EventBus>& owner) : bus_(owner) {
        }

        /**
         * @brief Reset the owner while a callable or payload is being copied.
         * @param other Object borrowing the same owner.
         */
        ResetOnCopy(const ResetOnCopy& other) : bus_(other.bus_) {
            bus_.reset();
        }

        /**
         * @brief Fail if the closed bus ever selects this callable.
         */
        void operator()(int) const {
            Fail("Destroyed bus registered a new listener");
        }
    };

    // Both operations must retain the state before calling user constructors.
    auto        owner = std::make_unique<EventBus>();
    ResetOnCopy value(owner);
    auto        token = owner->Subscribe<int>(value);
    Require(!owner && !token.IsActive(), "Callback adaptation did not observe shutdown");
    owner = std::make_unique<EventBus>();
    owner->Post(value);
    Require(!owner, "Payload adaptation did not run the copy constructor");
}

/**
 * @brief Verify that a long chain of nested posts drains across buses with bounded stack use.
 */
void TestDeepPostedDelivery() {
    EventBus      left;
    EventBus      right;
    constexpr int kLastEvent = 50000;
    int           next       = 0;
    bool          inCallback = false;

    // Route the chain back and forth to verify the queue is shared across buses on this thread.
    auto forward = [&](EventBus& target, int value) {
        Require(!inCallback, "Post recursively invoked a callback");
        Require(value == next++, "Post delivered a duplicate or out-of-order event");
        inCallback = true;
        if (value < kLastEvent) {
            target.Post(value + 1);
        }
        inCallback = false;
    };
    auto fromLeft  = left.Subscribe<int>([&](int value) { forward(right, value); });
    auto fromRight = right.Subscribe<int>([&](int value) { forward(left, value); });
    left.Post(0);
    Require(next == kLastEvent + 1, "Post failed to drain the full event chain");
}

/**
 * @brief Verify that queued events own payloads, skip closed buses, and survive callback failure.
 */
void TestPostedOwnershipAndFailure() {
    EventBus         source;
    EventBus         closed;
    std::vector<int> calls;
    auto dropped = closed.Subscribe<int>([](int) { Fail("Closed bus delivered an owned event"); });
    auto payload = source.Subscribe<std::unique_ptr<int>>(
        [&](const std::unique_ptr<int>& value) { calls.push_back(*value); });
    auto posting = source.Subscribe<int>([&](int) {
        closed.Post(0);
        source.Post(std::make_unique<int>(1));
        source.Post(std::make_unique<int>(2));
        closed.Close();
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
        throw 3;
#endif
    });

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    bool reported = false;
    try {
        source.Post(0);
    } catch (int value) {
        reported = value == 3;
    }
    Require(reported, "Post did not report the callback failure");
#else
    source.Post(0);
#endif
    // A subsequent post verifies that the queue remains usable after draining.
    source.Post(std::make_unique<int>(3));
    Require(calls == std::vector{1, 2, 3}, "Posts were lost or reordered");
}

/**
 * @brief Verify stack-backed post ownership and reentry from an owned payload's destructor.
 */
void TestPostedLifetimeAndOrder() {
    EventBus         bus;
    std::vector<int> calls;
    int              original = 1;
    auto             listener = bus.Subscribe<int>([&](const int& value) {
        original = 0;
        calls.push_back(value);
        if (value == 1) {
            int successor = 3;
            bus.Post(successor);
            successor = 0;
        }
    });
    bus.Post(original);
    Require(calls == std::vector{1, 3}, "Post borrowed the caller's data");
    calls.clear();
    original = 1;

    // The root payload's destructor posts after event 1 was queued, but before it runs.
    auto deleter = [&](int* value) {
        bus.Post(*value);
        delete value;
    };
    using Owned  = std::unique_ptr<int, decltype(deleter)>;
    auto posting = bus.Subscribe<Owned>([&](const Owned&) { bus.Post(original); });
    bus.Post(Owned(new int(2), deleter));
    Require(calls == std::vector{1, 2, 3}, "Payload destruction changed the post order");
}

}  // namespace

/**
 * @brief Run the subscriber regression suite.
 * @return Zero after all applicable tests pass.
 */
int main() {
    Require(
        XOS::Subscriber::IsCurrentSystemSupported() == XOS::SystemSupport::SUPPORTED,
        "The active bus must report supported");
    TestRoutingAndLifetime();
    TestEmptyBusTransitions();
    TestListenerListTransitions();
    TestReentrantDelivery();
    TestCaptureDestruction();
    TestNullCallback();
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    TestCallbackFailure();
#endif
#if defined(XOS_SUBSCRIBER_TEST_THREADS)
    TestConcurrentCancellation();
    TestConcurrentRegistration();
    TestConcurrentTokenTransfers();
#endif
    TestDestroyDuringDelivery();
    TestDestroyDuringAdaptation();
    TestDeepPostedDelivery();
    TestPostedOwnershipAndFailure();
    TestPostedLifetimeAndOrder();
    std::puts("subscriber tests passed");
    return 0;
}
