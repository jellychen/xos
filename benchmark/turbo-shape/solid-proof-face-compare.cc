/**
 * @file solid-proof-face-compare.cc
 * @brief Checks immutable held-body proofs and prints the complete native face answers.
 */

#include "solid/held/held-kernel.h"
#include "solid/held/proof-definition.h"
#include "solid/historical/body-history.h"
#include "solid/runtime/runtime.h"

#include <array>
#include <bit>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <glm/geometric.hpp>

namespace {
using namespace XOS::TS::Solid;
using Point = glm::dvec3;

constexpr std::array<Point, 8> kCorners{
    {{0., 0., 0.},
     {3., 0., 0.},
     {3., 3., 0.},
     {0., 3., 0.},
     {0., 0., 3.},
     {3., 0., 3.},
     {3., 3., 3.},
     {0., 3., 3.}}
};
constexpr unsigned kRings[6][4] = {
    {0, 3, 2, 1},
    {4, 5, 6, 7},
    {0, 4, 7, 3},
    {1, 2, 6, 5},
    {0, 1, 5, 4},
    {3, 7, 6, 2}
};

/**
 * @brief Keeps checks active in all build modes.
 * @param ok Required invariant.
 * @param message Failure description.
 */
void Require(bool ok, const char* message) {
    if (!ok) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Creates a bicubic side or its independently perturbed reference surface.
 * @param face Native box face index.
 * @param mode Type of discrepancy.
 * @param amplitude Size of the perturbation.
 * @param distance Signed offset.
 * @param base Whether to generate the source rather than the sheet.
 * @return Checked tensor.
 */
Surface Patch(unsigned face, unsigned mode, double amplitude, double distance, bool base) {
    const auto&                  ring   = kRings[face];
    const Point                  corner = kCorners[ring[0]];
    const Point                  u      = (kCorners[ring[1]] - corner) / 3.;
    const Point                  v      = (kCorners[ring[3]] - corner) / 3.;
    const auto                   normal = glm::cross(u, v);
    const bool                   split  = (mode == 6 && !base) || (mode == 7 && base);
    const auto                   count  = split ? 6u : 3u;
    const std::array<double, 8>  knots{0., 0., 0., 0., 3., 3., 3., 3.};
    const std::array<double, 11> breaks{0., 0., 0., 0., 1.5, 1.5, 1.5, 3., 3., 3., 3.};
    const auto                   single = Basis::Create(3, knots).value();
    Tensor                       net{
                              {split ? Basis::Create(3, breaks).value() : single, single},
                              {}
    };
    const auto axis = glm::abs(normal);
    for (unsigned j = 0; j <= 3; ++j) {
        for (unsigned i = 0; i <= count; ++i) {
            const auto s = double(i) * 3. / count;
            auto       p = corner + s * u + double(j) * v;
            double     w = 1.;
            if (base) {
                p -= normal * distance;
                if (mode == 1 || mode == 6 || mode == 7 || (mode == 3 && i == 1 && j == 2)) {
                    p += amplitude * axis;
                } else if (mode == 2) {
                    p += amplitude * u;
                } else if (mode == 4 && i == 2 && j == 1) {
                    w += amplitude;
                } else if (mode == 8) {
                    p += 2. * distance * normal;
                } else if (mode == 9) {
                    p -= s * u;
                }
            } else if (mode == 5 && i == 1 && j == 2) {
                p += amplitude * axis;
            }
            net.controls_.push_back(glm::dvec4(p * w, w));
        }
    }
    return Surface::Nurbs(std::move(net));
}

/**
 * @brief Checks a manifold with five declared offsets and one unmarked side.
 * @param id Shape index. Zero has no claim.
 * @return Fully inspected, held box.
 */
HeldBody Make(unsigned id) {
    std::vector<TrimmedFace> faces;
    for (unsigned i = 0; i < 6; ++i) {
        const unsigned mode = (i + id) % 10;
        const double   d    = (i + id) % 2 ? -1. : 1.;
        const double   amp  = (id + 1) / 4096.;
        const auto     b    = amp * std::array{4., .5, .01}[(i + id / 3) % 3];
        auto           net  = Patch(i, mode, amp, d, false);
        if (id && i != 4) {
            net = SampledOffset(net, Patch(i, mode, amp, d, true), d, b);
        }
        Require(bool(net), "sampled support");
        const auto& ring = kRings[i];
        faces.push_back({
            net, false, {ring[0], ring[1], ring[2], ring[3]},
              {}
        });
    }
    auto body = Body::FromPatches(kCorners, faces);
    Require(bool(body) && body.Shell().IsClosedManifold(), "box assembly");
    return HeldKernel::Hold(body).value();
}

/**
 * @brief Verifies cancellation, proof identity, placement, copy and rollback.
 */
void SelfTest() {
    const auto  body   = Make(1);
    const auto& source = body.Native();
    const auto  vertex = source.Shell().vertices_;
    const auto  bounds = body.Prove().value();
    Require(
        bounds.size() == 5 && bounds[0].second == Certainty::PROVED &&
            bounds[1].second == Certainty::CHECKED && bounds[2].second == Certainty::UNCHECKED,
        "three outcomes");
    {
        const WorkScope stop(CancelToken::AfterPolls(0));
        Require(!body.Prove() && body.Prove({})->empty(), "cancelled or empty");
    }
    Require(body.Prove() == bounds && source.Shell().vertices_ == vertex, "immutable result");
    const auto saved    = body.Export();
    const auto restored = HeldKernel::Import(saved);
    Require(restored && restored->body_.Prove() == bounds && !body.Store(), "record round trip");
    glm::dmat4 place(1.);
    place[3]         = glm::dvec4(2., 1., 3., 1.);
    const auto moved = body.Moved(place);
    Require(moved && moved->Prove() == bounds, "translation");
    place[0].x           = 2.;
    const auto stretched = body.Transformed(place);
    Require(
        stretched && stretched->UncheckedFaces() == body.UncheckedFaces(), "affine claim transfer");
    const auto deformed = stretched->Prove().value();
    for (const auto& [face, status] : deformed) {
        Require(face != 4 && status == Certainty::UNCHECKED, "nonuniform normal");
    }
    BodyHistory history;
    Require(history.Commit(source) && history.Commit(moved->Native()) && history.Undo(), "history");
    const auto undone = HeldKernel::Hold(history.Current());
    Require(undone && undone->Prove() == bounds, "undo pending state");
    const auto net  = Patch(1, 0, 0., 1., false);
    const auto base = Patch(1, 0, 0., 1., true);
    Require(
        !SampledOffset(net, base, 1., -1.) && !SampledOffset(net, base, NAN, 0.), "invalid claims");
    const auto sheet = SampledOffset(net, base, 1., 0.);
    Require(
        !Detail::ProofDefinition::Find(net) && Detail::ProofDefinition::Find(sheet),
        "isolated support");
    const auto insert  = sheet.Insert(0, 1.5);
    const auto reverse = sheet.ReversedChecked(1);
    const auto segment = sheet.Segment(0, 0., 1.5);
    for (const auto* view : {&insert, &reverse, &segment}) {
        const auto* claim = Detail::ProofDefinition::Find(*view);
        Require(claim && claim->Error(*view) < 1.e-10, "reparameterized pending face");
    }
}

/**
 * @brief Replays optional subsets and all three proof outcomes in record order.
 * @param id Shape selection.
 * @param query Choice of face set.
 */
void Run(unsigned id, unsigned query) {
    const auto                       body = Make(id);
    const std::vector<std::uint64_t> pending =
        id ? std::vector<std::uint64_t>{0, 1, 2, 3, 5} : std::vector<std::uint64_t>{};
    Require(body.UncheckedFaces() == pending, "unchecked faces");
    const std::array<std::vector<std::uint64_t>, 5> picks{
        {{}, {}, {5, 1, 5, UINT64_MAX, 0, 4}, {4, 99}, {3, 2}}
    };
    const auto policy = id % 2 ? Rigor::FAST : Rigor::CERTIFIED;
    const auto saved  = Runtime::SetThreadRigor(policy);
    auto       answer = query ? body.Prove(picks.at(query)) : body.Prove();
    Require(Runtime::SetThreadRigor(saved) == policy, "thread policy");
    Require(answer && body.UncheckedFaces() == pending, "proof must preserve source");
    std::cout << id << ' ' << query << ' ' << answer->size();
    for (auto [face, proof] : *answer) {
        const auto& support    = body.Native().Shell().geometry_->surfaces_.at(face);
        const auto* definition = Detail::ProofDefinition::Find(support);
        Require(definition != nullptr, "sampled definition");
        std::cout << ' ' << face << ' ' << unsigned(proof) << ' '
                  << std::bit_cast<std::uint64_t>(definition->Error(support));
    }
    std::cout << '\n';
}
}

/**
 * @brief Runs the same ordered selections as proof-face-reference.rs.
 * @param argc Argument count.
 * @param argv Optional self-test switch.
 * @return Zero for successful verification.
 */
int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--self-test") {
        SelfTest();
        return 0;
    }
    unsigned id, selector;
    while (std::cin >> id >> selector) {
        Run(id, selector);
    }
    return std::cin.eof() ? 0 : 1;
}
