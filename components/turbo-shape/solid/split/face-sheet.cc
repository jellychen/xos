/**
 * @file face-sheet.cc
 * @brief Builds a bounded cutting sheet from adjacent coplanar tool faces.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "split.h"

#include "contours.h"
#include "sheet.h"
#include "solid/query/body-query.h"

#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {

/**
 * @brief Cancels internal uses and keeps every remaining boundary, including holes.
 * @param sheet Tool snapshot.
 * @param face Mandatory oriented face.
 * @param faces Additional bounded tool faces.
 * @return Bounded planar region or no value if the selection does not form one sheet.
 */
std::optional<Region>
FaceSheet(const Body& sheet, std::size_t face, std::span<const std::size_t> faces) {
    if (!sheet || face >= sheet.Counts().faces_) {
        return {};
    }
    const BodyQuery query(sheet);
    const auto      frame = query.FacePlane(face);
    if (!frame) {
        return {};
    }

    /*
     * The base face participates even when the additional list is empty.
     * Indexing the mask by snapshot ids also suppresses duplicate requests.
     */
    const auto&                shell = sheet.Shell();
    std::vector<unsigned char> picked(shell.faces_.size());
    picked[face] = 1;
    for (auto id : faces) {
        if (id >= picked.size()) {
            return {};
        }
        picked[id] = 1;
    }

    const auto              normal = glm::cross(frame->du_, frame->dv_);
    std::vector<glm::uvec2> boundary;
    for (std::size_t i = 0; i < picked.size(); ++i) {
        if (!picked[i]) {
            continue;
        }
        const auto plane = query.FacePlane(i);
        if (!plane || glm::distance(glm::cross(plane->du_, plane->dv_), normal) > 1.e-12) {
            return {};
        }

        /*
         * Never replace a curved trim by a chord. Test the entire face
         * before removing its shared edges from the outer boundary.
         */
        for (const auto& use : sheet.FaceEdges(i)) {
            if (shell.geometry_ && shell.geometry_->curves_[use.edge_]) {
                return {};
            }
            const auto   point = shell.vertices_[use.vertex_];
            const double scale = glm::length(point) + glm::length(frame->origin_) + 1.;
            if (std::abs(glm::dot(point - frame->origin_, normal)) >
                64. * std::numeric_limits<double>::epsilon() * scale) {
                return {};
            }
            const auto pair = shell.edges_[use.edge_];
            const auto a    = shell.loops_[shell.uses_[pair.x].loop_].face_;
            const auto b    = shell.loops_[shell.uses_[pair.y].loop_].face_;
            if (!picked[a == i ? b : a]) {
                boundary.emplace_back(use.vertex_, shell.uses_[use.next_].vertex_);
            }
        }
    }

    /*
     * A zero joining direction forbids closing gaps by adding artificial
     * lines. Only one connected bounded region is supported here.
     */
    Detail::Contours        contours(shell.vertices_);
    std::vector<PlanarFace> regions;
    if (!contours.Trace(boundary, *frame, glm::dvec3(0.), regions) || regions.size() != 1) {
        return {};
    }
    return Detail::ProjectFace(shell.vertices_, regions.front(), *frame);
}

}

/**
 * @brief Separates a solid only where the selected finite faces cover the section.
 * @param body Target solid.
 * @param sheet Tool snapshot.
 * @param face Mandatory oriented face.
 * @param faces Additional bounded tool faces.
 * @return Two groups of closed parts or no value on incomplete coverage or invalid input.
 */
std::optional<BodyParts> SplitBodyByFaces(
    const Body&                  body,
    const Body&                  sheet,
    std::size_t                  face,
    std::span<const std::size_t> faces) {
    const auto region = FaceSheet(sheet, face, faces);
    return region ? SplitBodyBySheet(body, *region) : std::nullopt;
}

/**
 * @brief Retains the operand numbering for cuts by selected finite faces.
 * @param body Target solid.
 * @param sheet Tool snapshot.
 * @param face Required oriented face.
 * @param faces Additional coplanar faces.
 * @return Checked components with history or no value unless the sheet separates material.
 */
std::optional<BodyDivision> DivideBodyByFaces(
    const Body&                  body,
    const Body&                  sheet,
    std::size_t                  face,
    std::span<const std::size_t> faces) {
    const auto region = FaceSheet(sheet, face, faces);
    auto       result = region ? DivideBodyBySheet(body, *region) : std::nullopt;
    if (result && !result->Separated()) {
        return {};
    }
    return result;
}

}
