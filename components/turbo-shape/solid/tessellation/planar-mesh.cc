/**
 * @file planar-mesh.cc
 * @brief Retains caller indexing and point insertion order for the planar display fill.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "planar-mesh.h"
#include "solid/construct/section.h"

#include <algorithm>

namespace XOS::TS::Solid {

namespace {
using Ring = std::vector<glm::dvec2>;

/**
 * @brief Restores input numbering while retaining positive exterior and negative hole traversal.
 * @param outer First ring.
 * @param holes Interior rings.
 * @return Validated triangulation or an empty error.
 */
PlanarMesh Fill(std::span<const glm::dvec2> outer, std::span<const Ring> holes) {
    Detail::Section section;
    PlanarMesh      result;
    result.status_ = Detail::PrepareLoops(outer, holes, {}, section);
    if (result.status_ != BodyStatus::SUCCESS) {
        return result;
    }
    for (std::size_t i = 0; i <= holes.size(); ++i) {
        const auto first = section.offsets_[i], end = section.offsets_[i + 1];
        const auto second = i ? holes[i - 1][1] : outer[1];
        if (section.points_[first + 1] != second) {
            std::reverse(section.points_.begin() + first + 1, section.points_.begin() + end);
            for (auto j = first; j < end; ++j) {
                section.next_[j] = j == first ? end - 1 : j - 1;
            }
        }
    }
    if (!Detail::FillSection(section)) {
        result.status_ = BodyStatus::TOPOLOGY;
        return result;
    }
    result.points_    = std::move(section.points_);
    result.triangles_ = std::move(section.fill_);
    return result;
}
}

/**
 * @brief Triangulates a list of loops while preserving the original vertex numbering.
 * @param loops Exterior followed by holes.
 * @return Complete two-dimensional display mesh.
 */
PlanarMesh TriangulatePlanar(std::span<const Ring> loops) {
    return loops.empty() ? PlanarMesh{} : Fill(loops.front(), loops.subspan(1));
}

/**
 * @brief Triangulates a sketch directly in its local plane.
 * @param region Source sketch.
 * @return Indexed display mesh or an input diagnostic.
 */
PlanarMesh TriangulatePlanar(const Region& region) {
    return Fill(region.outer_, region.holes_);
}

}
