/**
 * @file event.h
 * @brief Records boundary contacts and open material spans.
 * @details C++20 adaptation of SolidCore planar hatching. See solid/NOTICE.
 */

#ifndef TS_SOLID_SKETCH_HATCH_EVENT_H
#define TS_SOLID_SKETCH_HATCH_EVENT_H

#include "bound.h"
#include "budget.h"
#include "parameter.h"

#include <utility>
#include <vector>

namespace XOS::TS::Solid::Detail::Hatch {

/**
 * @brief Open interval of material on a single hatch member.
 */
using Window = std::pair<Parameter, Parameter>;

/**
 * @brief One polygon vertex, directed edge crossing or circle root.
 */
struct Event {
    /**
     * @brief Source identifiers are local to a single member.
     */
    enum class Kind {
        /**
         * @brief Original vertex including repeated incident events.
         */
        VERTEX,
        /**
         * @brief Strict crossing from the lower half-plane to the upper half-plane.
         */
        EDGE,
        /**
         * @brief Analytic circle root or tangency.
         */
        CIRCLE
    };

    /**
     * @brief Parameter enclosure, stable boundary key and generating primitive.
     */
    Bound       at_;
    std::size_t key_;
    Kind        kind_;

    /**
     * @brief Parity change and signed multiplicity of a coincident boundary interval.
     */
    bool toggle_;
    int  boundary_;

    /**
     * @brief Original point or endpoints ordered by normal position, used to resolve close events.
     */
    glm::dvec2 low_{}, high_{};
};

/**
 * @brief Orders contacts and emits open material spans, excluding coincident edges.
 * @param events Member contacts reused as scratch space.
 * @param windows Cleared before the sweep.
 * @param budget Shared allowance including comparisons.
 * @throws Refusal On unresolved ordering or inconsistent parity.
 */
void Sweep(std::vector<Event>& events, std::vector<Window>& windows, Budget& budget);

}

#endif
