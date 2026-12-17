/**
 * @file direct-triangles.h
 * @brief Emits local corner triples without dropping repeated, collinear or crossing samples.
 */

#ifndef TS_TESSELLATION_DIRECT_TRIANGLES_H
#define TS_TESSELLATION_DIRECT_TRIANGLES_H

#include "ear-clipper.h"
#include "quad-split.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <glm/vec2.hpp>

namespace XOS::TS::Detail {

/**
 * @brief Reuses projected storage per worker. Output always refers to original corner slots.
 */
class DirectTriangles final {
public:

    /**
     * @brief Emits a complete fan or ear clipping without performing a simplicity audit.
     * @param count Number of addressable corners, at least three.
     * @param position Returns the 3D point at a local corner index.
     * @param emit Consumes three local corners in source winding.
     */
    template <class Read, class Emit>
    void Run(uint32_t count, const Read& position, const Emit& emit) {
        if (count == 3) {
            emit(0, 1, 2);
            return;
        }
        if (count == 4) {
            const bool ac = DirectDiagonal(position(0), position(1), position(2), position(3));
            emit(0, 1, ac ? 2 : 3);
            emit(ac ? 0 : 1, 2, 3);
            return;
        }

        /*
         * Project relative to a local origin to avoid translation cancellation.
         * Choose axis order so the clipping result retains the source winding.
         */
        const auto origin = glm::dvec3(position(0));
        auto       last   = glm::dvec3(position(1)) - origin;
        glm::dvec3 normal(0);
        for (uint32_t i = 2; i < count; ++i) {
            const auto current = glm::dvec3(position(i)) - origin;
            normal += glm::cross(last, current);
            last = current;
        }
        const auto magnitude = glm::abs(normal);
        const int  axis      = magnitude.x >= magnitude.y && magnitude.x >= magnitude.z ? 0
                               : magnitude.y >= magnitude.z                             ? 1
                                                                                        : 2;
        const int  u         = (axis + (normal[axis] < 0 ? 2 : 1)) % 3;
        const int  v         = 3 - axis - u;

        /*
         * A fan visible from corner zero needs no circular list. Use the same
         * deterministic fan when a collapsed projection has no preferred ears.
         */
        const auto fan = [&] {
            for (uint32_t i = 2; i < count; ++i) {
                emit(0, i - 1, i);
            }
        };
        if (!(magnitude[axis] > 0)) {
            fan();
            return;
        }

        projected_.resize(count);
        bool       visible = true;
        glm::dvec2 previous(0);
        for (uint32_t i = 0; i < count; ++i) {
            const auto       point = position(i);
            const glm::dvec2 current(double(point[u]) - origin[u], double(point[v]) - origin[v]);
            projected_[i] = current;
            if (i >= 2 && previous.x * current.y <= previous.y * current.x) {
                visible = false;
            }
            previous = current;
        }
        if (visible) {
            fan();
            return;
        }

        const auto slots = clipper_.Clip(projected_, true);
        if (slots.size() != 3ull * (count - 2)) {
            fan();
            return;
        }
        for (size_t i = 0; i < slots.size(); i += 3) {
            emit(slots[i], slots[i + 1], slots[i + 2]);
        }
    }

private:

    /**
     * @brief Temporary coordinates and linked corner storage for non-fan rings.
     */
    std::vector<glm::dvec2> projected_;
    EarClipper              clipper_;
};

}

#endif
