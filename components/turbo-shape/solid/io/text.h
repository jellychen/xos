/**
 * @file text.h
 * @brief Builds transactional text documents with a bounded output size.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_IO_TEXT_H
#define TS_SOLID_IO_TEXT_H

#include "codec.h"

#include <algorithm>

namespace XOS::TS::Solid {

namespace Detail {
/**
 * @brief Appends validated numeric and literal fields without per-number heap allocations.
 */
class Text {
public:

    /**
     * @brief Appends a borrowed fragment if capacity remains.
     * @param token Text to copy.
     */
    void Add(std::string_view token) {
        if (token.size() > Detail::kMaxBytes - bytes_.size()) {
            valid_ = false;
            return;
        }
        bytes_.append(token);
    }

    /**
     * @brief Formats an index or repetition count in decimal.
     * @param number Nonnegative integer.
     */
    void Index(std::size_t number) {
        char       digits[32];
        const auto result = std::to_chars(digits, digits + sizeof(digits), number);
        Add({digits, result.ptr});
    }

    /**
     * @brief Formats one finite value with enough digits for binary64 round trips.
     * @param value Coordinate, weight or knot.
     */
    void Real(double value) {
        if (!std::isfinite(value)) {
            valid_ = false;
            return;
        }
        char       digits[48];
        const auto result =
            std::to_chars(digits, digits + sizeof(digits), value, std::chars_format::general);
        if (result.ec != std::errc{}) {
            valid_ = false;
            return;
        }
        auto* exponent = std::find(digits, result.ptr, 'e');
        Add({digits, exponent});
        if (std::find(digits, exponent, '.') == exponent) {
            Add(".0");
        }
        if (exponent != result.ptr) {
            *exponent = 'E';
            Add({exponent, result.ptr});
        }
    }

    /**
     * @brief Reports overflow or an unrepresentable number.
     * @return True while all emitted data is valid.
     */
    [[nodiscard]] bool Valid() const noexcept {
        return valid_;
    }

    /**
     * @brief Publishes an entire successful document.
     * @param output Destination to receive ownership.
     * @return False without touching the destination on failure.
     */
    [[nodiscard]] bool Finish(std::string& output) {
        if (!valid_) {
            return false;
        }
        output.swap(bytes_);
        return true;
    }

private:

    /**
     * @brief Private candidate stream with sticky error state.
     */
    std::string bytes_;
    bool        valid_ = true;
};

/**
 * @brief Emits independent geometry in the caller's STEP numbering space.
 * @param out Transactional document buffer.
 * @param next Next unassigned identifier.
 * @param data Source of standalone curves and surfaces.
 * @param members Optional list of emitted geometry identifiers.
 * @return True after all supported entities have been written.
 */
[[nodiscard]] bool
StepEntities(Text& out, std::size_t& next, const Geometry& data, std::vector<unsigned>* members);

/**
 * @brief Writes exact STEP spline geometry into a shared numbering space.
 * @param out Document under construction.
 * @param next Next free positive identifier, updated past the spline.
 * @param u Curve or primary surface space.
 * @param v Secondary surface space, null for a curve.
 * @param controls Homogeneous controls in U-fastest order.
 * @param parameter Write a two-dimensional parameter curve.
 * @return True after writing all points and the spline.
 */
[[nodiscard]] bool StepSpline(
    Text&                       out,
    std::size_t&                next,
    const Basis&                u,
    const Basis*                v,
    std::span<const glm::dvec4> controls,
    bool                        parameter = false);

}

}

#endif
