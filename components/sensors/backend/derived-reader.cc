/**
 * @file derived-reader.cc
 * @brief Implements synthetic light, orientation, rotation and tilt from measured inputs.
 */

#include "derived-reader.h"
#include "conversion.h"

#include <cmath>
#include <utility>

namespace XOS::Sensors::Detail {

/**
 * @brief Records the conversion and the stream that supplies its measurements.
 * @param kind Desired derived result.
 * @param source Open physical stream.
 */
DerivedReader::DerivedReader(Kind kind, std::unique_ptr<Reader> source) noexcept
    : kind_(kind), source_(std::move(source)) {
}

/**
 * @brief Derives the selected quantity while retaining the source timestamp.
 * @return Converted sample, empty result, or a native or validation failure.
 */
Result<std::optional<Reading>> DerivedReader::Poll() {
    auto sample = source_->Poll();
    if (!sample || !sample.GetValue()) {
        return sample;
    }

    auto& reading = *sample.GetValue();
    if (kind_ == Kind::AMBIENT_LIGHT) {
        const auto* lux = std::get_if<double>(&reading.value_);
        if (lux == nullptr || !std::isfinite(*lux) || *lux < 0.0) {
            return Result<std::optional<Reading>>::Failure({ErrorCode::INVALID_READING});
        }
        reading.value_ = ClassifyLight(*lux);
        return sample;
    }

    const auto* vector = std::get_if<Vector>(&reading.value_);
    if (vector == nullptr || !std::isfinite(vector->x_) || !std::isfinite(vector->y_) ||
        !std::isfinite(vector->z_)) {
        return Result<std::optional<Reading>>::Failure({ErrorCode::INVALID_READING});
    }

    // Angles derived from gravity are undefined during free fall.
    if (kind_ == Kind::ORIENTATION) {
        reading.value_ = OrientationFromGravity(*vector);
    } else if (std::hypot(vector->x_, vector->y_, vector->z_) > kStandardGravity / 2.0) {
        reading.value_ = RotationFromGravity(*vector);
    } else {
        return Result<std::optional<Reading>>::Success(std::nullopt);
    }
    return sample;
}

}  // namespace XOS::Sensors::Detail
