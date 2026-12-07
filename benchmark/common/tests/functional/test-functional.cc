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
namespace {

/**
 * @brief Verify retired captures observe a fully installed replacement when they reenter.
 */
void CheckReentrantOnceAssignment() {
    OnceCallback<int()> callback;
    int                 result = 0;
    ScopeExit           cleanup([&]() noexcept { result = std::move(callback).Run(); });
    callback = OnceCallback<int()>([previous = std::move(cleanup)] {
        static_cast<void>(previous);
        CHECK(false);
        return 0;
    });

    OnceCallback<int()> replacement([] { return 42; });
    callback = std::move(replacement);
    CHECK(result == 42 && !callback && !replacement);

    auto  nested   = std::make_unique<OnceCallback<int()>>([] { return 17; });
    auto& borrowed = *nested;
    callback       = OnceCallback<int()>([previous = std::move(nested)] {
        static_cast<void>(previous);
        CHECK(false);
        return 0;
    });
    // Replacing the outer callable also destroys the storage that held the source.
    callback = std::move(borrowed);
    CHECK(std::move(callback).Run() == 17 && !callback);
}

}  // namespace

/**
 * @brief Verify once callbacks and scope cleanup ownership.
 */
void TestFunctional() {
    CheckReentrantOnceAssignment();
    static_assert(!std::is_constructible_v<OnceCallback<const std::string&()>, decltype([] {
                                               return std::string{};
                                           })>);
    auto                                 pointer = std::make_unique<int>(11);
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
        auto                   movedCleanup = std::move(cleanup);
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
