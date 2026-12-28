/**
 * @file morph.h
 * @brief Controls the mapping between two bounded reference surfaces.
 * @details C++20 adaptation of SolidCraft HeldMorph. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_MORPH_H
#define TS_SOLID_HELD_MORPH_H

#include <cstddef>
#include <optional>
#include <span>
#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Options borrowed for one surface deformation.
 */
struct HeldMorph {
    /**
     * @brief Fixed projection direction, or normal projection when absent.
     */
    std::optional<glm::dvec3> along_{};

    /**
     * @brief Carry the full offset vector instead of transferring the signed height.
     */
    bool translate_ = false;

    /**
     * @brief Displacement multiplier. Zero preserves the original geometry.
     */
    double scale_ = 1.;

    /**
     * @brief Swap normalized parameters first, then apply the indicated reversals.
     */
    bool flip_u_ = false, flip_v_ = false, swap_uv_ = false;

    /**
     * @brief Maximum fitting and projection error in millimetres.
     */
    double tolerance_ = .01;

    /**
     * @brief Target face IDs. Empty selects the whole solid.
     */
    std::span<const std::size_t> faces_{};
};

}

#endif
