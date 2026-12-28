/**
 * @file removing-result.h
 * @brief Carries a checked blend and the original picks swallowed by earlier rounds.
 * @details Adapted from SolidCraft solidcore-ops blend::overflow_first. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_REMOVING_RESULT_H
#define TS_SOLID_BLEND_REMOVING_RESULT_H

#include <vector>
#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

/**
 * @brief An immutable candidate together with the complete ordered deletion report.
 */
template <class Model>
struct RemovingResult {
    /**
     * @brief Closed result after all surviving requested rounds have been made.
     */
    Model body_;

    /**
     * @brief Input points whose corresponding edges were completely removed before their turn.
     */
    std::vector<glm::dvec3> dropped_;
};

}

#endif
