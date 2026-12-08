/**
 * @file test-result.cc
 * @brief Exercises Common's types contracts.
 */

#include "../../../../common/diagnostics/check.h"
#include "../../../../common/types/result.h"
#include "../../../../common/types/value.h"

#include <memory>
#include <stdexcept>
#include <utility>
#include <variant>

namespace XOS::Common::Tests {

/**
 * @brief Check typed value and error ownership.
 */
void TestResult() {
    using SameTypes    = XOS::Common::Result<int, int>;
    const auto success = SameTypes::Success(7);
    const auto failure = SameTypes::Failure(9);
    CHECK(success && success.GetValue() == 7);
    CHECK(!failure && failure.GetError() == 9);
    XOS::Common::Result<void, int>::Success().GetValue();
    try {
        static_cast<void>(failure.GetValue());
        CHECK(false);
    } catch (const std::bad_variant_access&) {
    }

    // A result can transfer a unique resource while retaining its success tag.
    auto owned = XOS::Common::Result<std::unique_ptr<int>, int>::Success(std::make_unique<int>(11));
    auto pointer = std::move(owned).GetValue();
    CHECK(owned && !owned.GetValue() && *pointer == 11);

    CHECK(Value().IsNull());
    const Value empty("");
    CHECK(empty.GetScalar<std::string>() && empty.GetScalar<std::string>()->empty());
    const char* missing = nullptr;
    try {
        static_cast<void>(Value(missing));
        CHECK(false);
    } catch (const std::invalid_argument&) {
    }
}

}  // namespace XOS::Common::Tests
