/**
 * @file unsupported-tests.cc
 * @brief Verify the inactive event bus without depending on the hosted C++ runtime.
 */

#include "components/subscriber/event-bus.h"

#ifndef XOS_SUBSCRIBER_UNSUPPORTED
#error The SDK must export the same event bus configuration as the library.
#endif

namespace {

/**
 * @brief Detect attempts to retain a callback or an event on an inactive bus.
 */
struct Tracked {
    /**
     * @brief Counts user code executed by the bus.
     */
    int& calls_;

    /**
     * @brief Borrow the test counter.
     * @param calls Number of copies or invocations seen so far.
     */
    explicit Tracked(int& calls) : calls_(calls) {
    }

    /**
     * @brief Record a copy.
     * @param other Source sharing the same counter.
     */
    Tracked(const Tracked& other) : calls_(other.calls_) {
        ++calls_;
    }

    /**
     * @brief Record an unexpected delivery.
     */
    void operator()(const Tracked&) const {
        ++calls_;
    }
};

}  // namespace

/**
 * @brief Check both local and global endpoints, including repeated cancellation and closure.
 * @return Zero when neither endpoint admits a registration or touches its arguments.
 */
int main() {
    using namespace XOS::Subscriber;
    if (IsCurrentSystemSupported() != XOS::SystemSupport::UNSUPPORTED) {
        return 1;
    }

    int      calls = 0;
    Tracked  tracked(calls);
    EventBus local;
    auto&    global = EventBus::Global();
    auto     token  = local.Subscribe<Tracked>(tracked);
    local.Publish(tracked);
    local.Post(tracked);
    Subscription moved(static_cast<Subscription&&>(token));
    if (token.IsActive() || moved.IsActive()) {
        return 2;
    }
    moved = global.Subscribe<Tracked>(tracked);
    global.Publish(tracked);
    global.Post(tracked);
    if (moved.IsActive() || calls != 0) {
        return 3;
    }
    moved.Unsubscribe();
    moved.Unsubscribe();
    global.Close();
    global.Close();
    return global.Subscribe<Tracked>(tracked).IsActive() || calls != 0;
}
