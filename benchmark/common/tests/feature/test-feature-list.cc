/**
 * @file test-feature-list.cc
 * @brief Exercises Common's feature contracts.
 */

#include "../../../../common/diagnostics/check.h"
#include "../../../../common/feature/list.h"

namespace XOS::Common::Tests {

/**
 * @brief Resolve defaults and explicit feature overrides.
 */
void TestFeatures() {
    const XOS::Common::FeatureList features({
        {"compositor", false},
        {   "offline",  true}
    });
    CHECK(!features.IsEnabled({"compositor", true}));
    CHECK(features.IsEnabled({"offline", false}));
    CHECK(features.IsEnabled({"not-configured", true}));
}

}  // namespace XOS::Common::Tests
