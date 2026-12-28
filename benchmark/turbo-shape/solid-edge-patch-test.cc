/**
 * @file solid-edge-patch-test.cc
 * @brief Checks picked planar rims, retained supports, source identity and atomic rejection.
 */

#include <solid/solid.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <limits>
#include <numbers>
#include <random>
#include <source_location>
#include <stdexcept>
#include <string_view>
#include <glm/geometric.hpp>

namespace {
using namespace XOS::TS::Solid;
using Point  = glm::dvec3;
using UV     = glm::dvec2;
using Kernel = HeldKernel;
using Index  = std::uint32_t;
using Picks  = std::vector<Point>;

/**
 * @brief Keeps invariants enabled in release builds.
 * @param ok Expected condition.
 * @param where Failing call site.
 */
void Check(bool ok, std::source_location where = std::source_location::current()) {
    if (!ok) {
        throw std::runtime_error("edge patch check at " + std::to_string(where.line()));
    }
}

/**
 * @brief Checks every oriented trim against the original spatial curve and ancestry.
 * @param patch One generated sheet.
 * @param history Local ancestry.
 * @param face Expected source face or generated marker.
 * @param expected Expected rim ids in arbitrary order.
 */
void Inspect(
    const PlanarSheet&   patch,
    const PlanarHistory& history,
    Index                face,
    std::vector<Index>   expected) {
    const auto& top = patch.Incidence();
    Check(top.CheckStructure() && top.IsSheet() && !top.MaterialRegions());
    Check(top.Faces().Ids().size() == 1 && top.OpenFaceShells().size() == 1);
    Check(history.faces_ == std::vector<Index>{face});
    auto actual = history.edges_;
    std::sort(expected.begin(), expected.end());
    std::sort(actual.begin(), actual.end());
    Check(expected == actual && top.Edges().Ids().size() == actual.size());
    const auto loops = top.FaceLoops(0).value();
    Check(loops.size() == 1 && std::get<0>(loops.front()).size() == actual.size());
    const auto& chart = patch.Chart();
    const auto& frame = chart.frame_;
    const auto  trims = patch.Trims(0);
    Check(trims.size() == actual.size());
    std::size_t i = 0;
    for (const auto& [id, forward] : std::get<0>(loops.front())) {
        Check(top.EdgeUses(id)->size() == 1);
        const auto& curve = patch.Edges()[top.Edges().Ids()[id]];
        const auto& trim  = trims[i++];
        const auto  a = curve.Space().Range(), b = trim.Space().Range();
        for (double t : {0., .25, .5, .75, 1.}) {
            const auto   uv = trim.Point(b.x + (b.y - b.x) * t).value() * chart.scale_;
            const auto   p  = curve.Point(a.x + (a.y - a.x) * (forward ? t : 1. - t)).value();
            const double budget =
                curve.Space().Degree() == 2 && trim.Space().Degree() == 3 ? ZoneTolerance() : 1.e-9;
            Check(glm::distance(p, frame.origin_ + frame.du_ * uv.x + frame.dv_ * uv.y) < budget);
        }
    }
    Check(patch.Properties(0).value().first > 0.);
    const auto mesh = patch.Triangulate(.001);
    Check(mesh && !mesh.triangles_.empty());
    for (const auto tri : mesh.triangles_) {
        const Point a = mesh.positions_[tri.x], b = mesh.positions_[tri.y],
                    c = mesh.positions_[tri.z];
        Check(glm::dot(glm::cross(b - a, c - a), glm::cross(frame.du_, frame.dv_)) > 0.);
    }
}

/**
 * @brief Records integration output and every oriented trim in face order.
 * @param patch Native single-face result.
 */
void ReportTrims(const PlanarSheet& patch) {
    const auto [area, c] = patch.Properties(0).value();
    std::cout << ' ' << area << ' ' << c.x << ' ' << c.y << ' ' << c.z;
    for (const auto& curve : patch.Trims(0)) {
        const auto knots = curve.Space().Knots();
        std::cout << ' ' << curve.Space().Degree() << ' ' << curve.Controls().size() << ' '
                  << knots.size();
        for (double t : knots) {
            std::cout << ' ' << t;
        }
        for (auto p : curve.Controls()) {
            std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
        }
    }
    std::cout << '\n';
}

/**
 * @brief Serializes raw support values and the ring in native use order.
 * @param patch Candidate without loop rotation or numerical rounding.
 * @param input Source segments, in the same order supplied to SMLib.
 */
void BoxResult(const PlanarSheet& patch, const std::array<SpatialLine, 4>& input) {
    std::cout << "\t1";
    const auto support = patch.Support();
    for (auto p : support.controls_) {
        std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
    }
    const auto& top   = patch.Incidence();
    const auto  loops = top.FaceLoops(0).value();
    std::cout << ' ' << loops.size() << ' ' << top.Edges().Ids().size();
    for (const auto& [edge, forward] : std::get<0>(loops.front())) {
        const auto        poles = patch.Edges()[top.Edges().Ids()[edge]].Controls();
        const SpatialLine original{Point(poles.front()), Point(poles.back())};
        const auto        found = std::find(input.begin(), input.end(), original);
        Check(found != input.end());
        std::cout << ' ' << (forward ? 1 : -1) * int(found - input.begin() + 1);
    }
    ReportTrims(patch);
}

/**
 * @brief Derives the original picked chain from known box corners without using patch ancestry.
 * @param boundary Counterclockwise world-space corners from the source face.
 * @param segments Original segments indexed by the corresponding box side.
 * @param last Last distinct pick, defining the first edge in native direction.
 * @param fixed Retained support for MakeFaceWithCurves, or null to fit a new plane.
 * @param patch Result to compare.
 */
void BoxRow(
    const std::array<Point, 4>&       boundary,
    const std::array<SpatialLine, 4>& segments,
    Point                             last,
    const PlaneForm*                  fixed,
    const PlanarSheet&                patch) {
    std::size_t first = 0;
    while (first < 4 && (segments[first][0] + segments[first][1]) * .5 != last) {
        ++first;
    }
    Check(first < 4);
    const std::size_t          step = segments[first][0] == boundary[first] ? 1 : 3;
    std::array<SpatialLine, 4> input;
    std::array<int, 4>         directions;
    std::cout << 4;
    for (std::size_t k = 0; k < 4; ++k) {
        const auto j  = (first + k * step) % 4;
        input[k]      = segments[j];
        directions[k] = input[k][0] == boundary[j] ? 1 : -1;
        std::cout << " 1";
        for (auto p : input[k]) {
            std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z << " 1";
        }
    }
    if (fixed) {
        for (const auto p : {fixed->origin_, fixed->du_, fixed->dv_}) {
            std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
        }
        for (const auto direction : directions) {
            std::cout << ' ' << direction;
        }
    }
    BoxResult(patch, input);
}

/**
 * @brief Constructs an independent wall sweep over a known source box face.
 * @param corners Ordered source box corners.
 * @param box Retained support.
 * @param face Support index.
 * @param at Shuffled edge picks including one duplicate.
 */
void SweptBox(
    const std::array<Point, 4>& corners,
    const HeldBody&             box,
    std::size_t                 face,
    const Picks&                at) {
    const auto        u = corners[1] - corners[0], v = corners[3] - corners[0];
    const PlaneForm   frame{corners[0], u / glm::length(u), v / glm::length(v)};
    const double      w = glm::length(u), h = glm::length(v);
    const SketchChain rim{
        PlanarLine{UV(0., 0.),  UV(w, 0.)},
        PlanarLine{ UV(w, 0.),  UV(w,  h)},
        PlanarLine{ UV(w,  h), UV(0.,  h)},
        PlanarLine{UV(0.,  h), UV(0., 0.)}
    };
    const auto                 sweep = Kernel::ExtrudeSheet(frame, std::array{rim}, 0., 1.).value();
    std::array<SpatialLine, 4> lines;
    std::vector<Index>         ids;
    const auto&                top = sweep.Incidence();
    for (Index id = 0; id < top.Edges().Ids().size(); ++id) {
        if (top.EdgeUses(id)->size() != 1) {
            continue;
        }
        const auto edge = sweep.EdgeCurve(id).value();
        const auto mid  = edge.Point(.5).value();
        for (std::size_t k = 0; k < 4; ++k) {
            if ((corners[k] + corners[(k + 1) % 4]) * .5 == mid) {
                lines[k] = {edge.Point(0.).value(), edge.Point(1.).value()};
                ids.push_back(id);
            }
        }
    }
    Check(ids.size() == 4);
    PlanarHistory step;
    const auto    cap = Kernel::PatchEdgesOnFace(sweep, at, box, face, 1.e-8, &step).value();
    Inspect(cap, step, Index(face), ids);
    BoxRow(corners, lines, at[3], &box.Native().Shell().faces_[face].plane_, cap);
}

/**
 * @brief Compares world-space edge connectivity without assuming identical source numbering.
 * @param patch Independent sheet returned by a public entry point.
 */
void Shape(const PlanarSheet& patch) {
    const auto& top  = patch.Incidence();
    using Coordinate = std::array<double, 3>;
    std::vector<std::array<Coordinate, 2>> segments;
    for (const auto& edge : patch.Edges()) {
        auto& pair = segments.emplace_back();
        for (std::size_t i = 0; i < 2; ++i) {
            const auto p = edge.Controls()[i];
            pair[i]      = {p.x / p.w, p.y / p.w, p.z / p.w};
        }
        std::sort(pair.begin(), pair.end());
    }
    std::sort(segments.begin(), segments.end());
    std::cout << top.Faces().Ids().size() << ' ' << top.Edges().Ids().size() << ' '
              << top.Vertices().Ids().size() << ' ';
    for (const auto& segment : segments) {
        for (const auto& xyz : segment) {
            for (double x : xyz) {
                std::cout << x << ' ';
            }
        }
    }
    std::cout << patch.Properties(0)->first << ' ';
}

/**
 * @brief Serializes the same incomplete and perturbed selections as the SolidCraft adapter.
 * @param box Original body.
 * @param open Box with the selected face removed.
 * @param face Support face index on the original.
 * @param delta Direction from the box center to the selected face center.
 * @param at Four shuffled picks and a repeated edge.
 */
void Decisions(SheetView box, SheetView open, std::size_t face, Point delta, const Picks& at) {
    auto near = at;
    near[0] += glm::normalize(delta) * 1.e-5;
    const auto supported = [&](std::span<const Point> points, double tolerance) {
        return bool(Kernel::PatchEdgesOnFace(open, points, box, face, tolerance));
    };
    const auto partial = std::span(at).first(3);
    for (const auto ok :
         {bool(Kernel::PatchEdges(box, partial)),
          supported(partial, 1.e-8),
          supported(near, 1.e-6),
          supported(near, 1.e-4),
          supported(at, 1.e-10),
          supported(at, 1.01)}) {
        std::cout << ok << ' ';
    }
    std::cout << '\n';
}

/**
 * @brief Replays the Rust adapter's input and output protocol without extra smoke operations.
 */
void Replay() {
    std::array<Point, 8> points;
    while (std::cin >> std::ws && !std::cin.eof()) {
        for (auto& p : points) {
            Check(bool(std::cin >> p.x >> p.y >> p.z));
        }
        const auto  box  = Kernel::Hold(Box(points[1] - points[0], points[0])).value();
        const auto  face = SheetView(box).Pick(std::array{points[2]}, false).value().at(0);
        const auto  open = Kernel::RemoveFaces(box, std::array{face}).value();
        const Picks at(points.begin() + 3, points.end());
        Shape(Kernel::PatchEdges(box, at).value());
        Shape(Kernel::PatchEdges(open, at).value());
        Shape(Kernel::PatchEdgesOnFace(open, at, box, face, 1.e-8).value());
        Decisions(box, open, face, points[2] - (points[0] + points[1]) * .5, at);
    }
    Check(std::cin.eof());
}

/**
 * @brief Checks one randomly selected box face before and after its removal.
 * @param i Case number.
 * @param mode Reference operation to serialize, or smoke only.
 */
void BoxCase(unsigned i, std::string_view mode) {
    const Point        size{2. + (i % 127) / 16., 3. + (i % 97) / 32., 1. + (i % 73) / 8.};
    const Point        origin{-3. + (i % 19) / 8., 2. - (i % 11) / 4., (i % 53) / 16.};
    const auto         box    = Kernel::Hold(Box(size, origin)).value();
    const auto&        native = box.Native();
    const auto&        shell  = native.Shell();
    const std::size_t  face   = i % 6;
    const auto         rim    = native.FaceLoops(face).front();
    const auto         open   = Kernel::RemoveFaces(box, std::array{face}).value();
    Picks              at;
    std::vector<Index> full, local;
    for (Index k = 0; k < rim.size_; ++k) {
        const auto id = shell.uses_[rim.first_ + k].edge_;
        const auto p  = native.EdgeCurve(id)->Point(.5).value();
        at.push_back(p);
        full.push_back(id);
        local.push_back(open.Incidence().Edges().Index(id).value());
    }
    const Point  center = (at[0] + at[2]) * .5;
    std::mt19937 random(i);
    std::shuffle(at.begin(), at.end(), random);
    at.push_back(at.front());
    PlanarHistory step;
    const auto    fit = Kernel::PatchEdges(box, at, &step);
    Check(bool(fit));
    Inspect(*fit, step, PlanarHistory::generated_, full);
    const auto sheet = Kernel::PatchEdges(open, at, &step);
    Check(bool(sheet));
    Inspect(*sheet, step, PlanarHistory::generated_, local);
    const auto cap = Kernel::PatchEdgesOnFace(open, at, box, face, 1.e-8, &step);
    Check(bool(cap));
    Inspect(*cap, step, Index(face), local);
    const auto& frame = shell.faces_[face].plane_;
    const auto& plane = cap->Chart().frame_;
    Check(
        plane.origin_ == frame.origin_ &&
        glm::distance(plane.du_ * cap->Chart().scale_.x, frame.du_) < 1.e-12 &&
        glm::distance(plane.dv_ * cap->Chart().scale_.y, frame.dv_) < 1.e-12);
    const double area = glm::distance(
                            native.EdgeCurve(full[0])->Point(0.).value(),
                            native.EdgeCurve(full[0])->Point(1.).value()) *
                        glm::distance(
                            native.EdgeCurve(full[1])->Point(0.).value(),
                            native.EdgeCurve(full[1])->Point(1.).value());
    for (const auto* patch : {&*fit, &*sheet, &*cap}) {
        const auto [measure, centroid] = patch->Properties(0).value();
        Check(std::abs(measure - area) < 1.e-9 && glm::distance(centroid, center) < 1.e-9);
    }
    const auto selected = Kernel::CopyFacesByIndex(box, std::array{face}).value();
    const auto reversed = Kernel::ReverseFaces(selected).value();
    const auto other    = Kernel::PatchEdgesOnFace(open, at, reversed, 0, 1.e-8, &step);
    Check(other && other->Chart().frame_.du_ == -plane.du_);
    Inspect(*other, step, 0, local);
    if (mode == "--held" || mode == "--fixed") {
        std::array<Point, 4>       corners;
        std::array<SpatialLine, 4> lines;
        for (Index k = 0; k < 4; ++k) {
            corners[k]       = shell.vertices_[shell.uses_[rim.first_ + k].vertex_];
            const auto curve = native.EdgeCurve(full[k]).value();
            lines[k]         = {curve.Point(0.).value(), curve.Point(1.).value()};
        }
        if (mode == "--held") {
            BoxRow(corners, lines, at[3], nullptr, *fit);
            BoxRow(corners, lines, at[3], nullptr, *sheet);
        } else {
            BoxRow(corners, lines, at[3], &frame, *cap);
            SweptBox(corners, box, face, at);
        }
    }
    if (mode == "--solidcraft") {
        for (const auto p : {origin, origin + size, center}) {
            std::cout << p.x << ' ' << p.y << ' ' << p.z << ' ';
        }
        for (const auto p : at) {
            std::cout << p.x << ' ' << p.y << ' ' << p.z << ' ';
        }
        std::cout << '\t';
        for (const auto* patch : {&*fit, &*sheet, &*cap}) {
            Shape(*patch);
        }
        Decisions(box, open, face, center - origin - .5 * size, at);
    }
}

/**
 * @brief Supplies original control polygons and records the independent SMLib observables.
 * @param walls Source sweep, independent of the fit.
 * @param ids Edge ids in shuffled pick order.
 * @param fit Accepted patch.
 */
void Report(const SweptSheet& walls, std::vector<Index> ids, const PlanarSheet& fit) {
    const auto& top    = walls.Incidence();
    auto        next   = ids.back();
    auto        vertex = top.EdgeVertices(next).value()[0];
    std::cout << ids.size();
    std::size_t n = 0;
    while (!ids.empty()) {
        const auto found = std::find_if(ids.begin(), ids.end(), [&](auto id) {
            const auto ends = top.EdgeVertices(id).value();
            return !n ? id == next : (ends[0] == vertex || ends[1] == vertex);
        });
        Check(found != ids.end());
        next = *found;
        ids.erase(found);
        const auto ends   = top.EdgeVertices(next).value();
        vertex            = ends[0] == vertex ? ends[1] : ends[0];
        const auto curve  = walls.EdgeCurve(next).value();
        const auto poles  = curve.Controls();
        const auto actual = fit.Edges()[n++].Controls();
        Check(std::ranges::equal(poles, actual));
        std::cout << ' ' << poles.size() - 1;
        for (const auto p : poles) {
            std::cout << ' ' << p.x / p.w << ' ' << p.y / p.w << ' ' << p.z / p.w << ' ' << p.w;
        }
    }
    std::cout << "\t1";
    const auto net = fit.Support();
    for (const auto p : net.controls_) {
        std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
    }
    const auto& result = fit.Incidence();
    const auto  loops  = result.FaceLoops(0).value();
    std::cout << ' ' << loops.size() << ' ' << n;
    for (const auto& [id, forward] : std::get<0>(loops.front())) {
        std::cout << ' ' << (forward ? 1 : -1) * int(result.Edges().Ids()[id] + 1);
    }
    ReportTrims(fit);
}

/**
 * @brief Exercises convex, concave, rational and cubic rims on signed coordinate planes.
 * @param i Deterministic case.
 * @param dump Emit one row for the single-face SMLib oracle.
 * @param tilted Rotate the sketch off the coordinate planes.
 */
void SweepCase(unsigned i, bool dump, bool tilted) {
    const double w = 2. + (i % 137) / 16., h = 1. + (i % 83) / 8., z = 1. + (i % 61) / 16.;
    const UV     a{0, 0}, b{w, 0}, c{w, h}, d{0, h}, e{.5 * w, .5 * h};
    SketchChain  profile{
        PlanarLine{a, b},
        PlanarLine{b, c}
    };
    switch (i % 5) {
    case 0: profile.emplace_back(PlanarLine{c, d}); break;
    case 1:
        profile.emplace_back(PlanarLine{c, e});
        profile.emplace_back(PlanarLine{e, d});
        break;
    case 2:
        profile.emplace_back(ConicSegment{
            c, UV{.5 * w, 2. * h},
             d, .5
        });
        break;
    case 3:
        profile.emplace_back(PlanarCubic{
            c, UV{.75 * w, h * 1.5},
             UV{.25 * w, h * 1.5},
             d
        });
        break;
    default: profile.emplace_back(PlanarLine{c, a}); break;
    }
    if (i % 5 != 4) {
        profile.emplace_back(PlanarLine{d, a});
    }
    const std::array axes{Point(1, 0, 0), Point(0, 1, 0), Point(0, 0, 1)};
    PlaneForm        frame{
        Point(double(i % 37) - 18., double(i % 41) - 20., double(i % 67) - 33.),
        axes[i % 3],
        (i % 2 ? 1. : -1.) * axes[(i + 1) % 3]};
    if (tilted) {
        frame.dv_ = .6 * frame.dv_ + .8 * axes[(i + 2) % 3];
    }
    const auto         sweep  = Kernel::ExtrudeSheet(frame, std::array{profile}, 0., z).value();
    const auto&        top    = sweep.Incidence();
    const auto         normal = glm::cross(frame.du_, frame.dv_);
    const auto         height = i % 7 < 3 ? 0. : z;
    std::vector<Index> ids;
    for (Index id = 0; id < top.Edges().Ids().size(); ++id) {
        if (top.EdgeUses(id)->size() != 1) {
            continue;
        }
        const auto p = sweep.EdgeCurve(id)->Point(.5).value();
        if (std::abs(glm::dot(p - frame.origin_, normal) - height) < 1.e-10) {
            ids.push_back(id);
        }
    }
    Check(ids.size() == profile.size());
    std::mt19937 random(137 + i);
    std::shuffle(ids.begin(), ids.end(), random);
    Picks at;
    for (const auto id : ids) {
        at.push_back(sweep.EdgeCurve(id)->Point(.5).value());
    }
    at.push_back(at[0]);
    PlanarHistory step;
    const auto    fit = Kernel::PatchEdges(sweep, at, &step);
    Check(bool(fit));
    Inspect(*fit, step, PlanarHistory::generated_, ids);
    for (std::size_t k = 0; k < step.edges_.size(); ++k) {
        const auto original = sweep.EdgeCurve(step.edges_[k]).value();
        Check(std::ranges::equal(
            original.Controls(), fit->Edges()[fit->Incidence().Edges().Ids()[k]].Controls()));
    }
    if (dump) {
        Report(sweep, ids, *fit);
    }
}

/**
 * @brief Rejects incomplete, branched, disconnected, nonplanar and out-of-budget selections.
 */
void Reject() {
    const auto  box = Kernel::Hold(Box({4, 3, 2})).value();
    const Picks top{
        {2,   0, 2},
        {4, 1.5, 2},
        {2,   3, 2},
        {0, 1.5, 2}
    };
    const Picks lower{
        {2,   0, 0},
        {4, 1.5, 0},
        {2,   3, 0},
        {0, 1.5, 0}
    };
    const auto    face = SheetView(box).Pick(std::array{Point(2, 1.5, 2)}, false).value()[0];
    const auto    open = Kernel::RemoveFaces(box, std::array{face}).value();
    PlanarHistory step{{73}, {59}};
    const auto    unchanged = [&] {
        Check(step.faces_ == std::vector<Index>{73} && step.edges_ == std::vector<Index>{59});
    };
    const auto reject = [&](const Picks& at) {
        Check(!Kernel::PatchEdges(box, at, &step));
        unchanged();
    };
    reject({});
    reject({top[0], top[1], top[2]});
    reject(Picks(10001, top[0]));
    Picks both = top;
    both.insert(both.end(), lower.begin(), lower.end());
    reject(both);
    reject({top[0], top[1], top[2], top[3], Point(0, 0, 1)});
    reject({top[0], top[1], Point(4, 3, 1), lower[2], lower[3], Point(0, 0, 1)});
    reject({top[0], top[1], top[2], Point(99.)});
    reject({top[0], top[1], top[2], Point(std::numeric_limits<double>::quiet_NaN())});
    for (const auto t : {0., 1.e-10, 1.001, std::numeric_limits<double>::infinity()}) {
        Check(!Kernel::PatchEdgesOnFace(open, top, box, face, t, &step));
    }
    Check(!Kernel::PatchEdgesOnFace(open, lower, box, face, 1.e-6, &step));
    Check(!Kernel::PatchEdgesOnFace(open, top, box, 6, 1.e-6, &step));
    Check(!Kernel::PatchEdgesOnFace(open, top, box, (face + 1) % 6, 1.e-6, &step));
    Check(!Kernel::PatchEdgesOnFace(open, Picks(4097, top[0]), box, face, 1.e-6, &step));
    const auto inset = Kernel::Hold(Box({6, 5, 2}, {-1, -1, 0})).value();
    Check(!Kernel::PatchEdgesOnFace(open, top, inset, face, 1.e-6, &step));
    unchanged();
    auto far = top;
    far[0].z += 1.e-5;
    Check(!Kernel::PatchEdgesOnFace(open, far, box, face, 1.e-6, &step));
    unchanged();
    Check(bool(Kernel::PatchEdgesOnFace(open, far, box, face, 1.e-4)));
    const SketchChain profile{
        PlanarLine{UV(0, 0), UV(4, 0)},
        PlanarLine{UV(4, 0), UV(4, 3)},
        PlanarLine{UV(4, 3), UV(0, 3)},
        PlanarLine{UV(0, 3), UV(0, 0)}
    };
    const auto swept = Kernel::ExtrudeSheet({}, std::array{profile}, 0., 2.).value();
    Check(!Kernel::PatchEdgesOnFace(swept, both, box, face, 1.e-6, &step));
    unchanged();
    auto uneven    = top;
    uneven[0].x    = .371;
    const auto cap = Kernel::PatchEdgesOnFace(swept, uneven, box, face, 1.e-9);
    Check(cap && std::abs(cap->Properties(0)->first - 12.) < 1.e-10);
    const auto round =
        Kernel::ExtrudeSheet(
            {},
            std::array{SketchChain{CircularArc{UV(0, 0), 2., 0., 2. * std::numbers::pi}}},
            0.,
            2.)
            .value();
    const auto disk = Kernel::PatchEdges(
        round,
        Picks{
            {0,  2, 2},
            {0, -2, 2}
    });
    Check(disk && std::abs(disk->Properties(0)->first - 4. * std::numbers::pi) < 1.e-8);
    Check(!Kernel::PatchEdgesOnFace(box, top, box, face, 1.e-6, &step));
    unchanged();
    const auto interrupt = [&](const auto& build) {
        const auto counter = CancelToken::AfterPolls(UINT64_MAX);
        {
            const WorkScope scope(counter);
            Check(bool(build(nullptr)));
        }
        const auto count = counter.Polls().value();
        Check(count > 2);
        for (std::uint64_t i = 1; i <= count; ++i) {
            const auto      token = CancelToken::AfterPolls(i);
            const WorkScope scope(token);
            Check(!build(&step) && token.Polls() == i);
            unchanged();
        }
        Check(bool(build(nullptr)));
    };
    interrupt([&](PlanarHistory* h) { return Kernel::PatchEdges(box, top, h); });
    interrupt(
        [&](PlanarHistory* h) { return Kernel::PatchEdgesOnFace(open, top, box, face, 1.e-6, h); });
    interrupt([&](PlanarHistory* h) { return Kernel::PatchEdges(swept, top, h); });
    interrupt([&](PlanarHistory* h) {
        return Kernel::PatchEdgesOnFace(swept, top, box, face, 1.e-6, h);
    });
}

/**
 * @brief Times successful edits on the same regular prism without fixture or rendering cost.
 * @param sides Number of selected edges and free edge picks.
 */
void Timing(unsigned sides) {
    Region base;
    for (unsigned k = 0; k < sides; ++k) {
        const double a = 2. * std::numbers::pi * k / sides;
        base.outer_.emplace_back(10. * std::cos(a), 10. * std::sin(a));
    }
    const auto prism = Kernel::Hold(Extrude(base, 3.)).value();
    const auto face  = SheetView(prism).Pick(std::array{Point(0, 0, 3)}, false).value()[0];
    const auto open  = Kernel::RemoveFaces(prism, std::array{face}).value();
    Picks      at;
    for (unsigned k = 0; k < sides; ++k) {
        at.emplace_back(.37 * base.outer_[k] + .63 * base.outer_[(k + 1) % sides], 3.);
    }
    const double area    = 50. * sides * std::sin(2. * std::numbers::pi / sides);
    const auto   measure = [&](const auto& build) {
        const auto warm = build();
        Check(warm && std::abs(warm->Properties(0)->first - area) < 1.e-8);
        std::array<double, 9> times;
        const auto            repeats = std::max(1u, 1024 / sides);
        for (auto& duration : times) {
            const auto start = std::chrono::steady_clock::now();
            for (unsigned i = 0; i < repeats; ++i) {
                const auto result = build();
                Check(result && result->Edges().size() == sides);
            }
            duration =
                std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start)
                    .count() /
                repeats;
        }
        std::sort(times.begin(), times.end());
        return times[times.size() / 2];
    };
    const double fit = measure([&] { return Kernel::PatchEdges(open, at); });
    const double cap =
        measure([&] { return Kernel::PatchEdgesOnFace(open, at, prism, face, 1.e-8); });
    std::cout << sides << ' ' << fit << ' ' << cap << '\n';
}
}

/**
 * @brief Runs both suites or serializes fixtures for one independent reference.
 * @param argc Argument count.
 * @param argv Optional mode and case count.
 * @return Zero on success.
 */
int main(int argc, char** argv) {
    const std::string_view mode  = argc > 1 ? argv[1] : "--smoke";
    const unsigned         count = argc > 2 ? std::stoul(argv[2]) : 120;
    std::cout << std::setprecision(17);
    if (mode == "--replay") {
        std::cin.tie(nullptr);
        Replay();
        return 0;
    }
    Reject();
    if (mode == "--time") {
        for (unsigned sides : {4u, 32u, 128u, 512u}) {
            Timing(sides);
        }
        return 0;
    }
    for (unsigned i = 0; i < count; ++i) {
        try {
            if (mode != "--smlib" && mode != "--tilted") {
                BoxCase(i, mode);
            }
            if (mode == "--smlib" || mode == "--tilted" || mode == "--smoke") {
                SweepCase(i, mode != "--smoke", mode == "--tilted");
            }
        } catch (const std::exception& error) {
            std::cerr << "case " << i << " " << error.what() << '\n';
            return 1;
        }
    }
    if (mode == "--smoke") {
        std::cout << "edge patches passed " << count << " boxes and " << count << " sweeps\n";
    }
}
