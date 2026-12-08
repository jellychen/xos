/**
 * @file test-backend.h
 * @brief Declares a deterministic sensor provider for public API regression tests.
 */

#ifndef XOS_BENCHMARK_SENSORS_TEST_BACKEND_H
#define XOS_BENCHMARK_SENSORS_TEST_BACKEND_H

#include "../../components/sensors/sensor.h"

#include <atomic>
#include <functional>

namespace XOS::Sensors::Test {

/**
 * @brief Provides endpoints with predictable readings and configurable failures.
 */
class TestBackend final : public Backend {
public:

    /**
     * @brief Fixed discovery failure or open failure to inject.
     */
    std::optional<Error> discover_error_;
    std::optional<Error> open_error_;

    /**
     * @brief Optional sample source used in place of the default sequence.
     * @details Set before opening a session and keep its captures valid until cleanup.
     */
    std::function<Result<std::optional<Reading>>()> next_reading_;

    /**
     * @brief Count of readers currently owned by the caller.
     */
    mutable std::atomic_int readers_ = 0;

    /**
     * @brief Supplies two accelerometers, a tilt sensor and a custom type.
     * @return Catalog or the configured failure.
     */
    Result<std::vector<SensorInfo>> Discover() const override;

    /**
     * @brief Opens a predictable reader belonging to the requested endpoint.
     * @param info Discovered sensor.
     * @param options Configuration under test.
     * @return Reader or the configured failure.
     */
    Result<std::unique_ptr<Reader>> Open(const SensorInfo& info, const Options& options)
        const override;
};

}  // namespace XOS::Sensors::Test

#endif
