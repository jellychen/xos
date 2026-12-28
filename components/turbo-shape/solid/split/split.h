/**
 * @file split.h
 * @brief Partitions solid boundaries with an oriented plane.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SPLIT_SPLIT_H
#define TS_SOLID_SPLIT_SPLIT_H

#include "body-division.h"
#include "body-parts.h"
#include "face-parts.h"
#include "split-record.h"
#include "split-tool.h"

namespace XOS::TS::Solid {

/**
 * @brief Cuts a closed solid by an infinite plane and closes all resulting components.
 * @details A box with one full-length quarter roll permits coordinate cuts through
 * the arc, along either tangency line, or transverse to the complete profile.
 * Oblique cuts may separate the tangent rails along the generators or cross the
 * full profile between caps when all projected rim poles lie strictly inside.
 * A reopened prism with one rational ruled wall supports transverse recuts
 * when every generator crosses strictly between the two planar caps.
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

/**
 * @brief Applies planes in order to every descendant of each selected face.
 * @param body Immutable straight-edged planar solid.
 * @param faces Distinct original face numbers in selection order.
 * @param tools Ordered plane cuts. Misses leave the current pieces unchanged.
 * @return Checked imprint with output ranges or no value on failure or no change.
 */
[[nodiscard]] std::optional<FaceParts>
SplitFaces(const Body& body, std::span<const std::size_t> faces, std::span<const PlaneForm> tools);

/**
 * @brief Imprints a tool only if it crosses every selected face.
 * @param body Immutable straight-edged planar solid.
 * @param faces Unique face numbers in source order of selection.
 * @param tool Plane, planar face or independently extended straight wires.
 * @return Owned result with face and edge history or no value on any miss or unsafe cut.
 */
[[nodiscard]] std::optional<SplitRecord>
SplitAllFaces(const Body& body, std::span<const std::size_t> faces, const SplitTool& tool);

/**
 * @brief Splits crossed faces and returns the untouched selection in request order.
 * @param body Immutable straight-edged planar solid.
 * @param faces Unique face numbers in source order of selection.
 * @param tool Plane, planar face or independently extended straight wires.
 * @return Owned result and complete ancestry or no value if nothing was cut or the tool failed.
 */
[[nodiscard]] std::optional<SplitRecord>
SplitFacesWhereCrossed(const Body& body, std::span<const std::size_t> faces, const SplitTool& tool);

/**
 * @brief Splits the whole solid with a single oriented planar support.
 * @param body Original solid.
 * @param tool Plane, planar support face or a single open straight swept line.
 * @return Independently closed parts or no value on unsupported, unsafe or missed cuts.
 */
[[nodiscard]] std::optional<BodyParts> SplitBodyWithTool(const Body& body, const SplitTool& tool);

/**
 * @brief Cuts with the actual bounded union of selected coplanar straight-edged faces.
 * @param body Target planar solid.
 * @param sheet Body holding the tool faces.
 * @param face Tool face included in the selection and defining the positive normal.
 * @param faces Additional face ids on the same sheet, possibly repeated.
 * @return Closed parts only if the bounded tool spans every section.
 */
[[nodiscard]] std::optional<BodyParts> SplitBodyByFaces(
    const Body&                  body,
    const Body&                  sheet,
    std::size_t                  face,
    std::span<const std::size_t> faces = {});

/**
 * @brief Separates material with one extended support, retaining original entity ids.
 * @param body Source planar solid or supported axial primitive.
 * @param tool Plane, planar face or a single extended straight line.
 * @return Ordered components, the unchanged snapshot on a miss, or no value for failure.
 */
[[nodiscard]] std::optional<BodyDivision> DivideBody(const Body& body, const SplitTool& tool);

/**
 * @brief Divides by a bounded union of coplanar tool faces without extending them.
 * @param body Planar target.
 * @param sheet Body carrying the selected faces.
 * @param face Required face defining the orientation.
 * @param faces Additional face numbers in the same tool snapshot.
 * @return Closed parts with ancestry or no value unless the tool cuts through.
 */
[[nodiscard]] std::optional<BodyDivision> DivideBodyByFaces(
    const Body&                  body,
    const Body&                  sheet,
    std::size_t                  face,
    std::span<const std::size_t> faces = {});

/**
 * @brief Divides a planar solid with a bounded sheet in an orthonormal frame.
 * @param body Target snapshot.
 * @param sheet Outer boundary and optional holes.
 * @return Ordered pieces or a whole snapshot on a supporting-plane miss. Invalid or
 *         insufficient coverage returns no value.
 */
[[nodiscard]] std::optional<BodyDivision> DivideBodyBySheet(const Body& body, const Region& sheet);

}

#endif
