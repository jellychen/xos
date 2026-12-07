/**
 * @file test-stop-callback.cc
 * @brief Verifies that portable and native stop callbacks preserve reference semantics.
 */

#include "../../../../common/diagnostics/check.h"
#include "../../../../common/thread/stop-token.h"

#include <thread>

namespace XOS::Common::Tests {
namespace {

/**
 * @brief Borrowed callback that can be invoked only as an lvalue.
 */
struct LvalueCallback {
    unsigned        calls_ = 0;  ///< Number of calls on the original object.
    std::thread::id caller_;     ///< Thread that made the last call.

    /**
     * @brief Record invocation on the referenced object.
     */
    void operator()() & noexcept {
        ++calls_;
        caller_ = std::this_thread::get_id();
    }

    /**
     * @brief Disallow treating the referenced object as an rvalue.
     */
    void operator()() && = delete;
};

}  // namespace

/**
 * @brief Invoke a borrowed callback on the requesting thread or during late registration.
 */
void TestStopCallbacks() {
    StopSource                    source;
    const auto                    token = source.get_token();
    LvalueCallback                callback;
    StopCallback<LvalueCallback&> first(token, callback);
    std::thread                   worker([&] {
        CHECK(source.request_stop());
        CHECK(callback.calls_ == 1 && callback.caller_ == std::this_thread::get_id());
        CHECK(!source.request_stop());
    });
    worker.join();

    StopCallback<LvalueCallback&> late(token, callback);
    CHECK(callback.calls_ == 2 && callback.caller_ == std::this_thread::get_id());
}

}  // namespace XOS::Common::Tests
