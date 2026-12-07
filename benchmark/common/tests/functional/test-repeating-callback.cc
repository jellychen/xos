/**
 * @file test-repeating-callback.cc
 * @brief Verifies sharing, invocation and reentrant target lifetime.
 */

#include "../../../../common/functional/repeating-callback.h"
#include "../../../../common/diagnostics/check.h"

#include <memory>
#include <utility>

namespace XOS::Common::Tests {

/**
 * @brief Exercise repeatable lvalue invocation without copying mutable or move-only captures.
 */
void TestRepeatingCallback() {
    const RepeatingCallback<void()> empty(static_cast<void (*)()>(nullptr));
    CHECK(!empty);
    try {
        empty.Run();
        CHECK(false);
    } catch (const std::bad_function_call&) {
    }

    RepeatingCallback<int(int)> original(
        [counter = std::make_unique<int>(1)](int step) { return *counter += step; });
    auto shared = original;
    CHECK(original.Run(2) == 3 && shared.Run(3) == 6);
    const auto moved = std::move(original);
    CHECK(!original && moved.Run(1) == 7);

    RepeatingCallback<void()> reentrant;
    auto                      token    = std::make_shared<int>(19);
    const std::weak_ptr<int>  retained = token;
    reentrant                          = RepeatingCallback<void()>([&, held = std::move(token)] {
        reentrant = {};
        CHECK(*held == 19 && !retained.expired());
    });
    reentrant.Run();
    CHECK(!reentrant && retained.expired());
}

}  // namespace XOS::Common::Tests
