/**
 * @file body-data.h
 * @brief Stores a verified shell, its display connectivity and optional extrusion history.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_BODY_DATA_H
#define TS_SOLID_TOPO_BODY_DATA_H

#include "patch-mass.h"
#include "solid/construct/section.h"

namespace XOS::TS::Solid {

namespace Detail {

/**
 * @brief Candidate data published as an immutable snapshot after all shape checks succeed.
 */
struct BodyData {
    /**
     * @brief Shared sketch, signed height, sketch face index, centroid, area and volume.
     */
    std::shared_ptr<const Section> section_;
    double                         height_      = 0.;
    std::uint32_t                  sketch_face_ = 0;
    glm::dvec3                     centroid_{};
    double                         area_ = 0., volume_ = 0.;

    /**
     * @brief Extra integrals computed in the same pass as curved volume and area.
     */
    std::unique_ptr<const PatchMass> patch_mass_;

    /**
     * @brief Shell, planar triangle partition and its source face indices.
     */
    Boundary                   shell_;
    std::vector<glm::uvec3>    triangles_;
    std::vector<std::uint32_t> labels_;

    /**
     * @brief Directed use indices of triangle corners for arbitrary planar shells.
     * Procedurally generated prisms use their implicit corner layout instead.
     */
    std::vector<glm::uvec3> corners_;
};

/**
 * @brief Packs imported face corners, preserving welded indices across sharp boundaries.
 * @param data Verified shell with explicit corner indices.
 * @param tolerance Maximum float packing error in model units.
 * @param origin Local render origin.
 * @return Mesh or a diagnostic on a precision or topology failure.
 */
[[nodiscard]] RenderMesh
PackShell(const BodyData& data, double tolerance, const glm::dvec3& origin);

/**
 * @brief Recovers height editing only when every wall joins translated copies of a cap.
 * @param data Complete planar shell with measured volume.
 * @param faces Original support senses.
 * @param tolerance Spatial matching tolerance.
 */
void RecognizePrism(BodyData& data, std::span<const PlanarFace> faces, double tolerance);

/**
 * @brief Places a prepared section at its two levels and checks the completed shell.
 * @param data New candidate holding the shared section.
 * @param height Signed displacement in model units.
 * @return Success only for a closed shell with representable dimensions.
 */
[[nodiscard]] BodyStatus SweepSection(BodyData& data, double height);

}

}

#endif
