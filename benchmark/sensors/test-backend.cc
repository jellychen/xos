/**
 * @file test-backend.cc
 * @brief Supplies deterministic samples, duplicates, invalid readings and disconnects.
 */

#include "test-backend.h"

#include <limits>
#include <utility>

namespace XOS::Sensors::Test {
namespace {

/**
 * @brief Simulates normal, rejected and terminal events in one stream.
 */
class TestReader final : public Reader {
public:

    /**
     * @brief Acquires one reader lease.
     * @param info Selected endpoint, retained for the test.
     * @param backend Borrowed provider tracking reader count and optional sample source.
     */
    TestReader(const SensorInfo& info, const TestBackend& backend)
        : info_(info), backend_(backend) {
        ++backend_.readers_;
    }

    /**
     * @brief Releases the tested reader lease.
     */
    ~TestReader() override {
        --backend_.readers_;
    }

    /**
     * @brief Produces first, duplicate, changed, malformed and disconnected events.
     * @return The next result in the fixed test sequence.
     */
    Result<std::optional<Reading>> Poll() override {
        using Pending = Result<std::optional<Reading>>;
        if (backend_.next_reading_) {
            return backend_.next_reading_();
        }
        ++index_;
        if (info_.kind_ == Kind::CUSTOM) {
            Reading reading;
            reading.value_ = std::vector<double>{5.0};
            return Pending::Success(std::move(reading));
        }
        if (index_ > 4) {
            return Pending::Failure({ErrorCode::DISCONNECTED, 42});
        }

        const double x = info_.id_ == "primary" ? 1.0 : 10.0;
        Reading      reading;
        reading.value_ = Vector{x, index_ >= 3 ? 3.0 : 2.0, 0.0};
        if (index_ == 4) {
            std::get<Vector>(reading.value_).z_ = std::numeric_limits<double>::quiet_NaN();
        }
        return Pending::Success(std::move(reading));
    }

private:

    /**
     * @brief Endpoint descriptor, borrowed provider and default sequence position.
     */
    SensorInfo         info_;
    const TestBackend& backend_;
    int                index_ = 0;
};

}  // namespace

/**
 * @brief Reports four deterministic endpoints.
 * @return Test catalog or the configured discovery error.
 */
Result<std::vector<SensorInfo>> TestBackend::Discover() const {
    if (discover_error_) {
        return Result<std::vector<SensorInfo>>::Failure(*discover_error_);
    }

    SensorInfo secondary;
    secondary.kind_ = Kind::ACCELEROMETER;
    secondary.id_   = "secondary";

    SensorInfo primary;
    primary.kind_       = Kind::ACCELEROMETER;
    primary.id_         = "primary";
    primary.is_default_ = true;

    SensorInfo tilt;
    tilt.kind_ = Kind::TILT;
    tilt.id_   = "tilt";

    SensorInfo custom;
    custom.kind_ = Kind::CUSTOM;
    custom.id_   = "custom";
    custom.type_ = "application";

    std::vector<SensorInfo> entries;
    entries.push_back(std::move(secondary));
    entries.push_back(std::move(primary));
    entries.push_back(std::move(tilt));
    entries.push_back(std::move(custom));
    return Result<std::vector<SensorInfo>>::Success(std::move(entries));
}

/**
 * @brief Supplies a test reader or a configured open error.
 * @param info Discovered endpoint to open.
 * @param options Unused by the deterministic source.
 * @return Reader or injected error.
 */
Result<std::unique_ptr<Reader>> TestBackend::Open(
    const SensorInfo&               info,
    [[maybe_unused]] const Options& options) const {
    if (open_error_) {
        return Result<std::unique_ptr<Reader>>::Failure(*open_error_);
    }
    return Result<std::unique_ptr<Reader>>::Success(std::make_unique<TestReader>(info, *this));
}

}  // namespace XOS::Sensors::Test
