/**
 * @file test-functional.cc
 * @brief Exercises Common's functional contracts.
 */

#include "../../../../common/diagnostics/check.h"
#include "../../../../common/functional/once-callback.h"
#include "../../../../common/functional/scope-exit.h"

#include <memory>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>

namespace XOS::Common::Tests {

/**
 * @brief Verify once callbacks and scope cleanup ownership.
 */
void TestFunctional() {
    static_assert(!std::is_constructible_v<OnceCallback<const std::string&()>, decltype([] {
                                               return std::string{};
                                           })>);
    auto                            pointer = std::make_unique<int>(11);
    XOS::Common::OnceCallback<int(int&)> once(
        [capture = std::move(pointer)](int& value) { return value += *capture; });
    auto moved = std::move(once);
    int  value = 2;
    CHECK(!once && std::move(moved).Run(value) == 13 && !moved);
    try {
        static_cast<void>(std::move(moved).Run(value));
        CHECK(false);
    } catch (const std::bad_function_call&) {
    }
    XOS::Common::OnceCallback<void()> failing([] { throw std::runtime_error("callback failure"); });
    try {
        std::move(failing).Run();
        CHECK(false);
    } catch (const std::runtime_error&) {
        CHECK(!failing);
    }

    // Move transfers cleanup and Release disarms the remaining owner.
    int cleanups = 0;
    try {
        XOS::Common::ScopeExit cleanup([&]() noexcept { ++cleanups; });
        auto              movedCleanup = std::move(cleanup);
        throw std::runtime_error("scope exit");
    } catch (const std::runtime_error&) {
        CHECK(cleanups == 1);
    }
    {
        XOS::Common::ScopeExit cleanup([&]() noexcept { ++cleanups; });
        cleanup.Release();
    }
    CHECK(cleanups == 1);
}

}  // namespace XOS::Common::Tests
