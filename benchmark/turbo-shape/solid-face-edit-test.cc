/**
 * @file solid-face-edit-test.cc
 * @brief Verifies support edits against signed volumes, incidence, trim holes and immutable
 * history.
 */

#include <solid/solid.h>
#include <solid/query/body-query.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <numbers>
#include <random>
#include <source_location>
#include <stdexcept>

namespace {
using namespace XOS::TS::Solid;
using Point  = glm::dvec3;
using Kernel = HeldKernel;
using Change = FaceEditHistory::Change;

/**
 * @brief Reports a failing source line in release builds.
 * @param ok Expected condition.
 * @param site Call location.
 */
void Require(bool ok, std::source_location site = std::source_location::current()) {
    if (!ok) {
        throw std::runtime_error("face edit invariant at line " + std::to_string(site.line()));
    }
}

/**
 * @brief Checks both directed incidence and material volume.
 * @param result Published operation.
 * @param expected Independently derived material volume.
 * @param faces Expected face count or zero for axial patches.
 */
void Verify(const std::optional<HeldBody>& result, double expected, std::size_t faces = 0) {
    Require(bool(result));
    const auto& body     = result->Native();
    const auto& boundary = body.Shell();
    Require(body.Check() && boundary.IsClosedManifold());
    Require(!faces || faces == boundary.faces_.size());
    Require(std::abs(body.Volume() - expected) < 2.e-10 * std::max(1., expected));
    for (std::size_t i = 0; i < boundary.uses_.size(); ++i) {
        const auto& a = boundary.uses_[i];
        const auto& b = boundary.uses_[a.twin_];
        Require(b.twin_ == i && a.edge_ == b.edge_ && b.vertex_ == boundary.uses_[a.next_].vertex_);
    }
}

/**
 * @brief Verifies bounded picking, failure isolation, replay and half-turn support inversion.
 */
void Transactions() {
    const auto block = Kernel::Hold(Box({4, 3, 2}));
    Require(bool(block));
    const Point      side{4, 1, 1}, top{2, 1, 2}, miss{200, 1, 2};
    const std::array picks{side, top, side};
    const BodyQuery  query(block->Native());
    const auto       ids = query.PickFaces(picks);
    Require(ids && ids->size() == 2 && ids->front() != ids->back());
    Require(bool(query.PickFaces(std::array{
        Point{4.01, 1, 1}
    })));
    Require(!query.PickFaces(std::array{
        Point{4.011, 1, 1}
    }));
    Require(!query.PickFaces(std::array{
        Point{4, 1, 2.1}
    }));
    Require(!query.PickFaces(std::array{side, miss}));
    FaceEditHistory h;
    auto            edited = Kernel::OffsetFaces(*block, picks, .25, &h);
    Verify(edited, 4.25 * 3 * 2.25, 6);
    Require(h.faces_.size() == 6);
    for (std::size_t i = 0; i < h.faces_.size(); ++i) {
        const bool moved = i == ids->front() || i == ids->back();
        Require(
            h.faces_[i].second == i &&
            h.faces_[i].first == (moved ? Change::MODIFIED : Change::KEPT));
    }
    const auto before   = h.faces_;
    const auto original = block->Native().Shell().vertices_;
    const auto bad      = std::numeric_limits<double>::quiet_NaN();
    for (auto d : {bad, 0., 1.e7, -8.}) {
        Require(!Kernel::OffsetFaces(*block, picks, d, &h));
        Require(!Kernel::Shell(*block, picks, d, &h));
    }
    Require(!Kernel::OffsetFaces(*block, std::array{side, miss}, .25, &h));
    Require(!Kernel::OffsetTool(*block, std::span<const Point>{}, .25, {}, &h));
    Require(!Kernel::OffsetTool(*block, std::nullopt, .25, .5, &h));
    Require(!Kernel::Shell(*block, picks, 2. * ZoneTolerance(), &h));
    Require(!Kernel::Shell(*block, picks, .00003, &h));
    const auto thin = Kernel::Shell(*block, picks, .00003001);
    Verify(thin, 24. - (4. - .00003001) * (3. - .00006002) * (2. - .00003001), 10);
    Require(!Kernel::Shell(*block, std::array{side}, 1.2, &h));
    Require(!Kernel::Draft(*block, picks, {}, Point(1, 0, 0), .2, &h));
    Require(!Kernel::TransformFace(*block, side, {}, {}, {}, .5, &h));
    Require(!Kernel::TransformFace(*block, {0, bad, 0}, {}, {}, {0, 1, 0}, .2, &h));
    Require(h.faces_ == before && original == block->Native().Shell().vertices_);
    const auto redo = Kernel::OffsetFaces(*block, picks, .25, &h);
    Require(
        redo && redo->Native().Shell().vertices_ == edited->Native().Shell().vertices_ &&
        h.faces_ == before);
    const auto same = Kernel::TransformFace(*block, side, {0, 1, 0}, {}, {1, 0, 0}, 0., &h);
    Require(same && &same->Native().Shell() == &block->Native().Shell());
    Require(std::ranges::all_of(h.faces_, [](auto item) { return item.first == Change::KEPT; }));
    Verify(
        Kernel::TransformFace(*block, side, {.5, 0, 0}, side, {0, -1, 0}, std::numbers::pi, &h),
        27.,
        6);
    Verify(
        Kernel::OffsetTool(*block, std::span<const Point>(picks), .25, {}, &h), 4.25 * 3 * 2.25, 6);
    Verify(Kernel::Shell(*block, std::array{top}, .25, &h), 24. - 3.5 * 2.5 * 1.75, 11);
    Require(h.faces_.size() == 11);
    for (auto kind : {Change::KEPT, Change::OFFSET, Change::RIM}) {
        Require(std::ranges::count_if(h.faces_, [&](auto item) {
                    return item.first == kind;
                }) == (kind == Change::RIM ? 1 : 5));
    }
    Require(h.faces_[2 * ids->back()] == std::pair{Change::RIM, std::uint32_t(ids->back())});
}

/**
 * @brief Checks holes, sheet-local edge lineage, reversal and analytic cap direction.
 */
void Sheets() {
    Region section;
    section.outer_ = {
        {0, 0},
        {8, 0},
        {8, 6},
        {0, 6}
    };
    section.holes_ = {
        {{2, 2}, {2, 4}, {4, 4}, {4, 2}}
    };
    const auto base = Kernel::Hold(Extrude(section, 3.));
    Require(bool(base));
    Require(!BodyQuery(base->Native())
                 .PickFaces(std::array{
                     Point{3, 3, 3}
    }));
    auto sheet = Kernel::CopyFaces(
        *base,
        std::array{
            Point{1, 1, 3}
    });
    Require(sheet && sheet->Rims().size() == 2);
    const auto reverse = Kernel::ReverseFaces(*sheet);
    Require(bool(reverse));
    FaceEditHistory h;
    for (bool symmetric : {false, true}) {
        for (bool flip : {false, true}) {
            for (double d : {-.5, .5}) {
                const auto result = Kernel::Thicken(flip ? *reverse : *sheet, d, symmetric, &h);
                Verify(result, 22., 10);
                const double low = symmetric ? 2.75 : 3. + std::min(0., flip ? -d : d);
                for (auto p : result->Native().Shell().vertices_) {
                    Require(p.z == low || p.z == low + .5);
                }
                Require(h.faces_.size() == 10);
                std::array<int, 8> uses{};
                for (auto [kind, id] : h.faces_) {
                    if (kind == Change::WALL) {
                        Require(id < uses.size() && ++uses[id] == 1);
                    } else {
                        Require(!id);
                    }
                }
                Require(std::ranges::all_of(uses, [](int n) { return n == 1; }));
            }
        }
    }
    const auto old      = h.faces_;
    const auto isolated = Kernel::CopyFaces(
        *base,
        std::array{
            Point{1, 1, 0},
            Point{1, 1, 3}
    });
    Require(isolated && !Kernel::Thicken(*isolated, .5, false, &h));
    Require(!Kernel::Thicken(*sheet, 0., true, &h) && h.faces_ == old);
    const auto tube = Kernel::Hold(Tube(3., 1., 5.));
    Require(bool(tube));
    const auto cap = Kernel::CopyFaces(
        *tube,
        std::array{
            Point{2., 0., 0.}
    });
    Require(bool(cap));
    const auto disk = Kernel::Thicken(*cap, .5);
    Verify(disk, 4. * std::numbers::pi);
    for (auto p : disk->Native().Shell().vertices_) {
        Require(p.z <= 0. && p.z >= -.5);
    }
    Verify(
        Kernel::OffsetFaces(
            *tube,
            std::array{
                Point{ 3, 0, 1},
                Point{-3, 0, 2}
    },
            .5,
            &h),
        (3.5 * 3.5 - 1.) * 5. * std::numbers::pi);
    Require(
        h.faces_.size() == 6 && h.faces_[2].first == Change::MODIFIED &&
        h.faces_[3].first == Change::MODIFIED);
}

/**
 * @brief Cross-checks random edits against independent section integrals.
 * @param count Number of distinct inputs.
 */
void Stress(std::size_t count) {
    std::mt19937_64                        rng(675421);
    std::uniform_real_distribution<double> dimension(4., 32.), distance(.01, .75);
    for (std::size_t i = 0; i < count; ++i) {
        const double x = dimension(rng), y = dimension(rng), z = dimension(rng);
        const double t = distance(rng), d = i % 16 < 8 ? t : -t;
        const auto   block = Kernel::Hold(Box({x, y, z}));
        Require(bool(block));
        const Point      right{x, .5 * y, .5 * z}, top{.5 * x, .5 * y, z};
        const std::array one{right};
        const std::array pair{right, top};
        const auto       angle = d * .1;
        switch (i % 8) {
        case 0: Verify(Kernel::OffsetFaces(*block, pair, d), (x + d) * y * (z + d), 6); break;
        case 1:
            Verify(
                Kernel::OffsetTool(*block, std::nullopt, d),
                (x + 2. * d) * (y + 2. * d) * (z + 2. * d),
                6);
            break;
        case 2:
            Verify(
                Kernel::Shell(*block, one, t),
                x * y * z - (x - t) * (y - 2. * t) * (z - 2. * t),
                11);
            break;
        case 3:
            Verify(
                Kernel::Shell(*block, pair, t), x * y * z - (x - t) * (y - 2. * t) * (z - t), 10);
            break;
        case 4:
            Verify(
                Kernel::Draft(*block, one, {}, {0, 0, 1}, angle),
                (x - .5 * z * std::tan(angle)) * y * z,
                6);
            break;
        case 5:
            Verify(
                Kernel::TransformFace(*block, right, {d, 0, 0}, {x, 0, 0}, {0, -1, 0}, angle),
                (x + d - .5 * z * std::tan(angle)) * y * z,
                6);
            break;
        default: {
            const auto sheet = Kernel::CopyFaces(*block, pair);
            Require(bool(sheet));
            const bool symmetric = i % 8 == 7;
            Verify(
                Kernel::Thicken(*sheet, d, symmetric), t * y * (x + z + (symmetric ? 0. : d)), 10);
            break;
        }
        }
        Require(std::abs(block->Native().Volume() - x * y * z) < 1.e-10 * x * y * z);
    }
}
}

/**
 * @brief Runs fast release checks or an explicitly requested stress batch.
 * @param argc Program and optional iteration count.
 * @param argv Argument vector.
 * @return Zero after all invariants pass.
 */
int main(int argc, char** argv) {
    const auto count = argc > 1 ? std::stoull(argv[1]) : 1024;
    Transactions();
    Sheets();
    Stress(count);
    std::cout << "Held face edits passed " << count << " random solids\n";
}
