/**
 * @file components.h
 * @brief Builds connected closed shells from candidate planar faces.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_COMPONENTS_H
#define TS_SOLID_TOPO_COMPONENTS_H

#include "body.h"
#include "component-map.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Separates disconnected components and validates each compacted shell.
 * @param points Shared original and section vertices.
 * @param faces Consumed candidate faces.
 * @param output Independently owned shells, discarded together on failure.
 * @param maps Optional source indices, one map per output shell.
 * @return True only for a nonempty family of closed solids.
 */
[[nodiscard]] bool BuildComponents(
    std::span<const glm::dvec3> points,
    std::vector<PlanarFace>&    faces,
    std::vector<Body>&          output,
    std::vector<ComponentMap>*  maps = nullptr);

}

#endif
