/**
 * @file subdivision-uv-test.cc
 * @brief Verifies optional packed and face-varying charts across Soup and reusable topology plans.
 */

#include <soup/renderable-processor/subdivision-arena.h>
#include <soup/soup.h>
#include <soup/subdivision/subdivision.h>
#include <soup/subdivision/subdivision-simple-coplanar.h>
#include <subdivision/subdivision-consecutiveness.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <limits>
#include <memory>
#include <stdexcept>
#include <vector>

namespace {

using namespace XOS::TS;
using namespace XOS::TS::Parallel;

/**
 * @brief Makes every assertion effective in release builds.
 * @param condition Required property.
 * @param message Failure description.
 * @throws std::runtime_error When an invariant failed.
 */
void Check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Separates the three original charts by distinct whole-tile offsets.
 * @param face Source face index.
 * @return Translation outside the unit square to catch unwanted clamping and wrapping.
 */
glm::vec2 Tile(size_t face) {
    return {16.f * face, -8.f * face};
}

/**
 * @brief Constructs a quad adjacent to a triangle and a pentagon, all using independent UVs.
 * @param padded Leave unused entries between consecutive polygon loops.
 * @param domains Low bit selects vertex UVs, second bit selects corner UVs.
 * @return Oriented planar sheet with optional texture domains.
 */
Soup Sheet(bool padded, unsigned domains) {
    constexpr std::array<uint32_t, 12> kCorners{0, 1, 2, 3, 1, 4, 2, 3, 2, 5, 6, 7};
    constexpr std::array<uint32_t, 3>  kDegrees{4, 3, 5};
    const glm::vec3                    points[] = {
        {    0,     0, 0},
        {    1,     0, 0},
        {    1,     1, 0},
        {    0,     1, 0},
        {    2, .375f, 0},
        {1.25f, 1.75f, 0},
        {  .5f, 2.25f, 0},
        {-.25f,  1.5f, 0}
    };
    const size_t slots = padded ? 15 : 12;
    Soup result(8, 0, 0, domains & 1 ? 8 : 0, 0, slots, padded ? 3 : 0, 3, domains & 2 ? slots : 0);
    for (size_t i = 0; i < 8; ++i) {
        result.Vertices()[i] = points[i];
        if (domains & 1) {
            result.VerticesUv()[i] = glm::vec2(points[i]);
        }
    }
    size_t index = 0;
    for (size_t face = 0; face < 3; ++face) {
        result.FacesVerticesCount()[face] = kDegrees[face];
        const size_t gap                  = padded ? face + 1 : 0;
        if (padded) {
            result.FacesVerticesStart()[face]      = index + gap;
            result.FacesIndices()[index + gap - 1] = UINT32_MAX;
        }
        for (size_t i = 0; i < kDegrees[face]; ++i, ++index) {
            const auto vertex                  = kCorners[index];
            result.FacesIndices()[index + gap] = vertex;
            if (domains & 2) {
                result.FacesVerticesUv()[index + gap] = glm::vec2(points[vertex]) + Tile(face);
            }
        }
    }
    Check(result.IsManifoldSurface(), "Invalid control sheet");
    return result;
}

/**
 * @brief Compares every output corner against the vertex-domain field and its parent chart.
 * @param soup Output of either refinement scheme.
 * @param reference Unshifted vertex field, also available when testing corner-only input.
 * @param domains Requested UV domain mask.
 * @param level Applied levels.
 * @param linear Whether the output geometry itself must reproduce the affine UVs.
 */
void Verify(
    const Soup&                soup,
    std::span<const glm::vec2> reference,
    unsigned                   domains,
    int                        level,
    bool                       linear) {
    const auto   vertices = soup.VerticesUv().View();
    const auto   corners  = soup.FacesVerticesUv().View();
    const size_t stride   = size_t(1) << (2 * (level - 1));
    Check(
        soup.FacesCount() == 12 * stride && soup.FacesIndices().Count() == 48 * stride &&
            reference.size() == soup.VerticesCount(),
        "Wrong child shape");
    Check(
        vertices.size() == (domains & 1 ? soup.VerticesCount() : 0) &&
            corners.size() == (domains & 2 ? 48 * stride : 0),
        "Invented or missing UV domain");
    for (size_t vertex = 0; vertex < reference.size(); ++vertex) {
        if (domains & 1) {
            Check(vertices[vertex] == reference[vertex], "Vertex domain mismatch");
        }
        if (linear) {
            Check(
                glm::distance(reference[vertex], glm::vec2(soup.Vertices()[vertex])) < 2e-6f,
                "Linear subdivision disagrees with its affine chart");
        }
    }
    for (size_t i = 0; i < corners.size(); ++i) {
        const auto face   = i / (4 * stride);
        const auto tile   = Tile(face < 4 ? 0 : face < 7 ? 1 : 2);
        const auto vertex = soup.FacesIndices()[i];
        Check(
            vertex < reference.size() &&
                glm::distance(corners[i], reference[vertex] + tile) < 6e-6f,
            "Wrong chart, seam or corner rotation");
    }
    if (level == 1) {
        const glm::vec2 triangle(4.f / 3.f, 1.375f / 3.f);
        Check(
            reference[8] == glm::vec2(.5f) && glm::distance(reference[9], triangle) < 1e-6f &&
                glm::distance(reference[10], glm::vec2(.5f, 1.5f)) < 1e-6f,
            "Face barycenters");
    }
}

/**
 * @brief Checks aliases, packed and padded UVs, overrides and absent data on both Soup paths.
 */
void CheckSoup() {
    for (bool linear : {false, true}) {
        const auto run = [linear](Soup& input, Soup& output, int level) {
            return linear ? SoupSubdivisionSimpleCoplanar::Perform(&input, &output, level)
                          : SoupSubdivision::Perform(&input, &output, level);
        };
        for (int level : {1, 2, 3}) {
            auto both = Sheet(false, 3);
            Soup reference;
            Check(run(both, reference, level), "Reference sheet failed");
            for (unsigned domains = 0; domains < 4; ++domains) {
                for (bool padded : {false, true}) {
                    auto model = Sheet(padded, domains);
                    Check(run(model, model, level), "In-place subdivision rejected");
                    Verify(model, reference.VerticesUv().View(), domains, level, linear);
                }
            }

            auto                source = Sheet(true, 0);
            Soup                overridden;
            const SubdivisionUV controls{both.VerticesUv().View(), both.FacesVerticesUv().View()};
            Check(
                linear
                    ? SoupSubdivisionSimpleCoplanar::Perform(&source, &overridden, level, controls)
                    : SoupSubdivision::Perform(&source, &overridden, level, controls),
                "Missing override");
            Verify(overridden, reference.VerticesUv().View(), 3, level, linear);
            const auto* old             = overridden.FacesVerticesUv().Data();
            both.FacesVerticesUv()[2].x = std::numeric_limits<float>::quiet_NaN();
            Check(
                !run(both, overridden, level) && overridden.FacesVerticesUv().Data() == old,
                "Nonfinite UV overwrote prior result");
            both.FacesVerticesUv().Resize(11);
            Check(
                !run(both, overridden, level) && overridden.FacesVerticesUv().Data() == old,
                "Incomplete UV overwrote prior result");
        }
    }
}

/**
 * @brief Checks cached render indices against chart seams, failed replacements and empty UVs.
 */
void CheckArena() {
    const auto           source = std::make_shared<Soup>(Sheet(true, 3));
    SoupSubdivisionArena arena;
    Check(arena.SetSoup(source) && arena.Subdivide(2) && arena.Tess(), "Rendering subdivision");
    const auto indices  = arena.TriangleIndices();
    const auto corners  = arena.TriangleUV();
    const auto vertices = arena.Output().VerticesUv().View();
    Check(
        indices.size() == arena.Output().FacesCount() * 6 && indices.size() == corners.size(),
        "Incomplete triangle charts");
    for (size_t i = 0; i < indices.size(); ++i) {
        const auto parent = i / (6 * 4);
        const auto tile   = Tile(parent < 4 ? 0 : parent < 7 ? 1 : 2);
        Check(
            indices[i] < vertices.size() &&
                glm::distance(corners[i], vertices[indices[i]] + tile) < 1e-5f,
            "Render corner crossed a seam");
    }

    /*
     * Bad input must preserve both buffers. A successful change invalidates both
     * until the next tessellation and clears any now-absent chart.
     */
    Check(
        !arena.Subdivide(2, {.corners_ = corners.first(1)}) && arena.Tess() &&
            arena.TriangleIndices().data() == indices.data() &&
            arena.TriangleUV().data() == corners.data(),
        "Lost cached render buffers");
    Check(
        arena.Subdivide(2, {.vertices_ = source->VerticesUv().View()}) &&
            arena.TriangleIndices().empty() && arena.TriangleUV().empty() && arena.Tess(),
        "Vertex chart override");
    const auto ids = arena.TriangleIndices();
    const auto uv  = arena.TriangleUV();
    Check(ids.size() == uv.size() && !ids.empty(), "Vertex chart size");
    for (size_t i = 0; i < ids.size(); ++i) {
        Check(uv[i] == arena.Output().VerticesUv()[ids[i]], "Wrong vertex UV");
    }
    Check(
        arena.Subdivide(1, {}) && arena.TriangleIndices().empty() && arena.Tess() &&
            !arena.TriangleIndices().empty() && arena.TriangleUV().empty(),
        "Stale render UV");
    arena.Reset();
    Check(
        !arena.Tess() && arena.TriangleIndices().empty() && arena.TriangleUV().empty(),
        "Reset retained render data");
}

/**
 * @brief Checks parallel and serial child order, COW-free UV replacement and failed plan builds.
 */
void CheckPlan() {
    auto              soup   = Sheet(false, 3);
    auto              padded = Sheet(true, 3);
    const auto        uv = SubdivisionUV{soup.VerticesUv().View(), soup.FacesVerticesUv().View()};
    Subdivision::Desc desc;
    desc.nverts_          = 8;
    desc.nfaces_          = 3;
    desc.verts_           = &soup.Vertices()[0].x;
    desc.vertes_pre_face_ = soup.FacesVerticesCount().Data();
    desc.vert_indices_    = soup.FacesIndices().Data();
    desc.uv_              = uv;
    Subdivision                one;
    SubdivisionConsecutiveness plan;
    Check(!plan.SetUV(uv), "Accepted UV before topology");
    for (int level : {1, 2, 3, 7}) {
        Check(one.CheckAndExec(desc, level) && plan.BuildTopo(&padded, level), "UV plan failed");
        const auto expected = one.uv_.View();
        const auto actual   = plan.uv_.View();
        const auto equal    = [](auto a, auto b) {
            return std::equal(a.begin(), a.end(), b.begin(), b.end());
        };
        Check(
            actual.vertices_.size() == one.nverts_ && actual.corners_.size() == 4 * one.nfaces_ &&
                equal(actual.vertices_, expected.vertices_) &&
                equal(actual.corners_, expected.corners_),
            "Threading or padding changed UVs");
        Check(plan.Exec(desc.verts_, 8), "Position evaluation failed");
        const auto* positions = plan.verts_.Data();
        const auto* indices   = plan.vert_indices_.Data();
        for (size_t i = 0; i < 4 * plan.nfaces_; ++i) {
            const auto parent = i / (size_t(1) << (2 * level));
            const auto vertex = indices[i];
            const auto tile   = Tile(parent < 4 ? 0 : parent < 7 ? 1 : 2);
            Check(
                vertex < actual.vertices_.size() &&
                    glm::distance(actual.corners_[i], actual.vertices_[vertex] + tile) < 1e-5f,
                "Cached plan seam or winding");
        }

        /*
         * A position-only change retains the texture pages. A UV-only change must
         * leave the installed connectivity and evaluated positions untouched.
         */
        const float old      = soup.Vertices()[0].z;
        soup.Vertices()[0].z = .25f;
        Check(
            plan.Exec(desc.verts_, 8) && plan.uv_.corners_.Data() == actual.corners_.data(),
            "Position edit rebuilt charts");
        soup.Vertices()[0].z = old;
        const SubdivisionUV bad{uv.vertices_.subspan(1), uv.corners_};
        Check(
            !plan.SetUV(bad) &&
                !plan.BuildTopo({8, 3, desc.vertes_pre_face_, desc.vert_indices_, bad}, 2) &&
                plan.uv_.corners_.Data() == actual.corners_.data() && plan.Level() == level,
            "Bad UV replaced the installed plan");
        Check(
            plan.SetUV({{}, uv.corners_}) && plan.uv_.vertices_.Empty() &&
                equal(plan.uv_.View().corners_, expected.corners_) &&
                plan.verts_.Data() == positions && plan.vert_indices_.Data() == indices,
            "Corner-only update changed topology");
        Check(
            plan.SetUV({}) && plan.uv_.View().Empty() && plan.SetUV(uv, false) &&
                equal(plan.uv_.View().vertices_, expected.vertices_),
            "Clearing or restoring UV");
        desc.uv_ = bad;
        Check(
            !one.CheckAndExec(desc, level) && one.uv_.corners_.Data() == expected.corners_.data(),
            "Bad UV replaced a valid result");
        desc.uv_ = uv;
    }
    desc.uv_ = {};
    Check(one.CheckAndExec(desc) && one.uv_.View().Empty(), "Stale one-shot data");
    plan.Reset();
    Check(plan.uv_.View().Empty(), "Reset retained charts");
}

}

/**
 * @brief Runs the complete optional-UV matrix.
 * @return Nonzero on the first failed release assertion.
 */
int main() {
    try {
        CheckSoup();
        CheckArena();
        CheckPlan();
        std::puts("soup_uv_combinations=48 cached_levels=4");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
