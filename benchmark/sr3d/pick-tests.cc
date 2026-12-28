/**
 * @file pick-tests.cc
 * @brief Regression tests for edit clicks, box samples and deterministic parallel reduction.
 */
#include "app/sr3d/model/pick-view.h"
#include "common/threading/parallel.h"
#include <algorithm>
#include <chrono>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <iostream>
#include <stdexcept>

using namespace XOS::Sr3d::Detail;

static_assert(kMaxPreviewLevel == 5);
static_assert(FitsSubdivision(24, 5) && FitsSubdivision(1500000, 1));
static_assert(!FitsSubdivision(1500001, 1) && !FitsSubdivision(400000, 2));
static_assert(FitsSubdivision(24, 6) && !FitsSubdivision(24, 7));

namespace {
constexpr glm::mat4 kIdentity(1);
constexpr glm::vec2 kSize(400, 400);
constexpr glm::vec4 kAll(0, 0, 400, 400);

void Check(bool ok, const char* reason) {
    if (!ok) {
        throw std::runtime_error(reason);
    }
}

/** @brief The smaller rear polygon projects entirely inside the front one. */
void Quad(Cage& cage, float r, float depth) {
    const auto first = static_cast<std::uint32_t>(cage.points_.size());
    cage.points_.insert(
        cage.points_.end(),
        {
            {-r, -r, depth},
            { r, -r, depth},
            { r,  r, depth},
            {-r,  r, depth}
    });
    for (unsigned j = 0; j < 4; ++j) {
        cage.corners_.push_back(first + j);
    }
    cage.offsets_.push_back(cage.corners_.size());
}

void CheckLayers() {
    auto cage = std::make_shared<Cage>();
    Quad(*cage, .3f, .4f);
    Quad(*cage, .7f, -.2f);
    auto       mesh = std::make_shared<PickMesh>(cage);
    PickView   solid(mesh, kIdentity, kIdentity, kSize, false);
    PickView   xray(mesh, kIdentity, kIdentity, kSize, true);
    const auto reverse = glm::scale(kIdentity, glm::vec3(1, 1, -1));
    PickView   back(mesh, kIdentity, reverse, kSize, false);
    Check(back.Select(0, {}, kAll).size() == 8, "Stale front visibility");
    for (std::size_t id = 0; id < cage->points_.size(); ++id) {
        const auto& point = cage->points_[id];
        Check(solid.Visible(point) == (id >= 4), "Wrong pick depth");
        Check(xray.Visible(point) && back.Visible(point), "Missing through or rear pick");
    }
    Check(solid.Select(0, {140, 260}).empty(), "Hidden vertex clicked");
    Check(xray.Select(0, {140, 260}) == PartIds{0}, "Through vertex missed");
    Check(solid.Select(1, {200, 260}).empty(), "Hidden edge clicked");
    Check(xray.Select(1, {200, 260}) == PartIds{EdgeId(0, 1)}, "Through edge missed");
    Check(solid.Select(2, {190, 204}) == PartIds{1}, "Triangle to quad mapping");
    Check(solid.Select(0, {}, kAll) == PartIds({4, 5, 6, 7}), "Vertex occlusion");
    Check(solid.Select(1, {}, kAll).size() == 4, "Edge occlusion");
    Check(solid.Select(2, {}, kAll) == PartIds{1}, "Face occlusion");
    Check(xray.Select(0, {}, kAll).size() == 8, "Through vertices");
    Check(xray.Select(1, {}, kAll).size() == 8, "Through edges");
    Check(xray.Select(2, {}, kAll) == PartIds({0, 1}), "Through faces");
    const glm::vec4 corner(57, 57, 64, 64), midpoint(198, 58, 202, 62), center(198, 198, 202, 202);
    Check(solid.Select(2, {}, corner) == PartIds{1}, "Face corner");
    Check(solid.Select(2, {}, midpoint) == PartIds{1}, "Face boundary midpoint");
    Check(solid.Select(2, {}, center) == PartIds{1}, "Face center");
    Check(solid.Select(1, {}, corner).empty(), "Edge must use midpoint");
    Check(solid.Select(1, {}, midpoint) == PartIds{EdgeId(6, 7)}, "Edge midpoint");
    Check(mesh->Surface() == mesh->Surface(), "BVH should survive view changes");

    auto blocker = std::make_shared<Cage>();
    Quad(*blocker, .85f, -.6f);
    auto external = std::make_shared<PickMesh>(blocker);
    solid.Block(external, kIdentity);
    xray.Block(external, kIdentity);
    for (const auto& point : cage->points_) {
        Check(!solid.Visible(point) && xray.Visible(point), "Incorrect blocked pick");
    }
    for (int d = 0; d < 3; ++d) {
        Check(solid.Select(d, {}, kAll).empty(), "Other mesh failed to block");
        Check(!xray.Select(d, {}, kAll).empty(), "X-ray blocked by other mesh");
    }
    Check(solid.Select(2, {200, 200}).empty(), "Other mesh failed to block face click");
    Check(xray.Select(2, {200, 200}) == PartIds{1}, "Through face click");
}

void CheckFaceDots() {
    auto cage = std::make_shared<Cage>();
    Quad(*cage, .2f, .4f);
    for (auto& p : cage->points_) {
        p.x += .3f;
    }
    Quad(*cage, .7f, -.2f);
    auto     mesh = std::make_shared<PickMesh>(cage);
    PickView view(mesh, kIdentity, kIdentity, kSize, false);
    PickView through(mesh, kIdentity, kIdentity, kSize, true);
    Check(view.Select(2, {260, 200}) == PartIds{1}, "Solid selected rear face dot");
    Check(through.Select(2, {260, 200}) == PartIds{0}, "Rear face dot unreachable");
    Check(through.Select(2, {310, 180}) == PartIds{1}, "Missed face between dots");
}

void CheckLens() {
    auto cage = std::make_shared<Cage>();
    Quad(*cage, 1, -4);
    Quad(*cage, 1, -2);
    Quad(*cage, .1f, -.4f);
    const auto lens  = glm::frustumRH_NO(-.8f, 1.2f, -1.f, 1.f, 1.f, 16.f);
    const auto world = glm::scale(kIdentity, glm::vec3(1.2f, .75f, 1));
    auto       mesh  = std::make_shared<PickMesh>(cage);
    PickView   view(mesh, world, lens, kSize, false);
    Check(view.Select(0, {40, 275}) == PartIds{4}, "Offset perspective vertex");
    Check(view.Select(2, {160, 201}) == PartIds{1}, "Near plane clipping");
    Check(view.Select(2, {}, kAll) == PartIds{1}, "Perspective occlusion");
    PickView through(mesh, world, lens, kSize, true);
    Check(through.Select(2, {}, kAll) == PartIds({0, 1}), "X-ray leaked through near plane");

    // At t=1/2 on a receding edge, the screen midpoint differs from its true midpoint.
    auto slope     = std::make_shared<Cage>();
    slope->points_ = {
        {-1, 0, -2},
        { 2, 0, -4},
        { 0, 1, -3}
    };
    slope->offsets_.push_back(3);
    slope->corners_ = {0, 1, 2};
    PickView tilted(std::make_shared<PickMesh>(slope), kIdentity, lens, kSize, false);
    Check(tilted.Select(0, {}, kAll) == PartIds({0, 1, 2}), "Lost sloping vertices");
    Check(tilted.Select(1, {160, 200}) == PartIds{EdgeId(0, 1)}, "Tilted edge click");
    Check(
        tilted.Select(1, {}, glm::vec4(192, 199, 195, 201)) == PartIds{EdgeId(0, 1)},
        "Model midpoint");
    Check(
        tilted.Select(1, {}, glm::vec4(159, 199, 161, 201)).empty(),
        "Screen midpoint is not a model midpoint");
}

void CheckSharedBoundary() {
    auto cage = std::make_shared<Cage>();
    Quad(*cage, .7f, -.2f);
    // Only the front edge of the sloping second quad is visible.
    cage->points_.insert(
        cage->points_.end(),
        {
            { .4f, .4f, .5f},
            {-.4f, .4f, .5f}
    });
    cage->corners_.insert(cage->corners_.end(), {2, 3, 5, 4});
    cage->offsets_.push_back(cage->corners_.size());
    auto     mesh = std::make_shared<PickMesh>(cage);
    PickView view(mesh, kIdentity, kIdentity, kSize, false);
    Check(view.Select(2, {}, kAll) == PartIds{0}, "Shared silhouette selected a hidden face");
    Check(view.Select(2, {}, glm::vec4(55, 55, 68, 66)) == PartIds{0}, "Visible corner lost");
    const auto edges = ConvertSelection(*cage, 2, 1, {0, 1});
    Check(edges.size() == 7, "Shared boundary counted twice");
    Check(ConvertSelection(*cage, 1, 2, edges) == PartIds({0, 1}), "Edge-face round trip");
    Check(ConvertSelection(*cage, 2, 0, {0}) == PartIds({0, 1, 2, 3}), "Face vertices");
    Check(ConvertSelection(*cage, 0, 1, {2, 3}) == PartIds{EdgeId(2, 3)}, "Endpoint selection");
    Check(ConvertSelection(*cage, 0, 2, {0, 1, 2}).empty(), "Partial polygon promoted");
}

void CheckSeams() {
    auto cage     = std::make_shared<Cage>();
    cage->points_ = {
        {-.5f, -.5f, 0},
        { .5f, -.5f, 0},
        { .5f,  .5f, 0},
        {-.5f,  .5f, 0}
    };
    cage->corners_ = {0, 0, 1, 0, 1, 2, 0, 2, 3};
    cage->offsets_ = {0, 3, 6, 9};
    PickView view(std::make_shared<PickMesh>(cage), kIdentity, kIdentity, kSize, false);
    Check(view.Select(2, {130, 150}) == PartIds{2}, "Collapsed seam corrupted triangle ids");
}

/** @brief Verify duplicate-free, deterministic results across chunk boundaries and both layers. */
void CheckGrid() {
    constexpr unsigned n    = 128;
    auto               cage = std::make_shared<Cage>();
    for (float z : {-.25f, .25f}) {
        const auto base = static_cast<unsigned>(cage->points_.size());
        for (unsigned y = 0; y <= n; ++y) {
            for (unsigned x = 0; x <= n; ++x) {
                cage->points_.emplace_back(1.8f * x / n - .9f, 1.8f * y / n - .9f, z);
                if (x && y) {
                    const unsigned i = base + y * (n + 1) + x;
                    cage->corners_.insert(cage->corners_.end(), {i - n - 2, i - n - 1, i, i - 1});
                    cage->offsets_.push_back(cage->corners_.size());
                }
            }
        }
    }
    auto           mesh = std::make_shared<PickMesh>(cage);
    PickView       view(mesh, kIdentity, kIdentity, kSize, false);
    PickView       through(mesh, kIdentity, kIdentity, kSize, true);
    const unsigned counts[] = {(n + 1) * (n + 1), 2 * n * (n + 1), n * n};
    for (int d = 0; d < 3; ++d) {
        const auto first = view.Select(d, {}, kAll);
        Check(first.size() == counts[d], "Hidden grid leaked");
        if (d == 0) {
            for (unsigned i = 0; i < counts[0]; ++i) {
                Check(first[i] == i, "Parallel occlusion changed vertex order");
            }
        }
        Check(through.Select(d, {}, kAll).size() == counts[d] * 2, "Through grid incomplete");
        Check(
            std::is_sorted(first.begin(), first.end()) &&
                std::adjacent_find(first.begin(), first.end()) == first.end(),
            "Unsorted or duplicate picks");
        const auto start = std::chrono::steady_clock::now();
        for (int repeat = 0; repeat < 5; ++repeat) {
            Check(view.Select(d, {}, kAll) == first, "Nondeterministic result");
        }
        const auto elapsed =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start);
        std::cout << "Edit pick grid " << d << " (" << counts[d] * 2 << " candidates) "
                  << elapsed.count() / 5 << " ms per warm box" << std::endl;
    }
}
}

void CheckEditPicking() {
    std::cout << "Edit picking backend "
              << (XOS::Common::Threading::HasOneTbb() ? "oneTBB" : "serial") << std::endl;
    CheckLayers();
    CheckFaceDots();
    CheckLens();
    CheckSeams();
    CheckSharedBoundary();
    CheckGrid();
    std::cout << "Edit picking checks passed" << std::endl;
}
