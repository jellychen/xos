/**
 * @file protected-knots.h
 * @brief Accumulates separate native parity and geometric checks for one sweep direction.
 */

#ifndef TS_TEST_SOLID_PROTECTED_KNOTS_H
#define TS_TEST_SOLID_PROTECTED_KNOTS_H

#include <cstdint>

namespace XOS::TS::Solid::ProtectedKnots {

/**
 * @brief One row per tensor family and direction. A zero first mismatch ID means no mismatch.
 */
struct Totals {
    /**
     * @brief Calls, rejections, discrepancies in status, shape or scalar fields, and first failed
     * ID.
     */
    unsigned calls_{}, native_failed_{}, local_failed_{}, status_{}, shape_{}, mismatches_{},
        first_{};

    /**
     * @brief Compared binary64 fields and differences including the sign of zero.
     */
    std::uint64_t fields_{}, different_{};

    /**
     * @brief Inputs with protected repeated nodes, changed tensors, and removed copies by
     * direction.
     */
    unsigned repeated_{}, changed_{}, removed_u_{}, removed_v_{};

    /**
     * @brief Physical locations inspected, sampled tolerance overruns and maximum displacement.
     */
    std::uint64_t samples_{};
    unsigned      over_budget_{};
    double        peak_{};

    /**
     * @brief Records one field of the full knot vector or homogeneous control net.
     * @param native Decoded SMLib value.
     * @param local Corresponding local value.
     */
    void Compare(double native, double local) noexcept;
};

}

#endif
