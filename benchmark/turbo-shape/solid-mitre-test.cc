/**
 * @file solid-mitre-test.cc
 * @brief Exercises two-radius corner trims, welded display shells and atomic undo.
 */

#include <solid/solid.h>
#include <solid/topo/fillet-chart.h>
#include <solid/query/roll-chart.h>
#include <solid/topo/fillet-separation.h>
#include <solid/topo/shell-audit.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <memory>
#include <optional>
#include <random>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <glm/geometric.hpp>

namespace {
using namespace XOS::TS::Solid;
using Point  = glm::dvec3;
using Pick   = std::pair<Point, double>;
using Kernel = HeldKernel;

/**
 * @brief Stops on the first broken invariant even in optimized builds.
 * @param ok Required predicate.
 * @param location Assertion site.
 */
void Check(bool ok, std::source_location location = std::source_location::current()) {
    if (!ok) {
        throw std::runtime_error("mitre line " + std::to_string(location.line()));
    }
}

/**
 * @brief Rebuilds a packed shell from only the public weld and triangle buffers.
 * @param mesh Display snapshot with possible vertex duplicates at UV seams.
 */
void Packed(const RenderMesh& mesh) {
    Check(mesh && !mesh.triangles_.empty() && mesh.weld_.size() == mesh.positions_.size());
    std::vector<Point>    positions;
    std::vector<unsigned> index(mesh.positions_.size());
    for (unsigned i = 0; i < index.size(); ++i) {
        const auto w = mesh.weld_[i];
        Check(w <= i && mesh.weld_[w] == w && mesh.positions_[w] == mesh.positions_[i]);
        if (w == i) {
            index[i] = unsigned(positions.size());
            positions.emplace_back(mesh.positions_[i]);
        } else {
            index[i] = index[w];
        }
    }
    auto   triangles = mesh.triangles_;
    double flux      = 0.;
    for (auto& t : triangles) {
        t            = {index.at(t.x), index.at(t.y), index.at(t.z)};
        const auto a = positions[t.x], b = positions[t.y], c = positions[t.z];
        flux += glm::dot(a, glm::cross(b, c));
    }
    Check(flux > 0. && positions.size() * 2 == triangles.size() + 4);
    Check(Detail::ClosedTriangleFans(positions.size(), triangles));
    Check(Detail::SeparatedShell(positions, triangles, {}, 0.));
}

/**
 * @brief Verifies the intersection endpoints, cylinder distances and directed uses.
 * @param body Edited candidate.
 * @param radii Each selected radius.
 */
void Audit(const Body& body, std::array<double, 2> radii) {
    Check(body && body.Check() && body.Shell().IsClosedManifold());
    const auto& shell = body.Shell();
    Check(shell.vertices_.size() == 12 && shell.edges_.size() == 18 && shell.faces_.size() == 8);
    const auto& g      = *shell.geometry_;
    unsigned    cubics = 0;
    for (unsigned i = 0; i < shell.edges_.size(); ++i) {
        const auto& spline = g.curves_[i];
        if (!spline || spline->Space().Degree() != 3) {
            continue;
        }
        ++cubics;
        const auto pair = shell.edges_[i];
        const auto face = [&](unsigned u) { return shell.loops_[shell.uses_[u].loop_].face_; };
        const auto a = face(pair.x), b = face(pair.y);
        Check(Detail::IsFilletMitre(shell, a, b, 1.e-8));
        const auto* left  = g.surfaces_[a].LinearSupport();
        const auto* right = g.surfaces_[b].LinearSupport();
        Check(left && right);
        if (left->radius_ > right->radius_) {
            std::swap(left, right);
        }
        std::sort(radii.begin(), radii.end());
        Check(
            std::abs(left->radius_ - radii[0]) < 1.e-10 &&
            std::abs(right->radius_ - radii[1]) < 1.e-10);
        for (unsigned j = 0; j <= 64; ++j) {
            const auto p = shell.EdgePoint(i, j / 64.).value();
            for (const auto* wall : {left, right}) {
                const auto d      = p - wall->origin_;
                const auto radial = glm::length(glm::cross(d, wall->z_));
                Check(std::abs(radial - wall->radius_) <= (j == 0 || j == 64 ? 1.e-9 : 4.e-5));
            }
            for (const auto h : {pair.x, pair.y}) {
                const auto uv = shell.TrimPoint(h, (h == pair.x ? j : 64 - j) / 64.).value();
                Check(glm::distance(shell.FacePoint(face(h), uv).value(), p) <= 4.e-5);
            }
        }
        Boundary altered = shell;
        altered.vertices_[altered.uses_[pair.x].vertex_].x += .005;
        Check(!Detail::IsFilletMitre(altered, a, b, 1.e-8));
    }
    Check(cubics == 1);
    Packed(body.Triangulate(.02));
}

/**
 * @brief Checks the last two spans against the native SMLib fillet executive.
 * @details Covers failed normal solves, clipped interior crossings, step reduction,
 * endpoint snapping and removal of the penultimate knot. The final two cases use
 * different axes to test the directed support frame.
 */
void ReferenceTrace() {
    const auto verify = [](Point                size,
                           Pick                 first,
                           Pick                 second,
                           unsigned             count,
                           double               penultimate,
                           double               end,
                           Point                handle,
                           std::optional<Point> terminal = {}) {
        const auto stock  = Kernel::Hold(Box(size)).value();
        const auto result = Kernel::FilletRadii(stock, std::array{first, second});
        Check(bool(result));
        const auto& body = result->Native();
        Audit(body, {first.second, second.second});
        for (const auto& curve : body.Shell().geometry_->curves_) {
            if (!curve || curve->Space().Degree() != 3) {
                continue;
            }
            const auto poles = curve->Controls();
            const auto knots = curve->Space().Knots();
            Check(poles.size() == count && knots.size() == count + 4);
            Check(std::abs(knots[count - 1] - penultimate) <= 1.e-9);
            Check(std::abs(knots.back() - end) <= 1.e-9);
            Check(glm::distance(Point(poles[count - 3]), handle) <= 1.e-9);
            if (terminal) {
                Check(glm::distance(Point(poles[count - 2]), *terminal) <= 1.e-9);
            }
        }
    };
    // A failed growth step must be divided again before refining the endpoint.
    verify(
        {
            31.375, 23.125, 22.
    },
        {{0., 11.5625, 0.}, 2.875},
        {{15.6875, 23.125, 0.}, 3.75},
        34,
        4.1657251567071,
        5.887373365442998,
        {2.115105598190143, 20.242735342609983, 0.07462608686456831});
    // Reference case 646 distinguishes the refined tangent from the nominal one.
    verify(
        {
            38.875, 21.375, 37.875
    },
        {{19.4375, 21.375, 0.}, 2.5},
        {{38.875, 21.375, 18.9375}, 1.375},
        34,
        2.8810595093910853,
        3.1318841183459245,
        {37.5996282037855, 21.372294512054783, 2.3656615359011632},
        Point{37.54980401838645, 21.374999998794777, 2.4328442753076867});
    // Reference cases 670 and 13726 previously produced the wrong number of poles.
    verify(
        {
            39.875, 35.875, 25.875
    },
        {{19.9375, 35.875, 0.}, 2.25},
        {{39.875, 35.875, 12.9375}, 3.625},
        40,
        4.89761378512168,
        4.922296408085209,
        {36.2629255966442, 35.87498271682619, 2.2398167160671396});
    verify(
        {
            30.125, 18.5, 15.25
    },
        {{15.0625, 18.5, 15.25}, 1.625},
        {{30.125, 18.5, 7.625}, 2.875},
        25,
        2.4325933908681927,
        3.6628651721393912,
        {27.909145012703767, 18.44388083008586, 14.120756852405734});
    // Reference case 388.
    verify(
        {
            36.375, 16.25, 17.75
    },
        {{0.0, 8.125, 17.75}, 1.625},
        {{0.0, 16.25, 8.875}, 1.0},
        34,
        2.1807639981395166,
        2.193078371571612,
        {9.628177335911428e-06, 15.255067071165342, 16.131459273686986});
    // Reference case 442.
    verify(
        {
            32.75, 15.75, 20.5
    },
        {{16.375, 0.0, 20.5}, 0.625},
        {{32.75, 7.875, 20.5}, 2.75},
        25,
        1.95232626285157,
        2.006169475562984,
        {30.032402317799736, 0.6095528007720483, 20.4998568349821});
    // Reference case 514.
    verify(
        {
            19.625, 34.0, 16.875
    },
        {{9.8125, 34.0, 0.0}, 1.125},
        {{0.0, 34.0, 8.4375}, 2.625},
        31,
        2.766461118078742,
        2.800291117897886,
        {2.606130431640666, 33.999949134716026, 1.112646967797338});
    // Reference case 1162.
    verify(
        {
            31.5, 35.875, 34.0
    },
        {{15.75, 0.0, 34.0}, 3.125},
        {{31.5, 0.0, 17.0}, 2.875},
        34,
        4.764093179453286,
        5.601527340624155,
        {29.011840155060053, 0.01946653601957346, 31.278307269978328});
    // Reference case 1816.
    verify(
        {
            21.25, 31.0, 15.875
    },
        {{21.25, 15.5, 0.0}, 0.625},
        {{21.25, 31.0, 7.9375}, 3.625},
        19,
        1.3819944397723434,
        2.2606130841653713,
        {21.219705980404342, 27.91756049775449, 0.399500586113032});
    // Reference case 3526.
    verify(
        {
            21.625, 39.25, 30.75
    },
        {{0.0, 39.25, 15.375}, 3.625},
        {{10.8125, 39.25, 0.0}, 2.875},
        37,
        5.31262938017542,
        5.833195638980278,
        {3.365730403964031, 39.243051814280086, 2.64410369871912});
    // The clipped step in case 106 has to shrink after both gap corrections.
    verify(
        Point{
            36., 25.875, 20.75
    },
        {{0., 12.9375, 0.}, 2.25},
        {{18., 0., 0.}, 3.125},
        40,
        4.691021799735896,
        4.696608293006496,
        {2.247590371564683, 3.1221602257064514, 9.677180272812987e-7});

    // In case 20788 an axial normal has a last-bit error after normalization.
    verify(
        Point{
            23.75, 36.125, 31.875
    },
        {{11.875, 0., 0.}, 2.75},
        {{0., 18.0625, 0.}, 3.75},
        43,
        5.69808011522213,
        5.709315878776499,
        {3.7443105489021553, 2.7451278451601384, 3.2369841708122305e-6});

    // Independent cohort, case 27238, with the larger first selection.
    verify(
        Point{
            33.25, 33.875, 21.625
    },
        {{0., 16.9375, 0.}, 1.625},
        {{16.625, 0., 0.}, 1.5},
        37,
        2.912345759414476,
        2.919429538557053,
        {1.621594541716737, 1.4967281415132432, 2.6762627705155317e-6});

    // Reference case 9802.
    verify(
        {
            19.625, 35.0, 38.875
    },
        {{9.8125, 35.0, 38.875}, 1.875},
        {{0.0, 17.5, 38.875}, 1.75},
        37,
        3.230885129575013,
        3.3972422498787926,
        {1.6729345320253404, 33.20477033512861, 38.87372769951581});
    // Reference case 11848.
    verify(
        {
            15.25, 26.625, 15.25
    },
        {{15.25, 13.3125, 0.0}, 3.625},
        {{15.25, 0.0, 7.625}, 2.875},
        37,
        5.312629380175425,
        5.8331956389802855,
        {15.243051814280106, 2.6441036987194324, 3.3657304039637705});
}

/**
 * @brief Pins the largest axial moment residual of the original 2,000 paired edits.
 * @details In SMLib fixture 6118 the small roll is almost parallel to Z. Replacing the fitted
 * generator by an exactly vertical line incorrectly makes every volume contribution vanish.
 */
void ReferenceFlux() {
    const auto stock = Kernel::Hold(Box({38.5, 28.375, 36.875})).value();
    const Pick first{
        {38.5, 28.375, 18.4375},
        .875
    },
        second{{38.5, 14.1875, 36.875}, 1.5};
    const auto result = Kernel::FilletRadii(stock, std::array{first, second});
    Check(result && result->Native().Check());
    const auto& shell = result->Native().Shell();
    Check(shell.IsClosedManifold());
    unsigned tested = 0;
    for (unsigned i = 0; i < shell.faces_.size(); ++i) {
        const auto* fit    = Detail::RollChart::Find(shell.geometry_->surfaces_[i]);
        const auto  shared = Detail::FilletChart::SharedUse(shell, i, 1.e-9);
        Check(bool(fit) == bool(shared));
        if (!shared) {
            continue;
        }
        Check(
            !fit->Trim(0., 0.) && !fit->Trim(.8, .1) && !fit->Trim(-.1, .9) && !fit->Trim(.5, 1.1));
        const auto chart = Detail::FilletChart::Create(shell, *shared);
        Check(bool(chart));
        if (chart->boundary_.size() != 4) {
            continue;
        }
        const auto face = FaceIntegrals::Compute(
            chart->support_, chart->boundary_, chart->minimum_v_, 38.5 * 38.5 / 100.);
        Check(face && face->area_ == result->Native().FaceArea(i));
        const std::array<Point, 4> moments{
            Point{-5.286573321395447e-10, -3.856068260693719e-10, -1.6551274491229182e-10},
            Point{ -2.025261557463962e-8,   -1.07757146951358e-8,  -2.9779458432753665e-9},
            Point{-4.6252675063746195e-9,   -6.34023867155057e-9,  -1.4771395284102382e-8},
            Point{-1.3753660538411167e-8,  -2.323056141791499e-8,   -3.102833026977541e-8}
        };
        for (unsigned j = 0; j < moments.size(); ++j) {
            for (unsigned k = 0; k < 3; ++k) {
                Check(std::abs(face->moments_[j + 4][k] - moments[j][k]) <= 1.e-9);
            }
        }
        ++tested;
    }
    Check(tested == 1);
}

/**
 * @brief Reuses an identical cylinder whose original rolling line had a different length.
 * @details Both stocks leave the unit-radius cylinder twelve units high. The vertical case
 * exposes a wrong face area. The horizontal case also changes volume and first moments.
 */
void ReusedCylinder() {
    for (const bool vertical : {true, false}) {
        const auto corner = [vertical](double height, double radius) {
            const Point size = vertical ? Point{20., 20., height} : Point{20., height, 20.};
            const Point small =
                vertical ? Point{20., 20., height / 2.} : Point{20., height / 2., 20.};
            const Point large = vertical ? Point{20., 10., height} : Point{20., height, 10.};
            const auto  stock = Kernel::Hold(Box(size)).value();
            return Kernel::FilletRadii(
                       stock,
                       std::array{
                           Pick{small,     1.},
                           Pick{large, radius}
            })
                .value();
        };

        /*
         * Keep only the donor surface. Its original body and temporary fit are gone
         * before the recipient is built or any frame is read.
         */
        constexpr unsigned kSmall = 6;
        const Surface      saved  = [&] {
            const auto donor = corner(12.5, 2.5);
            return donor.Native().Shell().geometry_->surfaces_[kSmall];
        }();
        const auto  recipient = corner(14., 5.);
        const auto& original  = recipient.Native();
        const auto& current   = original.Shell().geometry_->surfaces_[kSmall];
        const auto* a         = saved.CylinderSupport();
        const auto* b         = current.CylinderSupport();
        Check(
            a && b && a->radius_ == 1. && a->height_ == 12. && a->kind_ == b->kind_ &&
            a->radius_ == b->radius_ && a->end_radius_ == b->end_radius_ &&
            a->height_ == b->height_ && a->origin_ == b->origin_ && a->z_ == b->z_ &&
            a->x_ == b->x_);

        std::size_t plainBytes = 0;
        for (const auto& surface : {Surface::Axial(*b), saved}) {
            auto record                 = recipient.Export();
            auto geometry               = std::make_shared<TrimGeometry>(*record.shell_.geometry_);
            geometry->surfaces_[kSmall] = surface;
            record.shell_.geometry_     = std::move(geometry);
            const auto imported         = Kernel::Import(record);
            Check(bool(imported));
            const auto bytes = imported->body_.GeometryBytes();
            if (plainBytes == 0) {
                plainBytes = bytes;
            } else {
                Check(bytes == plainBytes + sizeof(Detail::RollChart));
            }
            const auto& body = imported->body_.Native();
            Check(body.Check() && body.Shell().IsClosedManifold());
            Check(
                std::abs(body.FaceArea(kSmall).value() - original.FaceArea(kSmall).value()) <
                1.e-9);
            Check(std::abs(body.Area() - original.Area()) < 1.e-9);
            Check(std::abs(body.Volume() - original.Volume()) < 1.e-9);
            Check(glm::distance(body.Centroid(), original.Centroid()) < 1.e-9);
        }
    }
}

/**
 * @brief Replays raw SMLib fixtures 8032, 7438 and 3208 from the two-radius corpus.
 * @details They isolate a near-equal pair, a cache split inside the terminal spatial
 * span, and an edited first vertex above the computation origin respectively.
 */
void ReferenceMass() {
    const auto verify = [](Point                 size,
                           Pick                  first,
                           Pick                  second,
                           double                area,
                           double                volume,
                           Point                 centroid,
                           unsigned              poles,
                           std::array<double, 2> wallAreas) {
        const auto stock  = Kernel::Hold(Box(size)).value();
        const auto result = Kernel::FilletRadii(stock, std::array{first, second});
        Check(bool(result));
        const auto& body  = result->Native();
        const auto& shell = body.Shell();
        Check(body.Check() && shell.IsClosedManifold());
        Check(std::abs(body.Area() - area) <= 1.e-9 * area);
        Check(std::abs(body.Volume() - volume) <= 1.e-9 * volume);
        Check(glm::distance(body.Centroid(), centroid) <= 1.e-9);
        unsigned found = 0;
        for (unsigned i = 0; i < shell.faces_.size(); ++i) {
            const auto shared = Detail::FilletChart::SharedUse(shell, i, 1.e-9);
            if (!shared) {
                continue;
            }
            const auto chart = Detail::FilletChart::Create(shell, *shared);
            Check(chart && chart->boundary_.front().Controls().size() == poles);
            const auto count = chart->boundary_.size();
            Check(count == 4 || count == 5);
            Check(std::abs(body.FaceArea(i).value() - wallAreas[count - 4]) <= 1.e-9);
            Check((found & (1u << (count - 4))) == 0);
            found |= 1u << (count - 4);
        }
        Check(found == 3);
    };
    verify(
        {
            17.875, 15.125, 20.5
    },
        {{8.9375, 15.125, 20.5}, 3.625},
        {{0., 7.5625, 20.5}, 3.75},
        1833.7981811531497,
        5451.1193727931532,
        {8.9983960044925215, 7.5058137501795752, 10.092498265994466},
        46,
        {93.88058837438881, 81.47427018427354});
    verify(
        {
            19.5, 21.25, 19.125
    },
        {{19.5, 10.625, 19.125}, 3.875},
        {{9.75, 0., 19.125}, 2.5},
        2324.868337542383,
        7833.1025891225554,
        {9.6754025270336488, 10.655039770914049, 9.4597000450779962},
        37,
        {69.64881983581542, 124.95968400168765});
    verify(
        {
            15.625, 16.875, 22.625
    },
        {{0., 8.4375, 0.}, 3.375},
        {{7.8125, 0., 0.}, 3.5},
        1943.3032981128449,
        5887.1413893286999,
        {7.857427679330633, 8.48600343356423, 11.452777252823962},
        43,
        {82.58598163562777, 79.29073104440714});
}

/**
 * @brief Exercises unsuccessful selections, cancellation at every poll and exact history.
 */
void Rollback() {
    const auto       box  = Box(Point(20.));
    const auto       held = Kernel::Hold(box).value();
    const Point      a(20., 10., 20.), b(10., 0., 20.);
    const std::array pair{
        Pick{a, 2.},
        Pick{b, 1.}
    };
    const auto edit     = [&] { return Kernel::FilletRadii(held, pair); };
    const auto original = box.Triangulate();
    const auto counter  = CancelToken::AfterPolls(UINT64_MAX);
    {
        const WorkScope scope(counter);
        Check(bool(edit()));
    }
    const auto polls = counter.Polls().value();
    Check(polls > 2);
    for (unsigned i = 1; i <= polls; ++i) {
        const auto      token = CancelToken::AfterPolls(i);
        const WorkScope scope(token);
        Check(!edit() && token.Polls().value() >= i);
    }
    for (auto bad : {
             Pick{         a,  1.},
             Pick{         b,  0.},
             Pick{         b, NAN},
             Pick{         b, 21.},
             Pick{Point(40.),  1.}
    }) {
        const std::array input{pair[0], bad};
        Check(!Kernel::FilletRadii(held, input));
    }
    Check(&box.Shell() == &held.Native().Shell() && box.Volume() == 8000. && box.Check());
    const auto result = edit().value();
    Audit(result.Native(), {2., 1.});
    const auto after = result.Native().Triangulate(.02);
    const auto same  = [](const RenderMesh& x, const RenderMesh& y) {
        return x && y && x.positions_ == y.positions_ && x.normals_ == y.normals_ &&
               x.uvs_ == y.uvs_ && x.triangles_ == y.triangles_ && x.weld_ == y.weld_ &&
               x.triangle_faces_ == y.triangle_faces_ && x.origin_ == y.origin_ &&
               x.deviation_ == y.deviation_;
    };
    BodyHistory history;
    Check(history.Commit(box) && history.Commit(result.Native()) && history.Undo());
    Check(
        &history.Current().Shell() == &box.Shell() &&
        same(original, history.Current().Triangulate()));
    Check(
        history.Redo() && &history.Current().Shell() == &result.Native().Shell() &&
        same(after, history.Current().Triangulate(.02)));
}

/**
 * @brief Compares order-sensitive volumes with both native results in the seeded sweep.
 * @param id Deterministic configuration from the 10,000-case stress sequence.
 * @param forward Volume after picking the larger radius first.
 * @param backward Volume for the reversed pick order.
 */
void CheckVolumes(unsigned id, double forward, double backward) {
    // Only these cases exceeded 1e-9 in the native sweep over both pick orders.
    using Native = std::pair<unsigned, std::array<double, 2>>;
    constexpr std::array<Native, 17> reference{
        {
         {43, {14677.874270371318, 14677.874270299742}},
         {103, {42268.712886851921, 42268.712886802139}},
         {238, {20049.278311293132, 20049.27831127014}},
         {806, {24958.411685325795, 24958.411682635851}},
         {1842, {27348.488477784234, 27348.488477781288}},
         {3367, {16455.028654534559, 16455.028654571037}},
         {3401, {15324.263333542729, 15324.263333539609}},
         {4642, {15195.03134342088, 15195.031343325876}},
         {5799, {32426.064422760996, 32426.064427758763}},
         {6455, {23129.400000532241, 23129.400000574005}},
         {7015, {14804.059425006822, 14804.059424077515}},
         {7812, {13904.748944897818, 13904.748944205327}},
         {8582, {21094.603883045824, 21094.603885515622}},
         {9247, {8461.4100260072737, 8461.4100060866349}},
         {9449, {24943.695172539992, 24943.695172546421}},
         {9707, {27151.825716396739, 27151.825714344435}},
         {9817, {24196.414512979627, 24196.414512977102}},

         }
    };
    const auto match = std::ranges::find(reference, id, &Native::first);
    if (match == reference.end()) {
        Check(std::abs(forward - backward) < 1.e-9);
        return;
    }
    const auto [a, b] = match->second;
    Check(std::abs(forward - a) <= 1.e-9 * a && std::abs(backward - b) <= 1.e-9 * b);
    const double delta = forward - backward;
    Check((delta > 0.) == (a > b));
    Check(std::abs(delta - (a - b)) <= std::max(1.e-9, 1.e-13 * a));
}

/**
 * @brief Covers all box corners, ordered adjoining edges and transformed supports.
 * @param id Deterministic configuration.
 * @param dims Original box dimensions.
 * @param big Larger rolling radius.
 * @param little Smaller rolling radius.
 * @param emit Write both axis-aligned requests for independent execution instead of editing.
 */
void Trial(unsigned id, Point dims, double big, double little, bool emit = false) {
    const auto  box   = Box(dims);
    const auto& shell = box.Shell();
    const auto  world = [&](Point p) {
        if ((id / 48) % 2 == 0) {
            return p;
        }
        return Point{.8 * p.x - .6 * p.y, .6 * p.x + .8 * p.y, p.z} + Point(7., -11., 19.);
    };
    auto vertices = shell.vertices_;
    for (auto& p : vertices) {
        p = world(p);
    }
    std::vector<PlanarFace> faces;
    for (const auto& loop : shell.loops_) {
        auto& ring = faces.emplace_back().outer_;
        for (unsigned i = 0; i < loop.size_; ++i) {
            ring.push_back(shell.uses_[loop.first_ + i].vertex_);
        }
    }
    const auto     stock  = Kernel::Hold(Body::FromFaces(vertices, faces)).value();
    const auto     corner = shell.vertices_[id % 8];
    const unsigned axis   = (id / 8) % 3;
    const auto     mid    = [&](unsigned k) {
        auto p = corner;
        p[k]   = dims[k] * .5;
        return world(p);
    };
    const std::array picks{mid(axis), mid((axis + 1 + (id / 24) % 2) % 3)};
    const std::array radii{big, little};
    if (emit) {
        if ((id / 48) % 2 == 0) {
            for (unsigned order = 0; order < 2; ++order) {
                std::cout << 2 * id + order << " 5 " << dims.x << ' ' << dims.y << ' ' << dims.z
                          << " 1 0 2";
                for (unsigned k : {order, 1 - order}) {
                    const auto p = picks[k];
                    std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z << ' ' << radii[k];
                }
                std::cout << '\n';
            }
        }
        return;
    }
    const auto edit = Kernel::FilletEach(stock, picks, radii);
    Check(edit && edit->Native().Volume() < box.Volume());
    Audit(edit->Native(), radii);
    const std::array reverse{
        Pick{picks[1], little},
        Pick{picks[0],    big}
    };
    const auto other = Kernel::FilletRadii(stock, reverse);
    Check(bool(other) && other->Native().Check() && other->Native().Shell().IsClosedManifold());
    CheckVolumes(id, edit->Native().Volume(), other->Native().Volume());
    const auto& first  = edit->Native().Shell().vertices_;
    const auto& second = other->Native().Shell().vertices_;
    Check(std::is_permutation(first.begin(), first.end(), second.begin(), second.end()));
}

}

/**
 * @brief Runs the failure checks and reproducible stress sequence.
 * @param argc Argument count.
 * @param argv Optional number of stock solids or --orders for the paired reference inputs.
 * @return Zero when the full sequence succeeds.
 */
int main(int argc, char** argv) {
    const bool     emit  = argc > 1 && std::string_view(argv[1]) == "--orders";
    const unsigned count = emit ? 10000 : argc > 1 ? std::stoul(argv[1]) : 96;
    if (!emit) {
        ReferenceTrace();
        ReferenceMass();
        ReferenceFlux();
        ReusedCylinder();
        Rollback();
        /*
         * A tangent station of this rebuilt 17 by 37 by 29.625 box packs to
         * the preceding line. Keep the regression active in the short run too.
         */
        Trial(2231, {17., 37., 29.625}, 3.125, 2.5);
    }
    std::mt19937 random(50313);
    for (unsigned i = 0; i < count; ++i) {
        try {
            const auto  length = [&] { return 15. + (random() % 201) / 8.; };
            const Point dims{length(), length(), length()};
            const auto  little = .5 + (random() % 22) / 8.;
            const auto  big    = little + (1 + random() % 12) / 8.;
            Trial(i, dims, big, little, emit);
        } catch (...) {
            std::cerr << "mitre case " << i << '\n';
            throw;
        }
    }
    if (!emit) {
        std::cout << "mitre ok " << count << '\n';
    }
}
