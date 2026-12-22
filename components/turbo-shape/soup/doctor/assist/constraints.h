/**
 * @file constraints.h
 * @brief Owns manual decisions independently of the application selection buffers.
 */

#ifndef TS_SOUP_DOCTOR_ASSIST_CONSTRAINTS_H
#define TS_SOUP_DOCTOR_ASSIST_CONSTRAINTS_H

#include "choice.h"
#include "soup/doctor/doctor.h"

namespace XOS::TS::SoupDoctor::Detail {

/**
 * @brief Original-numbered selections restored with their source revision.
 */
struct Constraints {
    /**
     * @brief Complete locked polygons in source numbering.
     */
    std::vector<uint32_t> faces_;

    /**
     * @brief Feature edges that must remain present at their exact coordinates.
     */
    std::vector<Edge> edges_;

    /**
     * @brief Positive child shell representatives.
     */
    std::vector<uint32_t> solids_;

    /**
     * @brief Negative child shell representatives.
     */
    std::vector<uint32_t> cavities_;

    /**
     * @brief Required material probes.
     */
    std::vector<glm::dvec3> inside_;

    /**
     * @brief Required empty space probes.
     */
    std::vector<glm::dvec3> outside_;

    /**
     * @brief Boundary actions allocated on the first explicit closure.
     */
    std::vector<Choice> choices_;
};

}

#endif
