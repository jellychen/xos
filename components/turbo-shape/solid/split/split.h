/**
 * @file split.h
 * @brief Partitions solid boundaries with an oriented plane.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SPLIT_SPLIT_H
#define TS_SOLID_SPLIT_SPLIT_H

#include "body-parts.h"
#include "face-parts.h"

namespace XOS::TS::Solid {

/**
 * @brief Cuts a closed solid by an infinite plane and closes all resulting components.
 * @param body Immutable planar shell or supported round primitive.
 * @param tool Plane whose ordered axes define the positive normal.
 * @return Owned parts or no result for misses, contact alone or unsupported or unsafe cuts.
 */
[[nodiscard]] std::optional<BodyParts> SplitBody(const Body& body, const PlaneForm& tool);

/**
 * @brief Cuts a planar solid using a bounded planar sheet without extending its edges.
 * @param body Immutable solid with straight edges and planar faces.
 * @param sheet Oriented polygon, optionally with holes, in an orthonormal plane.
 * @return Closed components only when the sheet strictly covers every required cap.
 */
[[nodiscard]] std::optional<BodyParts> SplitBodyBySheet(const Body& body, const Region& sheet);

/**
 * @brief Trims a planar sheet by an infinite plane, keeping every piece on one side.
 * @param sheet Original bounded sheet.
 * @param tool Oriented cutting plane.
 * @param keep World point strictly on the side to retain.
 * @return Independent regions in the original frame or no result for a miss or unsafe trim.
 */
[[nodiscard]] std::optional<std::vector<Region>>
TrimKeep(const Region& sheet, const PlaneForm& tool, const glm::dvec3& keep);

/**
 * @brief Imprints an infinite plane on selected planar faces without separating the solid.
 * @param body Immutable planar solid.
 * @param faces Distinct snapshot face indices, borrowed for this call.
 * @param tool Plane spanning all selected faces.
 * @return Owned result or no value for invalid requests, no new seam or an unsafe edit.
 */
[[nodiscard]] std::optional<FaceParts>
SplitFaces(const Body& body, std::span<const std::size_t> faces, const PlaneForm& tool);

}

#endif
