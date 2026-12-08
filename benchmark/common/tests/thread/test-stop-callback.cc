/**
 * @file test-stop-callback.cc
 * @brief Verifies that portable and native stop callbacks preserve reference semantics.
 */

#include "../../../../common/diagnostics/check.h"
#include "../../../../common/thread/stop-token.h"

#include <array>
#include <thread>
#include <utility>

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

#if !COMMON_USE_STD_STOP_TOKEN
/**
 * @brief Reassigns the caller's token while the callback is being stored.
 */
class RebindingCallback final {
public:

    /**
     * @brief Retain the references and replacement to apply on move.
     * @param token Caller's token being borrowed by registration.
     * @param replacement State to put in the caller's token.
     * @param calls Counter incremented by invocation.
     */
    RebindingCallback(StopToken& token, const StopToken& replacement, unsigned& calls) noexcept
        : token_(token), replacement_(replacement), calls_(calls) {
    }

    /**
     * @brief Change the caller's token during registration.
     * @param other Temporary callable being stored.
     */
    RebindingCallback(RebindingCallback&& other) noexcept
        : token_(other.token_), calls_(other.calls_) {
        token_ = std::move(other.replacement_);
    }

    /**
     * @brief Count one delivered stop notification.
     */
    void operator()() noexcept {
        ++calls_;
    }

private:

    StopToken& token_;        ///< Caller's original token.
    StopToken  replacement_;  ///< Value taken when this callable is moved.
    unsigned&  calls_;        ///< Invocation count owned by the test.
};

/**
 * @brief Keep registration and stop decisions on the state originally selected by the token.
 */
void CheckRebindingDuringRegistration() {
    StopSource stopped;
    CHECK(stopped.request_stop());
    for (const auto& replacement : std::array{StopToken{}, stopped.get_token()}) {
        StopSource                      source;
        auto                            token = source.get_token();
        unsigned                        calls = 0;
        StopCallback<RebindingCallback> callback(
            token, RebindingCallback(token, replacement, calls));
        CHECK(token == replacement && calls == 0);
        CHECK(source.request_stop() && calls == 1);
    }
}
#endif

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
#if !COMMON_USE_STD_STOP_TOKEN
    CheckRebindingDuringRegistration();
#endif
}

}  // namespace XOS::Common::Tests
