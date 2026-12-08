/**
 * @file asset-lifetime-fixture.h
 * @brief Stress model and View ownership across in-flight graphics submissions.
 */

#ifndef NXR_BENCHMARK_ASSET_LIFETIME_FIXTURE_H
#define NXR_BENCHMARK_ASSET_LIFETIME_FIXTURE_H

#include <filesystem>

namespace XOS::Nerion {

class Isolated;

namespace test {

/**
 * @brief Repeatedly load, submit and discard assets, then verify graph and image retirement.
 * @param renderer Runtime backend used for asynchronous View updates and readback.
 * @param fixtures Directory containing valid and malformed model fixtures.
 */
void TestAssetLifetimes(Isolated& renderer, const std::filesystem::path& fixtures);

}  // namespace test
}  // namespace XOS::Nerion
#endif
