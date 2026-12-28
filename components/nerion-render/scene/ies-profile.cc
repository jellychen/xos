/**
 * @file ies-profile.cc
 * @brief Decode LM-63 axes and sample measured intensity in a common spherical frame.
 */

#include "ies-profile.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <limits>
#include <locale>
#include <numbers>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace XOS::Nerion {
namespace {

/**
 * @brief Angular positions paired with additive offsets into the raw intensity table.
 */
using Axis = std::vector<std::pair<float, std::size_t>>;

/**
 * @brief Tolerance in degrees for recognizing a symmetry boundary in text files.
 */
constexpr float kAngleTolerance = 1.e-4f;

/**
 * @brief Convert degrees to the radians used at shading time.
 */
constexpr float kRadians = std::numbers::pi_v<float> / 180.f;

/**
 * @brief Consume one finite numeric field in the locale-independent LM-63 body.
 * @param input Stream positioned at or before the field.
 * @return Parsed double, including signed fields such as relative lamp flux.
 * @throws std::invalid_argument For missing or nonfinite data.
 */
double Number(std::istream& input) {
    double value{};
    if (!(input >> value) || !std::isfinite(value)) {
        throw std::invalid_argument("Invalid or missing IES numeric field");
    }
    return value;
}

/**
 * @brief Read a count with an upper bound derived from the available file contents.
 * @param input Numeric stream.
 * @param limit Largest plausible value for this field.
 * @return Positive integer suitable for indexing.
 * @throws std::invalid_argument For an invalid, fractional or oversized count.
 */
std::size_t Count(std::istream& input, std::size_t limit) {
    const double value = Number(input);
    if (value < 1 || value > limit || value != std::trunc(value)) {
        throw std::invalid_argument("Invalid IES count or photometric type");
    }
    return static_cast<std::size_t>(value);
}

/**
 * @brief Read one axis with its original source stride.
 * @param input Stream of angle values in degrees.
 * @param count Number of measurements along this axis.
 * @param stride Distance between consecutive samples in the source grid.
 * @return Angle and source offset pairs.
 * @throws std::invalid_argument For missing or out-of-range angles.
 */
Axis ReadAxis(std::istream& input, std::size_t count, std::size_t stride) {
    Axis axis;
    for (std::size_t i = 0; i < count; ++i) {
        const double degrees = Number(input);
        if (degrees < -90 || degrees > 360 ||
            (!axis.empty() && static_cast<float>(degrees) <= axis.back().first)) {
            throw std::invalid_argument("Expected strictly increasing IES angles");
        }
        axis.emplace_back(static_cast<float>(degrees), i * stride);
    }
    return axis;
}

/**
 * @brief Extend a measured sector by reflection without duplicating intensity data.
 * @param axis Increasing angles ending on the symmetry plane.
 */
void ReflectSector(Axis& axis) {
    const float twice = 2.f * axis.back().first;
    for (auto i = axis.size() - 1; i > 0; --i) {
        const auto [angle, offset] = axis[i - 1];
        axis.emplace_back(twice - angle, offset);
    }
}

/**
 * @brief Rotate, reflect and extend a photometric axis to the common spherical frame.
 * @param axis Measured angles in degrees and their source offsets.
 * @param center New origin of the source coordinates.
 * @param reversed Invert the original azimuth convention.
 */
void CenterAxis(Axis& axis, float center, bool reversed) {
    /*
     * Unsigned input describes both sides of the plane of symmetry. Build
     * the negative side first so reflection can append the positive half.
     */
    const bool mirror = std::abs(axis.front().first) < kAngleTolerance;
    if (mirror || reversed) {
        std::reverse(axis.begin(), axis.end());
    }
    for (auto& knot : axis) {
        knot.first = center + ((mirror || reversed) ? -knot.first : knot.first);
    }
    if (mirror) {
        ReflectSector(axis);
    }
}

/**
 * @brief Expand rotational, quadrant and half-plane symmetries of Type C.
 * @param axis Horizontal measurements in degrees.
 */
void ExpandAzimuth(Axis& axis) {
    if (axis.size() == 1) {
        axis = {
            {  0.f, 0},
            {360.f, 0}
        };
        return;
    }
    if (std::abs(axis.front().first - 90.f) < kAngleTolerance) {
        for (auto& knot : axis) {
            knot.first -= 90.f;
        }
    }
    for (const float boundary : {90.f, 180.f}) {
        if (std::abs(axis.back().first - boundary) < kAngleTolerance) {
            axis.back().first = boundary;
            ReflectSector(axis);
        }
    }

    /*
     * Some full-turn series omit their duplicate endpoint. Only infer a
     * closing interval if its width agrees with an adjacent sample spacing.
     */
    const float gap = 360.f - axis.back().first;
    if (std::abs(axis.front().first) < kAngleTolerance && gap > kAngleTolerance &&
        (std::abs(gap - (axis[1].first - axis.front().first)) < kAngleTolerance ||
         std::abs(gap - (axis.back().first - axis[axis.size() - 2].first)) < kAngleTolerance)) {
        axis.emplace_back(360.f, 0);
    }
}

/**
 * @brief Finish validation after the axis transformation and convert to radians.
 * @param axis Final ordered knots in degrees.
 * @param limit Upper angular bound in degrees.
 * @throws std::invalid_argument For degenerate or invalid angular domains.
 */
void Finalize(Axis& axis, float limit) {
    if (axis.size() < 2 || axis.front().first < 0 || axis.back().first > limit) {
        throw std::invalid_argument("Invalid IES angular domain");
    }
    float previous = -1.f;
    for (auto& knot : axis) {
        knot.first *= kRadians;
        if (knot.first <= previous) {
            throw std::invalid_argument("Degenerate IES angular interval");
        }
        previous = knot.first;
    }
}

/**
 * @brief Cubic interpolation over one nonuniform angular interval.
 */
struct Stencil {
    /**
     * @brief Original table offsets in increasing angular order.
     */
    std::array<std::size_t, 4> offsets_;

    /**
     * @brief Fractional position between the middle two taps.
     */
    float t_;

    /**
     * @brief Evaluate the Catmull-Rom segment using its endpoint tangents.
     * @param values Intensity at the four angular taps.
     * @return Interpolated intensity before final nonnegative clamping.
     */
    [[nodiscard]] float Interpolate(const std::array<float, 4>& values) const noexcept {
        const auto [a, b, c, d] = values;
        const float slope       = 0.5f * (c - a);
        const float bend        = 0.5f * (d - b) + slope - 2.f * (c - b);
        return b + t_ * (slope + t_ * ((c - b) - slope + (t_ - 1.f) * bend));
    }
};

/**
 * @brief Locate a cubic interval with logarithmic search and resolve boundary taps.
 * @param axis Sorted angles and offsets of a validated distribution.
 * @param angle Angle inside the half-open measured domain.
 * @param polar Mirror across a pole, or use the azimuth seam when closed.
 * @return Four offsets and the local interpolation parameter.
 */
Stencil Locate(const Axis& axis, float angle, bool polar) noexcept {
    const auto right =
        std::lower_bound(axis.begin() + 1, axis.end(), angle, [](const auto& knot, float value) {
            return knot.first < value;
        });
    const auto left  = right - 1;
    const auto count = axis.size();
    /*
     * Match the photometric kernel's single-precision endpoint test. The
     * epsilon at pi and two pi is less than half one float step. An axis
     * ending exactly on either limit therefore keeps its open boundary taps.
     */
    constexpr float kBoundary = 1.e-7f;
    const bool      closed    = axis.front().first < kBoundary &&
                        axis.back().first > 2.f * std::numbers::pi_v<float> - kBoundary;
    /*
     * At an open horizontal boundary the last external tap repeats the
     * lower sample. Vertical endpoints clamp except at the two poles.
     */
    const auto low = polar ? (axis.front().first < kBoundary ? 1 : 0) : (closed ? count - 2 : 0);
    const auto high =
        polar ? (axis.back().first > std::numbers::pi_v<float> - kBoundary ? count - 2 : count - 1)
              : (closed ? 1 : count - 2);
    return {
        {left == axis.begin() ? axis[low].second : (left - 1)->second,
         left->second,
         right->second,
         right + 1 == axis.end() ? axis[high].second : (right + 1)->second},
        (angle - left->first) / (right->first - left->first)
    };
}

}  // namespace

/**
 * @brief Read the full photometric text into owned storage before decoding.
 * @param path Local LM-63 file.
 * @return Shared photometric profile.
 * @throws std::runtime_error For a missing file, invalid size or incomplete read.
 * @throws std::invalid_argument For malformed input.
 */
std::shared_ptr<const IesProfile> IesProfile::Load(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto    size = file.tellg();
    if (size < 0 || static_cast<std::uintmax_t>(size) > std::string{}.max_size()) {
        throw std::runtime_error("Cannot open IES profile");
    }
    std::string text(static_cast<std::size_t>(size), '\0');
    file.seekg(0);
    if (!file.read(text.data(), static_cast<std::streamsize>(text.size()))) {
        throw std::runtime_error("Incomplete IES profile read");
    }
    return Parse(std::move(text));
}

/**
 * @brief Decode an LM-63 file into shared angular axes and a single intensity array.
 * @param text Source photometric measurements.
 * @return Immutable validated profile.
 * @throws std::invalid_argument For a missing header, invalid metadata or incomplete grid.
 */
std::shared_ptr<const IesProfile> IesProfile::Parse(std::string text) {
    const auto tag = text.starts_with("TILT=") ? 0 : text.find("\nTILT=");
    const auto end = text.find('\n', tag == std::string::npos ? tag : tag + 1);
    if (end == std::string::npos) {
        throw std::invalid_argument("Missing IES TILT declaration");
    }
    const auto header = std::string_view{text}.substr(tag, end - tag);
    auto       body   = text.substr(end + 1);
    const auto limit  = body.size();
    std::replace(body.begin(), body.end(), ',', ' ');
    std::istringstream input(std::move(body));
    input.imbue(std::locale::classic());

    /*
     * The intensity belongs to the measured orientation. Consume embedded
     * tilt data without applying a second, unspecified mounting tilt.
     */
    if (header.find("TILT=INCLUDE") != std::string_view::npos) {
        Number(input);
        const auto count = Count(input, limit / 2);
        for (std::size_t i = 0; i < count; ++i) {
            Number(input);
            Number(input);
        }
    }
    /*
     * The file already supplies luminous intensities. Lamp count, lumens,
     * housing dimensions and electrical wattage describe the source and
     * do not multiply the measured values.
     */
    Number(input);
    Number(input);
    const double multiplier = Number(input);
    const auto   rows       = Count(input, limit);
    const auto   columns    = Count(input, limit / rows);
    const auto   type       = Count(input, 3);
    for (int i = 0; i < 4; ++i) {
        Number(input);
    }
    const double ballast    = Number(input);
    const double correction = Number(input);
    Number(input);
    constexpr double kWattsPerCandela = 4.0 * std::numbers::pi / 177.83;
    const double     power            = multiplier * ballast * correction * kWattsPerCandela;
    if (power < 0 || !std::isfinite(power)) {
        throw std::invalid_argument("Invalid IES intensity multiplier");
    }

    auto  profile = std::shared_ptr<IesProfile>{new IesProfile};
    auto& polar   = profile->polar_;
    auto& azimuth = profile->azimuth_;
    polar         = ReadAxis(input, rows, 1);
    azimuth       = ReadAxis(input, columns, rows);
    /*
     * The two axes carry independent offsets. Transposing type B or
     * reflecting a sector only rearranges these small arrays.
     */
    if (type == 1) {
        ExpandAzimuth(azimuth);
    } else if (type == 2) {
        polar.swap(azimuth);
        CenterAxis(polar, 90.f, false);
        CenterAxis(azimuth, 90.f, false);
    } else {
        CenterAxis(azimuth, 180.f, true);
        for (auto& knot : polar) {
            knot.first += 90.f;
        }
    }
    Finalize(azimuth, 360.f);
    Finalize(polar, 180.f);
    profile->intensity_.reserve(rows * columns);
    for (std::size_t i = 0; i < rows * columns; ++i) {
        const double value = Number(input) * power;
        if (!std::isfinite(value) || std::abs(value) > std::numeric_limits<float>::max()) {
            throw std::invalid_argument("Invalid IES intensity");
        }
        profile->intensity_.push_back(static_cast<float>(value));
    }
    profile->source_ = std::move(text);
    return profile;
}

/**
 * @brief Resolve the two external taps without duplicating the sector and pole rules.
 * @param polar Select the vertical axis.
 * @return Original intensity offsets padded for contiguous four-sample stencils.
 */
std::vector<std::size_t> IesProfile::PaddedOffsets(bool polar) const {
    const auto&              axis = polar ? polar_ : azimuth_;
    std::vector<std::size_t> offsets;
    offsets.reserve(axis.size() + 2);
    offsets.push_back(Locate(axis, axis.front().first, polar).offsets_.front());
    for (const auto& knot : axis) {
        offsets.push_back(knot.second);
    }
    offsets.push_back(Locate(axis, axis.back().first, polar).offsets_.back());
    return offsets;
}

/**
 * @brief Reconstruct directional intensity in the photometric frame.
 * @param direction Non-unit local direction.
 * @return Nonnegative radiometric strength, zero for invalid or unmeasured directions.
 */
float IesProfile::Sample(glm::vec3 direction) const noexcept {
    const float peak =
        std::max({std::abs(direction.x), std::abs(direction.y), std::abs(direction.z)});
    if (!(peak > 0.f) || !std::isfinite(peak)) {
        return 0.f;
    }
    const auto  ray = glm::normalize(direction / peak);
    const float u   = std::atan2(ray.x, ray.y) + std::numbers::pi_v<float>;
    const float v   = std::acos(std::clamp(-ray.z, -1.f, 1.f));
    if (!(u >= azimuth_.front().first && u < azimuth_.back().first && v >= polar_.front().first &&
          v < polar_.back().first)) {
        return 0.f;
    }
    const auto           horizontal = Locate(azimuth_, u, false);
    const auto           vertical   = Locate(polar_, v, true);
    std::array<float, 4> samples;
    for (std::size_t x = 0; x < 4; ++x) {
        std::array<float, 4> column;
        for (std::size_t y = 0; y < 4; ++y) {
            column[y] = intensity_[horizontal.offsets_[x] + vertical.offsets_[y]];
        }
        samples[x] = vertical.Interpolate(column);
    }
    return std::max(0.f, horizontal.Interpolate(samples));
}

}  // namespace XOS::Nerion
