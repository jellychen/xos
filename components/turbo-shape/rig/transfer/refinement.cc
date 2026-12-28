/**
 * @file refinement.cc
 * @brief Carries rig channels through native Soup refinement and checked triangulation.
 */

#include "rig/state.h"

#include "soup/tess/triangulator.h"
#ifdef TS_HAS_SUBDIVISION
#include "soup/subdivision/subdivision.h"
#endif

#include <algorithm>
#include <array>

namespace XOS::TS::Rig {

#ifdef TS_HAS_SUBDIVISION
namespace {

/**
 * @brief Builds sparse two-stage stencils using the actual native child vertex IDs.
 * @param parent Input control cage.
 * @param child One Catmull-Clark level of the input.
 * @param centers Original points followed by parent face averages.
 * @param refinement Output rows referencing original points and face averages.
 * @return False if the child layout differs from the expected closed subdivision.
 */
bool Stencils(const Soup& parent, const Soup& child, VertexMap& centers, VertexMap& refinement) {
    const uint32_t count   = parent.Vertices().Count();
    const auto     sizes   = parent.FacesVerticesCount().View();
    const auto     starts  = parent.FacesVerticesStart().View();
    const auto     corners = parent.FacesIndices().View(), quads = child.FacesIndices().View();
    const auto     edgeBase = count + sizes.size();
    if (child.Vertices().Count() < edgeBase || !centers.Identity()) {
        return false;
    }

    /*
     * Each corner yields an original vertex, its outgoing edge and the face point.
     * Quads rotate corner slots. Reading those slots avoids an edge hash or any
     * assumption about the order in which shared edges were first encountered.
     */
    std::vector<std::vector<Source>> rows(child.Vertices().Count());
    size_t                           cursor = 0;
    std::vector<Source>              center;
    for (uint32_t face = 0; face < sizes.size(); ++face) {
        const auto size = sizes[face];
        const auto ring = corners.subspan(starts.empty() ? cursor : starts[face], size);
        center.clear();
        for (uint32_t i = 0; i < size; ++i) {
            const auto     v = ring[i], neighbor = ring[(i + 1) % size];
            const size_t   offset = 4 * (cursor + i);
            const uint32_t slot   = size == 4 ? i : 0;
            if (offset + 4 > quads.size() || quads[offset + slot] != v ||
                quads[offset + ((slot + 2) & 3)] != count + face) {
                return false;
            }
            const auto edge = quads[offset + ((slot + 1) & 3)];
            if (edge < edgeBase || edge >= rows.size()) {
                return false;
            }
            center.push_back({v, 1.0 / size});
            rows[v].push_back({neighbor, 0});
            rows[v].push_back({count + face, 0});
            rows[edge].push_back({v, 0.25});
            rows[edge].push_back({count + face, 0.25});
        }
        if (!centers.Blend(center)) {
            return false;
        }
        cursor += size;
    }

    /*
     * The two-stage form uses linear storage even for a large cap. Expanding
     * its face average once per incident edge would use quadratic storage.
     */
    for (uint32_t v = 0; v < rows.size(); ++v) {
        auto& row = rows[v];
        if (v < count) {
            const double degree = row.size() / 2;
            if (degree < 2) {
                return false;
            }
            for (auto& term : row) {
                term.factor_ = 1 / (degree * degree);
            }
            row.push_back({v, (degree - 2) / degree});
        } else if (v < edgeBase) {
            row.push_back({v, 1});
        } else if (row.size() != 4) {
            return false;
        }
        if (!refinement.Blend(row)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Preserves a vertex color channel with the same two stages as positions.
 * @param source Input colors in logical order.
 * @param map Complete set of validated stencils.
 * @param target Preallocated destination.
 */
void Colors(std::span<const glm::vec3> source, const VertexMap& map, std::span<glm::vec3> target) {
    for (uint32_t i = 0; i < target.size(); ++i) {
        glm::dvec3 sum(0);
        for (const auto& term : map.Row(i)) {
            sum += glm::dvec3(source[term.vertex_]) * term.factor_;
        }
        target[i] = glm::vec3(sum);
    }
}

}
#endif

/**
 * @brief Refines one Catmull-Clark level with matching sparse weight stencils.
 * @return Unavailable when the optional subdivision module is disabled.
 */
Result Session::Subdivide() {
#ifndef TS_HAS_SUBDIVISION
    return {Status::UNAVAILABLE};
#else
    if (const auto ready = CheckIdle(); !ready) {
        return ready;
    }
    const auto& rest  = *current_->rest_;
    auto        input = rest.Duplicate();
    auto        child = std::make_shared<Soup>();
    if (!SoupSubdivision::Perform(input.get(), child.get()) || !Detail::Safe(*child)) {
        return {Status::UNSAFE_MESH};
    }
    VertexMap centers(rest), refinement(*child);
    if (!Stencils(rest, *child, centers, refinement)) {
        return {Status::MAPPING_REQUIRED};
    }
    const size_t  temporary = rest.Vertices().Count() + rest.FacesVerticesCount().Count();
    const size_t  count     = child->Vertices().Count();
    Detail::State controls  = *current_;
    if (const auto result = Detail::Transfer(*current_, centers, temporary, controls); !result) {
        return result;
    }
    auto next = std::make_shared<Detail::State>(controls);
    if (const auto result = Detail::Transfer(controls, refinement, count, *next); !result) {
        return result;
    }
    if (!rest.VerticesColor().Empty()) {
        std::vector<glm::vec3> colors(temporary);
        Colors(rest.VerticesColor().View(), centers, colors);
        child->VerticesColor().Resize(count);
        Colors(colors, refinement, child->VerticesColor().View());
    }
    if (!rest.FacesNormal().Empty()) {
        child->CalcFacesNormal();
    }
    if (!rest.VerticesNormal().Empty()) {
        child->CalcVerticesNormal();
    }
    next->rest_ = child;
    return Publish(next);
#endif
}

/**
 * @brief Tessellates rest polygons with indexed vertices and UV seams intact.
 * @return Failure when checked triangulation or pose validation fails.
 */
Result Session::Triangulate() {
    if (const auto ready = CheckIdle(); !ready) {
        return ready;
    }
    const auto& rest = *current_->rest_;
    if (rest.IsAllFacesTriangle()) {
        return {};
    }
    SoupTrianglesIndicesContainer output;
    if (!SoupTriangulator::PerformReadOnly(&rest, &output, true, TriangulationMode::CHECKED)) {
        return {Status::UNSAFE_MESH};
    }
    auto       child = rest.Duplicate();
    const auto count = output.Indices().Count();
    child->FacesIndices().Resize(count);
    std::copy_n(output.Indices().Data(), count, child->FacesIndices().Data());
    child->FacesVerticesStart().Clear();
    child->FacesVerticesCount().Resize(count / 3);
    std::ranges::fill(child->FacesVerticesCount().View(), 3u);
    if (!rest.FacesVerticesUv().Empty()) {
        /*
         * Source polygons may assign different UVs to the same logical vertex.
         * Resolve the original corner within each polygon independently.
         */
        child->FacesVerticesUv().Resize(count);
        const auto            sizes  = rest.FacesVerticesCount().View();
        const auto            starts = rest.FacesVerticesStart().View();
        std::vector<uint32_t> corner(rest.Vertices().Count());
        size_t                cursor = 0;
        for (size_t f = 0; f < sizes.size(); ++f) {
            const auto begin = starts.empty() ? cursor : starts[f];
            for (size_t j = begin; j < begin + sizes[f]; ++j) {
                corner[rest.FacesIndices().Data()[j]] = j;
            }
            const auto first = output.FaceIndicesStart().Data()[f];
            const auto end   = first + output.FaceIndicesCount().Data()[f];
            for (size_t j = first; j < end; ++j) {
                const auto from                    = corner[output.Indices().Data()[j]];
                child->FacesVerticesUv().Data()[j] = rest.FacesVerticesUv().Data()[from];
            }
            cursor += sizes[f];
        }
    }
    Detail::RefreshNormals(*child);
    if (!Detail::Safe(*child)) {
        return {Status::UNSAFE_MESH};
    }
    auto next   = std::make_shared<Detail::State>(*current_);
    next->rest_ = child;
    return Publish(next);
}

}
