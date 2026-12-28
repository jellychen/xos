/**
 * @file budget.h
 * @brief Bounds the total work across all families and holes of one hatch.
 * @details C++20 adaptation of SolidCore planar hatching. See solid/NOTICE.
 */

#ifndef TS_SOLID_SKETCH_HATCH_BUDGET_H
#define TS_SOLID_SKETCH_HATCH_BUDGET_H

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace XOS::TS::Solid::Detail::Hatch {

/**
 * @brief Internal refusal caught at the public boundary before any marks escape.
 */
struct Refusal {
    /**
     * @brief Static diagnostic from the first failed check.
     */
    std::string_view reason_;
};

/**
 * @brief Enforces admission and numerical progress.
 * @param valid Predicate established by the caller.
 * @param reason Static diagnostic for this check.
 * @throws Refusal When the predicate failed.
 */
inline void Require(bool valid, std::string_view reason = "unresolved clipping arithmetic") {
    if (!valid) {
        throw Refusal{reason};
    }
}

/**
 * @brief Remaining work counters for one independent request.
 */
class Budget {
public:

    /**
     * @brief Charges geometry work units.
     * @param count Number of units consumed.
     * @throws Refusal If the request would exceed 2000000 units.
     */
    void Work(std::size_t count = 1) {
        Require(count <= work_, "geometry work budget exhausted");
        work_ -= count;
    }

    /**
     * @brief Charges candidate line units.
     * @param count Number of units consumed.
     * @throws Refusal If the request would exceed 10000 units.
     */
    void Lines(std::uint64_t count) {
        Require(count <= lines_, "candidate line budget exhausted");
        lines_ -= static_cast<std::size_t>(count);
    }

    /**
     * @brief Charges dash step units.
     * @param count Number of units consumed.
     * @throws Refusal If the request would exceed 200000 units.
     */
    void Steps(std::uint64_t count) {
        Require(count <= steps_, "dash step budget exhausted");
        steps_ -= static_cast<std::size_t>(count);
    }

    /**
     * @brief Charges boundary event units.
     * @param count Number of units consumed.
     * @throws Refusal If the request would exceed 65536 units.
     */
    void Event(std::size_t count = 1) {
        Require(count <= event_, "boundary event budget exhausted");
        event_ -= count;
    }

    /**
     * @brief Charges output mark units.
     * @param count Number of units consumed.
     * @throws Refusal If the request would exceed 40000 units.
     */
    void Mark(std::size_t count = 1) {
        Require(count <= mark_, "output mark budget exhausted");
        mark_ -= count;
    }

private:

    /**
     * @brief Remaining geometry operations, candidate lines, dash visits, events and marks.
     */
    std::size_t work_ = 2000000, lines_ = 10000, steps_ = 200000, event_ = 65536, mark_ = 40000;
};

}

#endif
