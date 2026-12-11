/**
 * @file gradient.h
 * @brief Portable multistop sources for analytic raster drawing.
 */

#ifndef XOS_PICASSO_CORE_GRADIENT_H
#define XOS_PICASSO_CORE_GRADIENT_H

#include "../geometry/affine.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace XOS::Picasso {

namespace Detail {
class GradientRaster;
struct GradientRuns;
}

/**
 * @brief Selects how the gradient is sampled outside its first period.
 */
enum class GradientExtend {
    /**
     * @brief Use transparent black outside [0, 1].
     */
    NONE,

    /**
     * @brief Extend the nearest endpoint color indefinitely.
     */
    PAD,

    /**
     * @brief Repeat the gradient every unit.
     */
    REPEAT,

    /**
     * @brief Alternate forward and backward periods.
     */
    REFLECT,
};

/**
 * @brief One gradient offset and an ARGB color in the selected interpolation format.
 */
struct ColorStop {
    /**
     * @brief Stop position in the first period, from zero to one.
     */
    double offset_;

    /**
     * @brief Color encoded as 0xAARRGGBB, premultiplied or straight as declared.
     */
    std::uint32_t color_;
};

/**
 * @brief Chooses how color and alpha are interpolated between gradient stops.
 */
enum class GradientInterpolation {
    /**
     * @brief Independently interpolate premultiplied stop channels.
     */
    PREMULTIPLIED,

    /**
     * @brief Interpolate straight sRGB and alpha, then premultiply the sample.
     */
    STRAIGHT_SRGB,
};

/**
 * @brief Owns gradient parameters and stably sorted color stops.
 * @details Stops at the same offset produce a discontinuity. Canvas uses device space
 * by default, or local user space when SetUserTransform is supplied.
 */
class Gradient {
public:

    /**
     * @brief Creates a projected-axis gradient.
     * @param from Beginning of the linear axis.
     * @param to End of the linear axis.
     * @param stops Stops copied at construction.
     * @param extend Sampling outside [0, 1].
     * @param interpolation Color representation of stops and interpolation strategy.
     * @return An independent gradient.
     * @throws std::invalid_argument If positions, offsets or colors are invalid.
     */
    [[nodiscard]] static Gradient Linear(
        Point                      from,
        Point                      to,
        std::span<const ColorStop> stops,
        GradientExtend             extend        = GradientExtend::PAD,
        GradientInterpolation      interpolation = GradientInterpolation::PREMULTIPLIED);

    /**
     * @brief Creates a radial gradient defined by a moving circle.
     * @param from Initial circle center.
     * @param fromRadius Initial radius in device units, nonnegative.
     * @param to Final circle center.
     * @param toRadius Final radius in device units, nonnegative.
     * @param stops Stops copied at construction.
     * @param extend Sampling outside [0, 1].
     * @param interpolation Color representation of stops and interpolation strategy.
     * @return An independent gradient.
     * @throws std::invalid_argument If coordinates, radii, offsets or colors are invalid.
     */
    [[nodiscard]] static Gradient Radial(
        Point                      from,
        double                     fromRadius,
        Point                      to,
        double                     toRadius,
        std::span<const ColorStop> stops,
        GradientExtend             extend        = GradientExtend::PAD,
        GradientInterpolation      interpolation = GradientInterpolation::PREMULTIPLIED);

    /**
     * @brief Creates a clockwise angular gradient over one revolution.
     * @param center Angular origin in device coordinates.
     * @param startAngle Direction of the zero offset in radians.
     * @param stops Stops copied at construction.
     * @return A gradient that wraps at one revolution.
     * @throws std::invalid_argument If coordinates, angle, offsets or colors are invalid.
     */
    [[nodiscard]] static Gradient
    Conic(Point center, double startAngle, std::span<const ColorStop> stops);

    /**
     * @brief Makes the gradient follow the geometry's Canvas transform.
     * @param transform Mapping from gradient coordinates to the draw's local user coordinates.
     */
    void SetUserTransform(const Affine& transform) noexcept;

    /**
     * @brief Evaluates the source directly in its own gradient coordinates.
     * @param point Sample location.
     * @return Premultiplied ARGB color, or zero outside a nonextended gradient.
     */
    [[nodiscard]] std::uint32_t Sample(Point point) const noexcept;

private:

    friend class Canvas;
    friend class Paint;
    friend class Detail::GradientRaster;

    /**
     * @brief Samples a row while reusing its linear axis and current stop interval.
     * @param first Center of the first output pixel in device coordinates.
     * @param pixels Consecutive output colors at one-pixel steps.
     * @param table Optional exact-color table over the first period.
     * @param mapping Optional map from sample coordinates to gradient coordinates.
     */
    void SampleRow(
        Point                          first,
        std::span<std::uint32_t>       pixels,
        std::span<const std::uint32_t> table,
        const Affine*                  mapping) const noexcept;

    /**
     * @brief Applies extension and evaluates the corresponding stop interval.
     * @param position Unextended parameter along the gradient.
     * @param next Index of the likely upper stop, updated when crossing a stop.
     * @param table Exact-color cells, or an empty span.
     * @return Premultiplied ARGB sample.
     */
    [[nodiscard]] std::uint32_t SamplePosition(
        double                         position,
        std::size_t&                   next,
        std::span<const std::uint32_t> table = {}) const noexcept;

    /**
     * @brief Converts one device point to an unextended parameter.
     * @param point Finite sample position in device coordinates.
     * @return Gradient parameter or NaN outside a radial cone.
     */
    [[nodiscard]] double Position(Point point) const noexcept;

    /**
     * @brief Interpolates within the sorted stops at an already extended parameter.
     * @param position Finite position in [0, 1].
     * @param next Cached index of the first larger stop.
     * @return Rounded premultiplied ARGB color.
     */
    [[nodiscard]] std::uint32_t ColorAt(double position, std::size_t& next) const noexcept;

    /**
     * @brief Marks table cells whose rounded color is constant throughout the whole interval.
     * @param table Output slots for equal-size intervals in [0, 1].
     */
    void BuildColorTable(std::span<std::uint32_t> table) const noexcept;

    /**
     * @brief Gradient parameterization.
     */
    enum class Kind {
        /**
         * @brief Projection onto a straight axis.
         */
        LINEAR,

        /**
         * @brief Intersection with a moving circle.
         */
        RADIAL,

        /**
         * @brief Angle around an origin.
         */
        CONIC,
    };

    /**
     * @brief Validates the supplied stops and retains all sampling coordinates.
     * @param kind Gradient parameterization.
     * @param from Start point or angular origin.
     * @param to End point.
     * @param first Initial radial radius or conic direction.
     * @param second Final radial radius.
     * @param stops Stops supplied by the caller.
     * @param extend Extension behavior.
     * @param interpolation Format and interpolation of input colors.
     */
    Gradient(
        Kind                       kind,
        Point                      from,
        Point                      to,
        double                     first,
        double                     second,
        std::span<const ColorStop> stops,
        GradientExtend             extend,
        GradientInterpolation      interpolation = GradientInterpolation::PREMULTIPLIED);

    /**
     * @brief Geometry used to map device positions onto the gradient.
     */
    Kind kind_;

    /**
     * @brief Source behavior outside the first gradient period.
     */
    GradientExtend extend_;

    /**
     * @brief Linear start, initial radial center, or conic center in device pixels.
     */
    Point from_;

    /**
     * @brief Linear end or final radial center in device pixels.
     */
    Point to_;

    /**
     * @brief Initial radial radius or conic start angle.
     */
    double first_;

    /**
     * @brief Final radial radius in device pixels.
     */
    double second_;

    /**
     * @brief Encoding of stop colors and interpolation method.
     */
    GradientInterpolation interpolation_;

    /**
     * @brief Gradient-to-user-space map, or no value for a device-space source.
     */
    std::optional<Affine> to_user_;

    /**
     * @brief Copied stop sequence, sorted in nondecreasing position.
     */
    std::vector<ColorStop> stops_;

    /**
     * @brief Exact pixel-center samples for a bounded horizontal period retained by Paint.
     */
    std::vector<std::uint32_t> horizontal_row_;

    /**
     * @brief Device column represented by the first retained sample.
     */
    int horizontal_left_ = 0;

    /**
     * @brief Whether every retained pixel completely replaces a source-over destination.
     */
    bool horizontal_opaque_ = false;

    /**
     * @brief Prepares bounded immutable sampling data for an unmapped paint.
     */
    void PrepareSamples();

    /**
     * @brief Precomputes boundaries at which a rounded premultiplied stop channel changes value.
     */
    void PrepareColorRuns();

    /**
     * @brief Writes a horizontal row from projected linear, radial or angular color boundaries.
     * @param first Device coordinates of the first pixel center.
     * @param pixels Consecutive pixels to overwrite.
     * @return Whether every sample was handled at the requested precision.
     */
    [[nodiscard]] bool SampleColorRuns(Point first, std::span<std::uint32_t> pixels) const noexcept;

    /**
     * @brief Shared immutable color runs, absent when preparation is disabled or exceeds its limit.
     */
    std::shared_ptr<const Detail::GradientRuns> color_runs_;
};

}

#endif
