/**
 * @file held-kernel.h
 * @brief Constructs and imports checked, immutable solids.
 * @details C++20 adaptation of SolidCore held geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_HELD_KERNEL_H
#define TS_SOLID_HELD_HELD_KERNEL_H

#include "assembled-body.h"
#include "body-assembly.h"
#include "bridge.h"
#include "capabilities.h"
#include "face-edit-history.h"
#include "imported-body.h"
#include "loft-profile.h"
#include "morph.h"
#include "planar-history.h"
#include "revolved-sheet.h"
#include "sheet-parts.h"
#include "sheet-view.h"
#include "stored-body.h"
#include "swept-sheet.h"
#include "tapered-fillet.h"

#include "solid/blend/blend.h"
#include "solid/blend/end-chamfer.h"
#include "solid/blend/variable.h"
#include "solid/blend/removing.h"
#include "solid/blend/vertex-chamfer.h"
#include "solid/boolean/boolean.h"
#include "solid/construct/helix.h"
#include "solid/construct/planar-sheet.h"
#include "solid/construct/point-sweep.h"
#include "solid/topo/body-compound.h"

#include <optional>
#include <string_view>
#include <utility>

namespace XOS::TS::Solid {

/**
 * @brief Stateless entry points for retained native solids.
 */
class HeldKernel {
public:

    /**
     * @brief Identifies the kernel used by returned bodies.
     * @return Backend name shared by all retained solids.
     */
    [[nodiscard]] static constexpr std::string_view Backend() noexcept {
        return HeldBody::Backend();
    }

    /**
     * @brief Reads the local kernel release identifier for diagnostics.
     * @return No value while the native kernel has no independently assigned version.
     */
    [[nodiscard]] static constexpr std::optional<std::string_view> Version() noexcept {
        return std::nullopt;
    }

    /**
     * @brief Lists the orders available for supported inputs of a native construction.
     * @details Planar patches and section lofts provide positional contact. Circular fillets
     *          and their equal-radius orthogonal three-way corners provide tangent contact.
     * @param by Construction whose continuity the caller wants to constrain.
     * @return Inclusive range or no value when the local backend has no such construction.
     */
    [[nodiscard]] static constexpr std::optional<ContinuityRange> ContinuityLevels(
        Construction by) noexcept {
        switch (by) {
        case Construction::PATCH:
        case Construction::LOFT_ENDS:     return ContinuityRange{Continuity::G0, Continuity::G0};
        case Construction::FILLET:
        case Construction::FILLET_CORNER: return ContinuityRange{Continuity::G1, Continuity::G1};
        case Construction::BRIDGE:        return ContinuityRange{Continuity::G0, Continuity::G3};
        case Construction::NETWORK:
        case Construction::MATCH:
        case Construction::BLEND_CURVE:
        case Construction::EXTEND:        return std::nullopt;
        }
        return std::nullopt;
    }

    /**
     * @brief Accepts a closed candidate only after the complete native inspection.
     * @param body Candidate solid.
     * @return Inspected native body or no value on failure.
     */
    [[nodiscard]] static std::optional<HeldBody> Hold(Body body);

    /**
     * @brief Spans two open chains of straight edges on planar bodies with an open tensor sheet.
     * @param a First retained solid.
     * @param picksA Points selecting the first edge chain.
     * @param b Second retained solid.
     * @param picksB Points selecting the second edge chain.
     * @param orders Contact at the two station sets, independently G0 through G3.
     * @param crown Relative changes to the end speeds, each in [-0.9, 3].
     * @param align Optional points defining departure directions from the chain midpoints.
     * @param seam Optional points selecting the initial ends of both chains.
     * @param samples Number of uniformly spaced stations from 5 to 401.
     * @param method Use the SMLib boundary construction where applicable, or force stations.
     * @return Open sheet and sampled gap, absent on unsupported or uncertified geometry.
     */
    [[nodiscard]] static std::optional<BridgeSheet> BlendBetween(
        const HeldBody&                          a,
        std::span<const glm::dvec3>              picksA,
        const HeldBody&                          b,
        std::span<const glm::dvec3>              picksB,
        std::array<Continuity, 2>                orders,
        glm::dvec2                               crown   = {},
        std::optional<std::array<glm::dvec3, 2>> align   = {},
        std::optional<std::array<glm::dvec3, 2>> seam    = {},
        unsigned                                 samples = 21,
        BridgeMethod                             method  = BridgeMethod::AUTOMATIC);

    /**
     * @brief Deforms a solid from a planar face onto a reference surface.
     * @param target Immutable solid containing the faces to deform.
     * @param base Reference solid or sheet supplying the projection plane.
     * @param baseFace Local index in the base reference.
     * @param control Reference solid or sheet supplying the destination.
     * @param controlFace Local index in the control reference.
     * @param options Projection, offset transfer, UV orientation, tolerance and selection.
     * @return A checked solid or no value when projection, fitting or topology is unresolved.
     */
    [[nodiscard]] static std::optional<HeldBody> Morph(
        const HeldBody&  target,
        SheetView        base,
        std::size_t      baseFace,
        SheetView        control,
        std::size_t      controlFace,
        const HeldMorph& options = {});

    /**
     * @brief Reconstructs geometry and local identity maps in one inspection pass.
     * @param record Independent input boundary and vertex tolerances.
     * @return Independent body and source-to-local maps or no value on invalid input.
     */
    [[nodiscard]] static std::optional<ImportedBody> Import(const BodyRecord& record);

    /**
     * @brief Restores a versioned planar solid after topology and geometry checks.
     * @param stored Native shape and optional local numbering from HeldBody::Store.
     * @return An independent checked body or no value for an incompatible or unsafe cache entry.
     */
    [[nodiscard]] static std::optional<HeldBody> Restore(const StoredBody& stored);

    /**
     * @brief Finishes an edited straight-edged planar shell in canonical order.
     * @param assembly Detached face slots, line segments and trims.
     * @param from Optional original operand for attaching construction history.
     * @param faces Source descriptions in assembly order, skipping deleted faces.
     * @return Checked solid with maps, or no value on a failed reconstruction.
     */
    [[nodiscard]] static std::optional<AssembledBody> Assemble(
        const BodyAssembly&                  assembly,
        const HeldBody*                      from  = nullptr,
        std::span<const AssemblyFaceHistory> faces = {});

    /**
     * @brief Interpolates corresponding sketch chains without adding end caps.
     * @param sections Two through fifty parallel, consistently ordered planar profiles.
     * @param degree Degree across the profiles, one through three, limited by their count.
     * @return Oriented sheet with shared edges or no value for ambiguous or folded walls.
     */
    [[nodiscard]] static std::optional<SweptSheet> LoftSheet(
        std::span<const LoftProfile> sections,
        unsigned                     degree = 3);

    /**
     * @brief Pulls open or closed sketch chains between signed normal levels without caps.
     * @param plane Orthonormal sketch frame.
     * @param chains Ordered, nonintersecting segment chains. Controls are copied on entry.
     * @param start First height along the plane normal.
     * @param end Other height. The lower level always starts the sweep.
     * @return Oriented open sheet with source segments or no value for invalid geometry.
     */
    [[nodiscard]] static std::optional<SweptSheet> ExtrudeSheet(
        const PlaneForm&             plane,
        std::span<const SketchChain> chains,
        double                       start,
        double                       end);

    /**
     * @brief Sweeps uncapped sketch chains along a connected spatial path.
     * @param plane Initial orthonormal sketch placement.
     * @param chains Simple disjoint chains. Each may be open or closed.
     * @param path Clamped path pieces in travel order, borrowed during construction.
     * @param frame Translate along a transverse spline or follow a straight or mitred path.
     * @return Independent walls or no value for unsupported motion, contact or cancellation.
     */
    [[nodiscard]] static std::optional<SweptSheet> SweepSheet(
        const PlaneForm&             plane,
        std::span<const SketchChain> chains,
        std::span<const Curve>       path,
        SweepFrame                   frame = SweepFrame::FOLLOW);

    /**
     * @brief Sweeps chains along lines, interpolated paths or explicit spatial spans.
     * @param plane Initial orthonormal sketch placement.
     * @param chains Simple disjoint chains in the sketch.
     * @param path Borrowed path pieces in drawing order.
     * @param frame Section transport used for the resulting path curves.
     * @return Independent walls or no value when path conversion or sweep validation fails.
     */
    [[nodiscard]] static std::optional<SweptSheet> SweepSheet(
        const PlaneForm&             plane,
        std::span<const SketchChain> chains,
        std::span<const PointPiece>  path,
        SweepFrame                   frame = SweepFrame::FOLLOW);

    /**
     * @brief Revolves planar sketch chains about a line in sketch coordinates without caps.
     * @param plane Orthonormal sketch frame.
     * @param chains Disjoint one-sided chains. An open partial turn requires one segment per chain.
     * @param axisOrigin Point on the axis in sketch coordinates.
     * @param axisDir Nonzero axis direction in sketch coordinates.
     * @param start Initial angle in radians, at most one turn in either direction.
     * @param sweep Signed rotation in radians. Positive turns toward the sketch normal.
     * @return Independent oriented shells or no value on contact, invalid geometry or cancellation.
     */
    [[nodiscard]] static std::optional<RevolvedSheet> RevolveSheet(
        const PlaneForm&             plane,
        std::span<const SketchChain> chains,
        glm::dvec2                   axisOrigin,
        glm::dvec2                   axisDir,
        double                       start,
        double                       sweep);

    /**
     * @brief Constructs independent planar faces from unordered closed spatial curves.
     * @param loops Straight or rational edges of disjoint rings, holes and islands.
     * @return Immutable planar sheet, or no value for ambiguous nesting or invalid geometry.
     */
    [[nodiscard]] static std::optional<PlanarSheet> PlanarFaces(
        std::span<const PlacedSegment> loops);

    /**
     * @brief Splits a polygonal face only where a bounded sheet separates its material.
     * @param body One planar face with straight edges and optional holes.
     * @param sheet Independent bounded polygonal cutter, also with optional holes.
     * @return Independent regions, an empty list for no split or no value on failure.
     */
    [[nodiscard]] static std::optional<std::vector<PlanarSheet>> SplitSheetWhereItCuts(
        const PlanarSheet& body,
        const PlanarSheet& sheet);

    /**
     * @brief Retains distinct regions nearest the supplied world points after a finite cut.
     * @param body Single polygonal target face.
     * @param sheet Bounded polygonal cutter.
     * @param points One to ten thousand region picks. Repeated picks keep one copy.
     * @return Separate trimmed sheets or no value for a miss, ambiguous pick or invalid input.
     */
    [[nodiscard]] static std::optional<std::vector<PlanarSheet>>
    TrimKeep(const PlanarSheet& body, const PlanarSheet& sheet, std::span<const glm::dvec3> points);

    /**
     * @brief Trims two polygonal faces against their original bounds in one transaction.
     * @param a First face.
     * @param b Second face.
     * @param keepA World point selecting a region of the first face.
     * @param keepB World point selecting a region of the second face.
     * @return Both retained regions, or no value if either cut fails. No implicit extension.
     */
    [[nodiscard]] static std::optional<std::pair<PlanarSheet, PlanarSheet>> MutualTrim(
        const PlanarSheet& a,
        const PlanarSheet& b,
        const glm::dvec3&  keepA,
        const glm::dvec3&  keepB);

    /**
     * @brief Fits one planar patch through picked edges of a solid or a selected sheet.
     * @param body Immutable input, with edge numbers local to this selection.
     * @param at World points selecting one closed unbranched loop, in any order.
     * @param history Optional output-to-input edge map. The face is new.
     * @return Independent face or no value for nonplanar or unsafe boundaries.
     */
    [[nodiscard]] static std::optional<PlanarSheet>
    PatchEdges(SheetView body, std::span<const glm::dvec3> at, PlanarHistory* history = nullptr);

    /**
     * @brief Fits one planar patch through picked edges of an uncapped sweep.
     * @param body Immutable input, with edge numbers local to this selection.
     * @param at World points selecting one closed unbranched loop, in any order.
     * @param history Optional output-to-input edge map. The face is new.
     * @return Independent face or no value for nonplanar or unsafe boundaries.
     */
    [[nodiscard]] static std::optional<PlanarSheet> PatchEdges(
        const SweptSheet&           body,
        std::span<const glm::dvec3> at,
        PlanarHistory*              history = nullptr);

    /**
     * @brief Caps one free rim of a retained selection on an existing plane.
     * @param body Immutable source of the rim.
     * @param at World points on one free cycle.
     * @param support Owner of the support face.
     * @param face Local face index in the support selection.
     * @param tolerance Maximum selection and plane distance in [1e-9,1] model units.
     * @param history Optional local edge ids from body and face id from support.
     * @return Separate planar cap or no value on an unresolved pick, support or trim.
     */
    [[nodiscard]] static std::optional<PlanarSheet> PatchEdgesOnFace(
        SheetView                   body,
        std::span<const glm::dvec3> at,
        SheetView                   support,
        std::size_t                 face,
        double                      tolerance,
        PlanarHistory*              history = nullptr);

    /**
     * @brief Caps one free rim of an uncapped sweep on an existing plane.
     * @param body Immutable source of the rim.
     * @param at World points on one free cycle.
     * @param support Owner of the support face.
     * @param face Local face index in the support selection.
     * @param tolerance Maximum selection and plane distance in [1e-9,1] model units.
     * @param history Optional local edge ids from body and face id from support.
     * @return Separate planar cap or no value on an unresolved pick, support or trim.
     */
    [[nodiscard]] static std::optional<PlanarSheet> PatchEdgesOnFace(
        const SweptSheet&           body,
        std::span<const glm::dvec3> at,
        SheetView                   support,
        std::size_t                 face,
        double                      tolerance,
        PlanarHistory*              history = nullptr);

    /**
     * @brief Moves chosen straight edges of a single planar rim outward on its original support.
     * @param sheet A single planar face without holes.
     * @param at Model-space points picking the edges.
     * @param distance Positive extension in model units.
     * @param history Optional ancestry updated only after the entire rim passes inspection.
     * @return Independent sheet or no value if the extension collapses or crosses a boundary.
     */
    [[nodiscard]] static std::optional<PlanarSheet> ExtendEdges(
        const PlanarSheet&          sheet,
        std::span<const glm::dvec3> at,
        double                      distance,
        PlanarHistory*              history = nullptr);

    /**
     * @brief Restores selected holes and optionally the parameter rectangle on a planar sheet.
     * @param sheet Original sheet, possibly containing other islands.
     * @param face Local face index.
     * @param holes Omit to remove all holes or pass picks within or near their rims.
     * @param outer Replace the exterior by its parameter box.
     * @param inPlace Retain the other faces if the restored material remains disjoint.
     * @param history Optional ancestry written after validation.
     * @return Edited sheet or no value if any pick, trim or nesting is invalid.
     */
    [[nodiscard]] static std::optional<PlanarSheet> Untrim(
        const PlanarSheet&                         sheet,
        std::size_t                                face,
        std::optional<std::span<const glm::dvec3>> holes   = {},
        bool                                       outer   = false,
        bool                                       inPlace = false,
        PlanarHistory*                             history = nullptr);

    /**
     * @brief Copies an untrimmed planar face from a held solid or a face selection.
     * @param body Source solid or selected sheet.
     * @param face Local face number.
     * @param holes Omit for all holes, or pick the individual holes to remove.
     * @param outer Restore the outer boundary to its original parameter span.
     * @param history Optional input face and edge numbers on success.
     * @return Independent planar sheet or no value for unsupported geometry or invalid picks.
     */
    [[nodiscard]] static std::optional<PlanarSheet> Untrim(
        SheetView                                  body,
        std::size_t                                face,
        std::optional<std::span<const glm::dvec3>> holes   = {},
        bool                                       outer   = false,
        PlanarHistory*                             history = nullptr);

    /**
     * @brief Copies selected planar faces onto their parallel support.
     * @param sheet Immutable planar sheet.
     * @param faces Local faces to copy, with duplicate selections ignored.
     * @param distance Signed distance along the support normal. Zero copies the faces.
     * @param tolerance Allowed stitching distance in model units.
     * @param history Optional source ids, unchanged on failure.
     * @return A checked sheet or no value if the selected trims cannot be preserved.
     */
    [[nodiscard]] static std::optional<PlanarSheet> OffsetSurface(
        const PlanarSheet&           sheet,
        std::span<const std::size_t> faces,
        double                       distance,
        double                       tolerance = .01,
        PlanarHistory*               history   = nullptr);

    /**
     * @brief Copies coplanar bounded faces from a retained solid or selection.
     * @param body Source solid or selected faces.
     * @param faces Local indices of faces sharing an oriented plane.
     * @param distance Signed distance along their common outward normal.
     * @param tolerance Allowed stitching distance in model units.
     * @param history Optional input face and edge numbers on success.
     * @return A checked planar sheet, or no value if disjoint trims cannot be certified.
     */
    [[nodiscard]] static std::optional<PlanarSheet> OffsetSurface(
        SheetView                    body,
        std::span<const std::size_t> faces,
        double                       distance,
        double                       tolerance = .01,
        PlanarHistory*               history   = nullptr);

    /**
     * @brief Thickens one bounded planar face into a checked solid.
     * @param sheet Single material face with optional holes.
     * @param thickness Signed distance along its normal.
     * @param symmetric Split the magnitude equally about the support.
     * @return Checked solid or no value for an unsupported profile.
     */
    [[nodiscard]] static std::optional<HeldBody>
    Thicken(const PlanarSheet& sheet, double thickness, bool symmetric = false);

    /**
     * @brief Raises a lip along one boundary of a planar face with one opening.
     * @param body Checked source retained unchanged.
     * @param at Pick on the planar rim.
     * @param width Positive width measured into the face.
     * @param height Positive distance along its outward normal.
     * @param outside Follow the outer boundary when true, the opening otherwise.
     * @param history Optional face and generating edge origins committed on success.
     * @return Checked solid or no value for an invalid pick, offset or shell.
     */
    [[nodiscard]] static std::optional<HeldBody> RaiseBand(
        const HeldBody&  body,
        glm::dvec3       at,
        double           width,
        double           height,
        bool             outside,
        FaceEditHistory* history = nullptr);

    /**
     * @brief Moves picked supports along their outward normals and retrims their neighbors.
     * @param body Checked source solid.
     * @param at Bounded face picks. Repeated picks move the support only once.
     * @param distance Signed normal shift.
     * @param history Optional face ancestry written only on success.
     * @return Checked solid or no value if a pick or reconstruction fails.
     */
    [[nodiscard]] static std::optional<HeldBody> OffsetFaces(
        const HeldBody&             body,
        std::span<const glm::dvec3> at,
        double                      distance,
        FaceEditHistory*            history = nullptr);

    /**
     * @brief Builds a clearance tool by offsetting selected or all supports.
     * @param body Checked tool.
     * @param faces Omit for the entire tool. An explicit selection must be nonempty.
     * @param distance Signed clearance.
     * @param round Optional blend radius. Unsupported blends fail atomically.
     * @param history Optional face ancestry written only on success.
     * @return Checked tool or no value for unsupported geometry.
     */
    [[nodiscard]] static std::optional<HeldBody> OffsetTool(
        const HeldBody&                            body,
        std::optional<std::span<const glm::dvec3>> faces,
        double                                     distance,
        std::optional<double>                      round   = {},
        FaceEditHistory*                           history = nullptr);

    /**
     * @brief Turns one support about an axis and translates it in world coordinates.
     * @param body Checked solid.
     * @param at Point on the bounded face.
     * @param translate Displacement after rotation.
     * @param origin Axis origin.
     * @param axis Nonzero rotation axis.
     * @param angle Signed rotation in radians.
     * @param history Optional face ancestry written only on success.
     * @return Checked solid or no value if trimming fails.
     */
    [[nodiscard]] static std::optional<HeldBody> TransformFace(
        const HeldBody&  body,
        glm::dvec3       at,
        glm::dvec3       translate,
        glm::dvec3       origin,
        glm::dvec3       axis,
        double           angle,
        FaceEditHistory* history = nullptr);

    /**
     * @brief Tilts picked walls inward along the pull direction about their neutral sections.
     * @param body Checked solid.
     * @param faces Points on the selected walls.
     * @param neutral Fixed plane.
     * @param pull Direction of withdrawal.
     * @param angle Signed draft in radians.
     * @param history Optional face ancestry written only on success.
     * @return Checked solid or no value on failure.
     */
    [[nodiscard]] static std::optional<HeldBody> Draft(
        const HeldBody&             body,
        std::span<const glm::dvec3> faces,
        const PlaneForm&            neutral,
        glm::dvec3                  pull,
        double                      angle,
        FaceEditHistory*            history = nullptr);

    /**
     * @brief Hollows a solid inward and trims the openings on their original supports.
     * @param body Checked source solid.
     * @param open Points on faces to open.
     * @param thickness Positive wall thickness.
     * @param history Optional face ancestry written only on success.
     * @return Checked hollow solid or no value on failure.
     */
    [[nodiscard]] static std::optional<HeldBody> Shell(
        const HeldBody&             body,
        std::span<const glm::dvec3> open,
        double                      thickness,
        FaceEditHistory*            history = nullptr);

    /**
     * @brief Builds a solid from a connected open sheet.
     * @param sheet Checked sheet with compatible face orientations.
     * @param thickness Signed distance along the sheet normal.
     * @param symmetric Allocate half the magnitude on each side.
     * @param history Optional ancestry in local sheet ids written only on success.
     * @return Checked solid or no value for an invalid wall or unsupported sheet.
     */
    [[nodiscard]] static std::optional<HeldBody> Thicken(
        const HeldSheet& sheet,
        double           thickness,
        bool             symmetric = false,
        FaceEditHistory* history   = nullptr);

    /**
     * @brief Copies faces picked by display triangle corners and centers.
     * @param body Solid or retained sheet.
     * @param at Nonempty world picks.
     * @return Checked copy or no value when the selection cannot be resolved.
     */
    [[nodiscard]] static std::optional<HeldSheet> CopyFaces(
        SheetView                   body,
        std::span<const glm::dvec3> at);

    /**
     * @brief Copies faces in first occurrence order.
     * @param body Solid or retained sheet.
     * @param faces Nonempty local face indices.
     * @return Exact subset or no value for missing or pinched faces.
     */
    [[nodiscard]] static std::optional<HeldSheet> CopyFacesByIndex(
        SheetView                    body,
        std::span<const std::size_t> faces);

    /**
     * @brief Deletes faces and their unused edges and vertices, leaving free rims.
     * @param body Solid or retained sheet.
     * @param faces Local indices to remove.
     * @return Remaining faces or no value for an empty edit or invalid remainder.
     */
    [[nodiscard]] static std::optional<HeldSheet> RemoveFaces(
        SheetView                    body,
        std::span<const std::size_t> faces);

    /**
     * @brief Flips selected sheet components without changing their parameterization.
     * @param sheet Open or closed face selection.
     * @param at World picks or all faces when empty.
     * @return Reoriented selection or no value if adjacent faces would disagree.
     */
    [[nodiscard]] static std::optional<HeldSheet> ReverseFaces(
        const HeldSheet&            sheet,
        std::span<const glm::dvec3> at = {});

    /**
     * @brief Reverses complete components selected by local face indices.
     * @param sheet Retained selection.
     * @param faces Local indices, empty for all faces.
     * @return Reoriented selection or no value on an inconsistent shared edge.
     */
    [[nodiscard]] static std::optional<HeldSheet> ReverseFacesByIndex(
        const HeldSheet&             sheet,
        std::span<const std::size_t> faces);

    /**
     * @brief Detaches each picked face into a separate sheet.
     * @param body Solid or retained sheet.
     * @param at World picks or all faces when empty.
     * @return Detached faces and optional remainder, or no value if any part is invalid.
     */
    [[nodiscard]] static std::optional<SheetParts> Unstitch(
        SheetView                   body,
        std::span<const glm::dvec3> at = {});

    /**
     * @brief Separates each chosen face while retaining all source references.
     * @param body Solid or retained sheet.
     * @param faces Local indices, empty for all faces.
     * @return Detached faces and optional remainder, absent for an invalid selection.
     */
    [[nodiscard]] static std::optional<SheetParts> UnstitchFaces(
        SheetView                    body,
        std::span<const std::size_t> faces);

    /**
     * @brief Rejoins shared faces or sews independent planar pieces into one closed solid.
     * @param sheets Face selections from one or several immutable sources.
     * @param tolerance First pass distance. Nonpositive values select the default.
     * @return Checked assembly. Mixed sources require a connected closed planar shell.
     */
    [[nodiscard]] static std::optional<HeldSheet> Stitch(
        std::span<const HeldSheet> sheets,
        double                     tolerance = 0.);

    /**
     * @brief Rejoins all detached faces and the retained remainder by shared source edges.
     * @param parts Result of a separation.
     * @param tolerance Finite sewing tolerance for coincident source edges.
     * @return Checked assembly or no value for overlap, mixed owners or a pinch.
     */
    [[nodiscard]] static std::optional<HeldSheet> Stitch(
        const SheetParts& parts,
        double            tolerance = 0.);

    /**
     * @brief Extrudes each sketch between two signed plane levels in input order.
     * @param regions Ordered polygonal profiles with their frames.
     * @param start First normal level.
     * @param end Second normal level.
     * @return All solids in order or no value if any profile fails.
     */
    [[nodiscard]] static std::optional<std::vector<HeldBody>>
    Extrude(std::span<const Region> regions, double start, double end);

    /**
     * @brief Revolves regions about an axis expressed in the sketch frame.
     * @param regions Ordered polygonal regions.
     * @param origin Point on the local axis.
     * @param direction Nonzero local axis direction.
     * @param angle Signed radians.
     * @return Closed solids in order or no value on failure.
     */
    [[nodiscard]] static std::optional<std::vector<HeldBody>>
    Revolve(std::span<const Region> regions, glm::dvec2 origin, glm::dvec2 direction, double angle);

    /**
     * @brief Merges coplanar profiles and extrudes their material together.
     * @param regions Coplanar profiles.
     * @param start Lower level.
     * @param end Upper level.
     * @return One inspected compound or no value for invalid material.
     */
    [[nodiscard]] static std::optional<BodyCompound>
    ExtrudeMaterial(std::span<const Region> regions, double start, double end);

    /**
     * @brief Extrudes a profile with an optional straight foot and mitered draft.
     * @param region Sketch profile.
     * @param height Signed normal travel.
     * @param draft Inward draft angle in radians.
     * @param foot Straight length before the draft.
     * @return Inspected native body or no value on failure.
     */
    [[nodiscard]] static std::optional<HeldBody>
    ExtrudeTapered(const Region& region, double height, double draft, double foot = 0.);

    /**
     * @brief Builds a full sphere with a validated natural seam.
     * @param center Sphere center.
     * @param radius Positive radius.
     * @param place Optional placement.
     * @return Inspected native body or no value on failure.
     */
    [[nodiscard]] static std::optional<HeldBody>
    Ball(const glm::dvec3& center, double radius, const glm::dmat4& place = glm::dmat4(1.));

    /**
     * @brief Caps a directed sweep of a closed spatial profile.
     * @param profile Oriented curve chains.
     * @param direction Travel direction.
     * @param distance Sweep length.
     * @return Inspected native body or no value on failure.
     */
    [[nodiscard]] static std::optional<HeldBody>
    ExtrudeCurves(std::span<const Curve> profile, const glm::dvec3& direction, double distance);

    /**
     * @brief Turns a closed spatial profile with caps on a partial turn.
     * @param profile Oriented spatial profile.
     * @param axis World axis.
     * @param angle Signed radians.
     * @return Inspected native body or no value on failure.
     */
    [[nodiscard]] static std::optional<HeldBody>
    RevolveCurves(std::span<const Curve> profile, const RotationAxis& axis, double angle);

    /**
     * @brief Carries a sketch along a chain of spatial curves.
     * @param region Section.
     * @param path Ordered spine.
     * @param frame Orientation law.
     * @return Inspected native body or no value on failure.
     */
    [[nodiscard]] static std::optional<HeldBody>
    Sweep(const Region& region, std::span<const Curve> path, SweepFrame frame = SweepFrame::FOLLOW);

    /**
     * @brief Sweeps a sketch along piecewise sampled paths with placement laws.
     * @param region Section.
     * @param path Path spans.
     * @param options Placement, twist, scaling and rail laws.
     * @return Inspected native body or no value on failure.
     */
    [[nodiscard]] static std::optional<HeldBody> SweepPoints(
        const Region&               region,
        std::span<const PointPiece> path,
        const SweepOptions&         options = {});

    /**
     * @brief Sweeps a meridian profile along a signed helix.
     * @param region Meridian section.
     * @param helix Pitch, axis, turns and radial law.
     * @return Inspected native body or no value on failure.
     */
    [[nodiscard]] static std::optional<HeldBody> SweepHelix(
        const Region& region,
        const Helix&  helix);

    /**
     * @brief Connects matching planar regions including their holes.
     * @param sections Ordered regions.
     * @param degree Requested loft degree.
     * @return Inspected native body or no value on failure.
     */
    [[nodiscard]] static std::optional<HeldBody> LoftRegions(
        std::span<const Region> sections,
        unsigned                degree = 3);

    /**
     * @brief Interpolates closed spatial section curves without guide rails.
     * @param sections Matched profile sections.
     * @param degree Requested loft degree.
     * @return Inspected native body or no value on failure.
     */
    [[nodiscard]] static std::optional<HeldBody> Loft(
        std::span<const std::vector<Curve>> sections,
        unsigned                            degree = 3);

    /**
     * @brief Closes a planar profile at a finite apex.
     * @param section Base profile.
     * @param apex World apex.
     * @return Inspected native body or no value on failure.
     */
    [[nodiscard]] static std::optional<HeldBody> LoftToPoint(
        const Region&     section,
        const glm::dvec3& apex);

    /**
     * @brief Closes a profile at a tangent apex with quarter-ellipse walls.
     * @param section Base profile.
     * @param apex World apex.
     * @return Inspected native body or no value on failure.
     */
    [[nodiscard]] static std::optional<HeldBody> LoftToPointTangent(
        const Region&     section,
        const glm::dvec3& apex);

    /**
     * @brief Tests mirror symmetry of the combined material.
     * @param parts Native held solids.
     * @param origin Point on the mirror plane.
     * @param normal Mirror plane normal.
     * @return Symmetry verdict or no value for unresolved input.
     */
    [[nodiscard]] static std::optional<bool>
    MirrorSymmetric(std::span<const HeldBody> parts, glm::dvec3 origin, glm::dvec3 normal);

    /**
     * @brief Computes a regularized operation on two retained inputs.
     * @param a First solid.
     * @param b Second solid.
     * @param op Material selection.
     * @return Checked pieces, an empty list for no material, or no value on refusal.
     */
    [[nodiscard]] static std::optional<std::vector<HeldBody>>
    Boolean(const HeldBody& a, const HeldBody& b, BoolOp op);

    /**
     * @brief Unites a nonempty selection of retained solids.
     * @param bodies Immutable operands.
     * @return All verified material components or no value on failure.
     */
    [[nodiscard]] static std::optional<std::vector<HeldBody>> UnionAll(
        std::span<const HeldBody> bodies);

    /**
     * @brief Rounds the selected edges using a common radius.
     * @param body Immutable input.
     * @param picks Model-space points near visible edges.
     * @param radius Positive rolling radius.
     * @return Inspected native body or no value on failure.
     */
    [[nodiscard]] static std::optional<HeldBody>
    Fillet(const HeldBody& body, std::span<const glm::dvec3> picks, double radius);

    /**
     * @brief Builds a checked box round with the picks swallowed before a second pass.
     * @param body Immutable stock.
     * @param picks Distinct source picks in application order.
     * @param radius Common rolling radius.
     * @param turn Turn preference, irrelevant when no turn corner survives.
     * @return Inspected result and ordered swallowed picks, or no value for unsupported cases.
     */
    [[nodiscard]] static std::optional<RemovingResult<HeldBody>> FilletRemoving(
        const HeldBody&             body,
        std::span<const glm::dvec3> picks,
        double                      radius,
        FilletTurn                  turn = FilletTurn::MITRE);

    /**
     * @brief Rounds the selected edges using the distance between contact rails.
     * @param body Immutable input.
     * @param picks Model-space points near visible edges.
     * @param chord Positive chord length.
     * @return Inspected native body or no value on failure.
     */
    [[nodiscard]] static std::optional<HeldBody>
    FilletChord(const HeldBody& body, std::span<const glm::dvec3> picks, double chord);

    /**
     * @brief Keeps constant rounds where they fit and tapers an obstructed straight edge.
     * @param body Immutable planar stock.
     * @param picks Model-space edge selections, in caller order.
     * @param radius Requested radius before limiting the contact band.
     * @return Checked solid and per-pick profiles, empty on an unresolved edit.
     */
    [[nodiscard]] static std::optional<TaperedFillet>
    FilletTapered(const HeldBody& body, std::span<const glm::dvec3> picks, double radius);

    /**
     * @brief Rounds a convex straight edge between planes with a varying radius.
     * @param body Immutable planar stock with transverse end caps.
     * @param edgeAt Model-space pick near the edge.
     * @param start Point selecting the nearer end of the edge.
     * @param law Checked radius profile along the edge.
     * @return Verified solid or no value for an unsupported or unsafe construction.
     */
    [[nodiscard]] static std::optional<HeldBody> FilletVariable(
        const HeldBody&     body,
        glm::dvec3          edgeAt,
        glm::dvec3          start,
        const RadiusSpline& law);

    /**
     * @brief Distributes a radius profile by length along a straight tangent chain.
     * @param body Immutable planar stock with transverse end caps.
     * @param edges Picks on one connected open chain, in any order.
     * @param start Point selecting the nearer terminal vertex.
     * @param law Checked radius profile along the complete chain.
     * @return Verified solid or no value for an unsupported or unsafe construction.
     */
    [[nodiscard]] static std::optional<HeldBody> FilletVariableChain(
        const HeldBody&             body,
        std::span<const glm::dvec3> edges,
        glm::dvec3                  start,
        const RadiusSpline&         law);

    /**
     * @brief Fits a variable round with an explicit planar support chart.
     * @param body Immutable planar stock with transverse end caps.
     * @param edges Collinear chain picks, in any order. Repeated picks select one edge.
     * @param start Point selecting the first terminal of the oriented law.
     * @param law Radius profile over the full chain.
     * @param fit Analytic controls, physical planes or normalized swept supports.
     * @return Checked candidate or no value. A failed trace never switches modes.
     */
    [[nodiscard]] static std::optional<HeldBody> FilletVariableChain(
        const HeldBody&             body,
        std::span<const glm::dvec3> edges,
        glm::dvec3                  start,
        const RadiusSpline&         law,
        VariableFit                 fit);

    /**
     * @brief Rounds independent straight edges with curvature continuity on planar sides.
     * @param body Immutable planar solid with square end cuts.
     * @param picks Model-space points near visible edges.
     * @param radius Rolling radius fixing the two contact rails.
     * @return Inspected native body or no value for an invalid or unsupported selection.
     */
    [[nodiscard]] static std::optional<HeldBody>
    FilletG2(const HeldBody& body, std::span<const glm::dvec3> picks, double radius);

    /**
     * @brief Applies NVIDIA's six-sector setback treatment at a three-edge box corner.
     * @details A corner defaults to 1.5 radii. The optional G2 flag controls the edge
     * sections. The native corner itself constrains first derivatives across the seams.
     * With no three-way junction this dispatches to the requested ordinary edge round.
     * @param body Original immutable solid.
     * @param picks Model-space points near distinct physical edges.
     * @param radius Rolling radius used to locate the contact rails.
     * @param setbacks Optional vertex and travel pairs. The last matching distance wins.
     * @param curvature Select quintic curvature-continuous sections on the three rolls.
     * @return An inspected closed body or no value if the junction cannot be verified.
     */
    [[nodiscard]] static std::optional<HeldBody> FilletG2Corners(
        const HeldBody&                                body,
        std::span<const glm::dvec3>                    picks,
        double                                         radius,
        std::span<const std::pair<glm::dvec3, double>> setbacks  = {},
        bool                                           curvature = false);

    /**
     * @brief Builds tangent conic sections at two independent contact distances.
     * @param body Immutable planar solid with square end cuts.
     * @param picks Model-space points near independent straight edges.
     * @param distances Positive setbacks, starting on the more upward facing side.
     * @param flip Swap the two sides.
     * @return Inspected native body or no value for an invalid or unsupported selection.
     */
    [[nodiscard]] static std::optional<HeldBody> FilletTwoDistances(
        const HeldBody&             body,
        std::span<const glm::dvec3> picks,
        glm::dvec2                  distances,
        bool                        flip = false);

    /**
     * @brief Bevels the selected edges equally on both sides.
     * @details Complete solid cylinders in the default local frame retain the traced
     * cubic contacts and their per-edge zones. Other placements use the swept section.
     * @param body Immutable input.
     * @param picks Model-space points near visible edges.
     * @param distance Positive setback.
     * @return Inspected native body or no value on failure.
     */
    [[nodiscard]] static std::optional<HeldBody>
    Chamfer(const HeldBody& body, std::span<const glm::dvec3> picks, double distance);

    /**
     * @brief Tries an equal bevel, then carries a planar support past a concave edge.
     * @param body Immutable stock.
     * @param picks Model-space points near the requested edges.
     * @param distance Positive distance measured on both supports.
     * @return Checked solid, absent for an unsafe, unsupported or cancelled construction.
     */
    [[nodiscard]] static std::optional<HeldBody>
    ChamferCarryingFace(const HeldBody& body, std::span<const glm::dvec3> picks, double distance);

    /**
     * @brief Assigns one rolling radius to each selected edge.
     * @param body Immutable input.
     * @param picks Model-space points near visible edges.
     * @param radii Positive radii in pick order.
     * @return Inspected native body or no value on failure.
     */
    [[nodiscard]] static std::optional<HeldBody> FilletEach(
        const HeldBody&             body,
        std::span<const glm::dvec3> picks,
        std::span<const double>     radii);

    /**
     * @brief Rounds distinct edges specified as point and radius pairs in one operation.
     * @param body Immutable input.
     * @param edges One to 1000 model-space picks, each with its own positive radius.
     * @return Checked solid or no value for unsupported junctions, invalid picks or cancellation.
     */
    [[nodiscard]] static std::optional<HeldBody> FilletRadii(
        const HeldBody&                                body,
        std::span<const std::pair<glm::dvec3, double>> edges);

    /**
     * @brief Moves the end sections of three incident rounds back from a box corner.
     * @param body Immutable axis-aligned box.
     * @param picks Three distinct edge picks meeting at the selected vertex.
     * @param radius Positive rolling radius common to all three edges.
     * @param setbacks Vertex pick and distance along the edges. Empty uses ordinary rounds.
     * @return A closed inspected body or no value for unsupported or unsafe selections.
     */
    [[nodiscard]] static std::optional<HeldBody> FilletSetback(
        const HeldBody&                                body,
        std::span<const glm::dvec3>                    picks,
        double                                         radius,
        std::span<const std::pair<glm::dvec3, double>> setbacks);

    /**
     * @brief Bevels with a second setback or a face angle.
     * @param body Immutable input.
     * @param picks Model-space points near visible edges.
     * @param distance Positive first setback.
     * @param kind DISTANCES or ANGLE.
     * @param second Second setback or angle in radians.
     * @param flip Reverse face priority.
     * @return Inspected native body or no value on failure.
     */
    [[nodiscard]] static std::optional<HeldBody> ChamferSides(
        const HeldBody&             body,
        std::span<const glm::dvec3> picks,
        double                      distance,
        BlendKind                   kind,
        double                      second,
        bool                        flip = false);

    /**
     * @brief Bevels by distance or angle while retaining the original first support on extension.
     * @param body Immutable stock.
     * @param picks Model-space points near the requested edges.
     * @param distance Positive first setback.
     * @param kind DISTANCES or ANGLE.
     * @param second Second setback or angle in radians measured from the first face.
     * @param flip Choose the opposite face first.
     * @return Checked solid, absent for an unsafe, unsupported or cancelled construction.
     */
    [[nodiscard]] static std::optional<HeldBody> ChamferSidesCarryingFace(
        const HeldBody&             body,
        std::span<const glm::dvec3> picks,
        double                      distance,
        BlendKind                   kind,
        double                      second,
        bool                        flip = false);

    /**
     * @brief Cuts a conical chamfer in the end of a cylindrical shaft or bore.
     * @param body Immutable input.
     * @param end Crest and end plane dimensions.
     * @return Inspected native body or no value on failure.
     */
    [[nodiscard]] static std::optional<HeldBody> ChamferEnd(
        const HeldBody&   body,
        const EndChamfer& end);

    /**
     * @brief Chamfers selected vertices at independent distances on their incident edges.
     * @param body Immutable source solid.
     * @param vertices World points near distinct corners of three straight edges.
     * @param distances Positive setbacks assigned by X, then Y, then the remaining edge.
     * @param history Optional output maps, left untouched on failure or cancellation.
     * @return Independently validated solid or no value if any corner fails.
     */
    [[nodiscard]] static std::optional<HeldBody> ChamferVertices(
        const HeldBody&             body,
        std::span<const glm::dvec3> vertices,
        glm::dvec3                  distances,
        VertexChamferHistory*       history = nullptr);

private:

    /**
     * @brief Checks a planar record, preserving its original numbering and support charts.
     * @param record Private candidate whose boundary can be retained on success.
     * @return Immutable checked solid or no value if reconstruction failed.
     */
    [[nodiscard]] static std::optional<HeldBody> ImportPlanar(BodyRecord&& record);
};

}

#endif
