/**
 * @file shared-signal-tests.h
 * @brief Check shared fragment and path instructions against independent material programs.
 */

#ifndef NXR_BENCHMARK_NERION_RENDER_SHARED_SIGNAL_TESTS_H
#define NXR_BENCHMARK_NERION_RENDER_SHARED_SIGNAL_TESTS_H

#include <filesystem>

namespace XOS::Nerion::Test {

/**
 * @brief Validate lazy publication and all outputs of the illuminated image graphs.
 * @param report Optional JSON destination for static instruction counts, empty to skip export.
 * @throws std::ios_base::failure On report I/O errors.
 * @throws std::runtime_error On a missing schedule, invalid register read or changed value.
 */
void CheckSharedSignals(const std::filesystem::path& report = {});

}

#endif
