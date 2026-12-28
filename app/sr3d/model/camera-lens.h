/**
 * @file camera-lens.h
 * @brief Share one physical perspective lens between the inspector, navigation and output.
 */

#ifndef APP_SR3D_MODEL_CAMERA_LENS_H
#define APP_SR3D_MODEL_CAMERA_LENS_H

#include <algorithm>
#include <cmath>
#include <numbers>

namespace XOS::Sr3d::Detail {

/**
 * @brief Original short-edge framing and eye distance, both in fitted scene units.
 */
inline constexpr float kFrameSpan   = 1340.f;
inline constexpr float kEyeDistance = 1650.f;

/**
 * @brief One editable measurement of the shared perspective projection.
 */
enum class LensField {
    /**
     * @brief Focal length in millimeters.
     */
    FOCAL,
    /**
     * @brief Horizontal field angle in degrees.
     */
    HORIZONTAL,
    /**
     * @brief Vertical field angle in degrees.
     */
    VERTICAL,
    /**
     * @brief Horizontal sensor dimension in millimeters.
     */
    SENSOR,
};

/**
 * @brief Fit the original short edge until an edit locks a physical horizontal film gate.
 * @details Store focal length once. Both field angles are derived at the current aspect.
 */
struct CameraLens {
    /**
     * @brief Editable dimensions in millimeters, bounded away from singular projections.
     */
    static constexpr float min_focal_  = 2.f;
    static constexpr float max_focal_  = 600.f;
    static constexpr float min_sensor_ = 4.f;
    static constexpr float max_sensor_ = 80.f;

    /**
     * @brief Sensor width in millimeters. Zero focal length selects the original automatic fit.
     */
    float sensor_mm_ = 36.f;
    float focal_mm_  = 0.f;

    /**
     * @brief Validate persisted values before computing any projection.
     * @return True for the default auto fit or a finite, supported physical lens.
     */
    [[nodiscard]] bool Valid() const noexcept {
        return (focal_mm_ == 0 && sensor_mm_ == 36.f) ||
               (sensor_mm_ >= min_sensor_ && sensor_mm_ <= max_sensor_ && focal_mm_ >= min_focal_ &&
                focal_mm_ <= max_focal_);
    }

    /**
     * @brief Resolve the focal length of the original fit without altering the saved state.
     * @param aspect Positive image width divided by height.
     * @return Physical focal length in millimeters.
     */
    [[nodiscard]] float FocalLength(float aspect) const noexcept {
        return focal_mm_ > 0 ? focal_mm_
                             : sensor_mm_ * kEyeDistance / (kFrameSpan * std::max(1.f, aspect));
    }

    /**
     * @brief Calculate the actual short side of the target plane at the fitted radius.
     * @param aspect Positive image width divided by height.
     * @return Span in fitted scene units, exact for all legacy projects.
     */
    [[nodiscard]] float FrameSpan(float aspect) const noexcept {
        return focal_mm_ == 0 ? kFrameSpan
                              : sensor_mm_ * kEyeDistance / (focal_mm_ * std::max(1.f, aspect));
    }

    /**
     * @brief Derive the unshifted angle of the full image from the pinhole projection.
     * @param aspect Positive image width divided by height.
     * @param vertical Use the sensor height for the vertical angle.
     * @return Full angle in degrees before the composition shift.
     */
    [[nodiscard]] float Fov(float aspect, bool vertical) const noexcept {
        const double gate = vertical ? double(sensor_mm_) / aspect : sensor_mm_;
        return float(std::atan2(gate, 2. * FocalLength(aspect)) * 360. / std::numbers::pi);
    }

    /**
     * @brief Edit one field angle while retaining the full precision of its conjugate focal length.
     * @param degrees Requested full angle in degrees.
     * @param aspect Positive image width divided by height.
     * @param vertical Whether the edited angle is vertical.
     * @return A bounded physical lens, or the unchanged lens for invalid input.
     */
    [[nodiscard]] CameraLens WithFov(float degrees, float aspect, bool vertical) const noexcept {
        if (!(degrees > 0 && degrees < 180 && aspect > 0 && std::isfinite(aspect))) {
            return *this;
        }
        const double gate  = vertical ? double(sensor_mm_) / aspect : sensor_mm_;
        const double focal = gate / (2. * std::tan(degrees * std::numbers::pi / 360.));
        return {sensor_mm_, std::clamp(float(focal), min_focal_, max_focal_)};
    }

    /**
     * @brief Resolve one inspector value at the current composition.
     * @param field Displayed optical property.
     * @param aspect Positive image width divided by height.
     * @return Millimeters or degrees as requested.
     */
    [[nodiscard]] float Read(LensField field, float aspect) const noexcept {
        switch (field) {
        case LensField::FOCAL:      return FocalLength(aspect);
        case LensField::HORIZONTAL: return Fov(aspect, false);
        case LensField::VERTICAL:   return Fov(aspect, true);
        case LensField::SENSOR:     return sensor_mm_;
        }
        return 0.f;
    }

    /**
     * @brief Compute a draft from a gesture's immutable baseline, avoiding feedback drift.
     * @param field Property being edited.
     * @param value New measurement in millimeters or degrees.
     * @param aspect Positive image width divided by height.
     * @return Updated optics, preserving the current focal length on a sensor edit.
     */
    [[nodiscard]] CameraLens Edit(LensField field, float value, float aspect) const noexcept {
        if (!(value > 0 && std::isfinite(value) && aspect > 0 && std::isfinite(aspect))) {
            return *this;
        }
        switch (field) {
        case LensField::FOCAL:      return {sensor_mm_, std::clamp(value, min_focal_, max_focal_)};
        case LensField::HORIZONTAL: return WithFov(value, aspect, false);
        case LensField::VERTICAL:   return WithFov(value, aspect, true);
        case LensField::SENSOR:
            return {
                std::clamp(value, min_sensor_, max_sensor_),
                std::clamp(FocalLength(aspect), min_focal_, max_focal_)};
        }
        return *this;
    }

    /**
     * @brief Compare stored dimensions without rounding the derived angle readouts.
     * @param other Lens to compare.
     * @return True for matching lens settings.
     */
    bool operator==(const CameraLens& other) const = default;
};

}

#endif
