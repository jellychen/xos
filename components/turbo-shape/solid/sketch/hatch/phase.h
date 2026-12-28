/**
 * @file phase.h
 * @brief Preserves exact phase across distant and negative line indices.
 * @details C++20 adaptation of SolidCore planar hatching. See solid/NOTICE.
 */

#ifndef TS_SOLID_SKETCH_HATCH_PHASE_H
#define TS_SOLID_SKETCH_HATCH_PHASE_H

#include "budget.h"
#include "parameter.h"

#include <compare>
#include <cstdint>

namespace XOS::TS::Solid::Detail::Hatch {

/**
 * @brief Unsigned magnitude of the signed 127-bit phase coefficient, stored most significant word
 * first.
 */
struct Magnitude {
    /**
     * @brief Upper and lower halves. The top bit is reserved for overflow detection.
     */
    std::uint64_t high_ = 0, low_ = 0;

    /**
     * @brief Compares magnitudes lexicographically.
     * @param other Second magnitude.
     * @return Numerical ordering.
     */
    auto operator<=>(const Magnitude& other) const noexcept = default;

    /**
     * @brief Counts significant bits, excluding leading zeros.
     * @return Zero for zero, otherwise the width.
     */
    [[nodiscard]] int Width() const noexcept;

    /**
     * @brief Aligns a magnitude at a smaller exponent.
     * @param bits Nonnegative distance.
     * @return Shifted magnitude.
     * @throws Refusal If the signed coefficient would overflow.
     */
    [[nodiscard]] Magnitude Left(int bits) const;

    /**
     * @brief Drops low bits for normalization or rounding.
     * @param bits Distance from zero through 126.
     * @return Truncated quotient.
     */
    [[nodiscard]] Magnitude Right(int bits) const noexcept;

    /**
     * @brief Forms a nonnegative difference.
     * @param rhs Magnitude no greater than this one.
     * @return Exact difference.
     */
    [[nodiscard]] Magnitude Minus(Magnitude rhs) const noexcept;
};

/**
 * @brief Signed odd coefficient times an integral power of two, canonical zero by default.
 */
class Phase {
public:

    /**
     * @brief Decodes a finite input without discarding subnormal bits.
     * @param value Binary64 input.
     * @param budget Shared work allowance.
     * @return Exact dyadic number.
     * @throws Refusal On invalid input or exhausted work.
     */
    [[nodiscard]] static Phase Read(double value, Budget& budget);

    /**
     * @brief Tests equality of normalized representations.
     * @param other Exact phase.
     * @return True for identical values.
     */
    bool operator==(const Phase& other) const noexcept = default;

    /**
     * @brief Adds or subtracts aligned dyadic values.
     * @param rhs Second operand.
     * @param budget Shared work allowance.
     * @param subtract Negate the second operand before addition.
     * @return Normalized sum.
     * @throws Refusal If the exact result exceeds the envelope.
     */
    [[nodiscard]] Phase Add(Phase rhs, Budget& budget, bool subtract = false) const;

    /**
     * @brief Multiplies by an exactly representable member index.
     * @param index Signed line or cycle index.
     * @param budget Shared work allowance.
     * @return Exact product.
     * @throws Refusal On overflow or exhaustion.
     */
    [[nodiscard]] Phase Times(std::int64_t index, Budget& budget) const;

    /**
     * @brief Computes a Euclidean floor with saturation beyond the padded index limit.
     * @param period Positive repeating period.
     * @param budget Shared work allowance.
     * @return Cycle index or an out-of-range sentinel.
     * @throws Refusal On a failed alignment or division.
     */
    [[nodiscard]] std::int64_t Floor(Phase period, Budget& budget) const;

    /**
     * @brief Rounds to nearest with ties to even and retains both adjacent numbers.
     * @param budget Shared work allowance.
     * @return Exact enclosure and nearest value.
     * @throws Refusal If the bounds cannot be represented.
     */
    [[nodiscard]] Parameter Round(Budget& budget) const;

private:

    /**
     * @brief Unsigned odd magnitude, binary exponent and sign of the canonical phase.
     */
    Magnitude value_{};
    int       exponent_ = 0;
    bool      negative_ = false;

    /**
     * @brief Removes trailing powers of two after an exact operation.
     * @param value Absolute coefficient.
     * @param power Binary exponent.
     * @param negative Sign before normalization.
     * @return Canonical representation.
     * @throws Refusal If the signed envelope is exceeded.
     */
    [[nodiscard]] static Phase Make(Magnitude value, int power, bool negative);
};

}

#endif
