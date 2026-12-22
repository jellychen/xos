/**
 * @file solid-division-test.cc
 * @brief Compares tagged box partitions with SMLib and checks component histories.
 */

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <SmAttribute.h>
#include <SmAxis2Placement.h>
#include <SmBrep.h>
#include <SmEdge.h>
#include <SmFace.h>
#include <SmMerge.h>
#include <SmPlane.h>
#include <SmPrimitiveCreation.h>
#include <SmVertex.h>
#else
#include <solid/solid.h>
#endif

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string_view>
#include <vector>

namespace {

using Clock   = std::chrono::steady_clock;
using Point   = std::array<double, 3>;
using Corners = std::vector<Point>;
using Entries = std::vector<std::pair<unsigned, Corners>>;

/**
 * @brief Keeps geometric checks active in release builds.
 * @param valid Required invariant.
 * @param label Failure message.
 */
void Check(bool valid, const char* label) {
    if (!valid) {
        std::cerr << label << '\n';
        std::exit(1);
    }
}

/**
 * @brief Encodes an original box entity independently of either kernel's numbering.
 * @param points Original box corners incident to the entity.
 * @param offset Minimum world corner.
 * @return Bit mask of occupied octants relative to the box midpoint.
 */
unsigned Label(const Corners& points, const Point& offset) {
    unsigned mask = 0;
    for (const auto& p : points) {
        mask |= 1u << ((p[0] > offset[0]) + 2 * (p[1] > offset[1]) + 4 * (p[2] > offset[2]));
    }
    return mask;
}

/**
 * @brief Computes the expected face and edge incidence from the twelve analytic box edges.
 * @param size Positive side lengths.
 * @param origin Point on the cutting plane.
 * @param u First plane axis.
 * @param v Second plane axis.
 * @param front Keep positive signed distances.
 * @return Labeled faces followed by labeled edges, with zero reserved for new entities.
 */
std::array<Entries, 2>
Expected(const Point& size, const Point& origin, const Point& u, const Point& v, bool front) {
    std::array<Point, 8>  points{};
    std::array<double, 8> distances{};
    for (unsigned i = 0; i < 8; ++i) {
        for (unsigned j = 0; j < 3; ++j) {
            const auto a = (j + 1) % 3, b = (j + 2) % 3;
            points[i][j] = i & (1u << j) ? size[j] : 0.;
            distances[i] += (points[i][j] - origin[j]) * (u[a] * v[b] - u[b] * v[a]);
        }
        if (!front) {
            distances[i] *= -1.;
        }
        Check(distances[i] != 0., "ambiguous analytic corner");
    }

    std::array<Entries, 2> result;
    auto& [faces, edges] = result;
    Corners                           cap;
    std::array<Corners, 6>            sections;
    constexpr std::array<unsigned, 6> kMasks{0x55, 0xaa, 0x33, 0xcc, 0x0f, 0xf0};
    for (unsigned i = 0; i < 8; ++i) {
        for (unsigned axis = 0; axis < 3; ++axis) {
            const auto j = i | (1u << axis);
            if (i == j || (distances[i] < 0. && distances[j] < 0.)) {
                continue;
            }
            const unsigned label = (1u << i) | (1u << j);
            Corners        ends{points[i], points[j]};
            if ((distances[i] < 0.) != (distances[j] < 0.)) {
                auto hit  = points[i];
                hit[axis] = size[axis] * distances[i] / (distances[i] - distances[j]);
                ends[distances[i] < 0. ? 0 : 1] = hit;
                cap.push_back(hit);
                for (unsigned side = 0; side < 6; ++side) {
                    if ((label & kMasks[side]) == label) {
                        sections[side].push_back(hit);
                    }
                }
            }
            edges.emplace_back(label, std::move(ends));
        }
    }
    faces.emplace_back(0, std::move(cap));
    for (unsigned side = 0; side < 6; ++side) {
        auto& corners = sections[side];
        if (!corners.empty()) {
            Check(corners.size() == 2, "analytic seam");
            edges.emplace_back(0, corners);
        }
        for (unsigned i = 0; i < 8; ++i) {
            if ((kMasks[side] & (1u << i)) && distances[i] > 0.) {
                corners.push_back(points[i]);
            }
        }
        if (!corners.empty()) {
            faces.emplace_back(kMasks[side], std::move(corners));
        }
    }
    return result;
}

/**
 * @brief Compares all incidence sets on a dyadic grid without requiring matching IDs.
 * @param entries Output entities grouped by source label.
 * @param expected Independent analytic entities for the same half.
 * @param emit Write the canonical records to standard output.
 * @param offset Translation applied to analytic coordinates.
 */
void Report(Entries& entries, Entries& expected, bool emit, const Point& offset) {
    for (auto& entry : expected) {
        for (auto& point : entry.second) {
            for (unsigned j = 0; j < 3; ++j) {
                point[j] += offset[j];
            }
        }
    }
    Check(entries.size() == expected.size(), "entity count");
    const auto gridPoint = [](Point p) {
        for (double& x : p) {
            const auto grid = std::round(x * 4096.);
            Check(std::abs(x * 4096. - grid) < 1.e-6, "off-grid corner");
            x = grid;
        }
        return p;
    };
    const auto order = [&](Entries& list) {
        for (auto& entry : list) {
            auto& points = entry.second;

            std::ranges::sort(points, {}, gridPoint);
        }
        std::sort(list.begin(), list.end(), [&](const auto& a, const auto& b) {
            if (a.first != b.first) {
                return a.first < b.first;
            }
            return std::ranges::lexicographical_compare(
                a.second, b.second, {}, gridPoint, gridPoint);
        });
    };
    order(entries);
    order(expected);
    for (std::size_t i = 0; i < entries.size(); ++i) {
        Check(
            entries[i].first == expected[i].first &&
                std::ranges::equal(entries[i].second, expected[i].second, {}, gridPoint, gridPoint),
            "analytic entity mismatch");
    }
    if (emit) {
        for (const auto& [label, points] : entries) {
            std::cout << ' ' << label;
            for (const auto& p : points) {
                for (double x : p) {
                    std::cout << ',' << std::bit_cast<std::uint64_t>(x);
                }
            }
        }
        std::cout << '\n';
    }
}

#ifdef TS_REFERENCE_SMLIB

constexpr unsigned kAttribute = 990083;

/**
 * @brief Collects a face or edge vertex set in world coordinates.
 * @param entity Borrowed SMLib entity.
 * @return Unordered corner list.
 */
Corners Vertices(auto* entity) {
    SmTArray<SmVertex*> vertices;
    entity->GetVertices(vertices);
    Corners result;
    for (unsigned i = 0; i < vertices.GetSize(); ++i) {
        const auto p = vertices[i]->GetPoint();
        result.push_back({p.x, p.y, p.z});
    }
    return result;
}

/**
 * @brief Cuts two fresh operands with opposite tool orientations, as in SolidCore.
 * @param size Positive box dimensions.
 * @param origin Cutting plane origin.
 * @param u First plane axis.
 * @param v Second plane axis.
 * @param emit Emit comparison records.
 * @param offset Optional common translation of the box and tool.
 * @return Time in the slicing calls, excluding operand creation, checks and output.
 */
Clock::duration Compare(
    const Point& size,
    const Point& origin,
    const Point& u,
    const Point& v,
    bool         emit,
    const Point& offset = {}) {
    Clock::duration elapsed{};
    SmContext       context;
    for (const bool front : {false, true}) {
        std::unique_ptr<SmBrep> body(new (context) SmBrep());
        SmPrimitiveCreation     create(body->GetInfiniteRegion());
        SmAxis2Placement        placement(offset[0], offset[1], offset[2], 1., 0., 0., 0., 1., 0.);
        create.CreateBox(size[0], size[1], size[2], placement);
        SmTArray<SmFace*> faces;
        SmTArray<SmEdge*> edges;
        body->GetFaces(faces);
        body->GetEdges(edges);
        auto tag = [&](auto& list) {
            for (unsigned i = 0; i < list.GetSize(); ++i) {
                list[i]->AddAttribute(new (context) SmLongAttribute(
                    kAttribute, Label(Vertices(list[i]), offset), SM_AB_COPY));
            }
        };
        tag(faces);
        tag(edges);
        auto*            sheet = new (context) SmBrep();
        const auto&      a     = front ? u : v;
        const auto&      b     = front ? v : u;
        SmAxis2Placement axes(
            offset[0] + origin[0],
            offset[1] + origin[1],
            offset[2] + origin[2],
            a[0],
            a[1],
            a[2],
            b[0],
            b[1],
            b[2]);
        SmPlane* plane = nullptr;
        SmFace*  face  = nullptr;
        Check(
            SmPlane::CreateCanonical(context, axes, plane) == SM_SUCCESS &&
                sheet->CreateFaceFromSurface(plane, SmExtent2d(-64., -64., 64., 64.), face) ==
                    SM_SUCCESS,
            "sheet");
        SmMergeOptions options(false, false, false, false, false);
        SmMerge        merge(context, body.get(), sheet, body->GetTolerance(), 0., &options);
        SmBrep*        out    = nullptr;
        const auto     start  = Clock::now();
        const auto     status = merge.NonManifoldBoolean(SM_BO_SLICE, out);
        elapsed += Clock::now() - start;
        Check(status == SM_SUCCESS && out == body.get() && out->IsManifoldSolid(), "SMLib slice");
        SmTArray<SmFace*> resultFaces;
        SmTArray<SmEdge*> resultEdges;
        out->GetFaces(resultFaces);
        out->GetEdges(resultEdges);
        auto collect = [](auto& list) {
            Entries entries;
            for (unsigned i = 0; i < list.GetSize(); ++i) {
                auto* attr = list[i]->FindAttribute(kAttribute);
                entries.emplace_back(attr ? *attr->GetLongElementsAddress() : 0, Vertices(list[i]));
            }
            return entries;
        };
        auto f        = collect(resultFaces);
        auto e        = collect(resultEdges);
        auto expected = Expected(size, origin, u, v, front);
        Report(f, expected[0], emit, offset);
        Report(e, expected[1], emit, offset);
    }
    return elapsed;
}
#else

using namespace XOS::TS::Solid;
using Vector = glm::dvec3;
constexpr Vector kX{1., 0., 0.}, kY{0., 1., 0.}, kZ{0., 0., 1.};

/**
 * @brief Converts a coordinate triple to a model vector.
 * @param p Input triple.
 * @return Model vector.
 */
Vector Position(const Point& p) {
    return {p[0], p[1], p[2]};
}

/**
 * @brief Collects incident vertices by local face or edge index.
 * @param body Owning solid.
 * @param i Entity index.
 * @param face Selects face numbering.
 * @return Unordered corner list.
 */
Corners Vertices(const Body& body, std::size_t i, bool face) {
    Corners     result;
    const auto& shell = body.Shell();
    auto        add   = [&](const EdgeUse& use) {
        const auto p = shell.vertices_[use.vertex_];
        result.push_back({p.x, p.y, p.z});
    };
    if (face) {
        for (const auto& use : body.FaceEdges(i)) {
            add(use);
        }
    } else {
        const auto edge = shell.edges_.at(i);
        add(shell.uses_[edge.x]);
        add(shell.uses_[edge.y]);
    }
    return result;
}

/**
 * @brief Validates every piece before inspecting the ancestry arrays.
 * @param source Operand before the cut.
 * @param record Result under test.
 * @param count Number of expected connected solids.
 */
void Inspect(const Body& source, const std::optional<BodyDivision>& record, std::size_t count) {
    Check(
        record && &record->source_.Shell() == &source.Shell() && record->pieces_.size() == count &&
            record->Separated() == (count > 1),
        "division count or source");
    double volume = 0.;
    for (const auto& piece : record->pieces_) {
        Check(piece.body_.Check() && piece.body_.Shell().IsClosedManifold(), "invalid component");
        volume += piece.body_.Volume();
        for (bool face : {true, false}) {
            const auto& ids    = face ? piece.faces_ : piece.edges_;
            const auto  counts = piece.body_.Counts();
            Check(ids.size() == (face ? counts.faces_ : counts.edges_), "map size");
            for (std::size_t i = 0; i < ids.size(); ++i) {
                if (count == 1) {
                    Check(
                        ids[i] == i && &piece.body_.Shell() == &source.Shell() &&
                            piece.side_ == PieceSide::WHOLE,
                        "miss lost source");
                }
                Check(
                    !ids[i] || *ids[i] < (face ? source.Counts().faces_ : source.Counts().edges_),
                    "bad parent");
            }
        }
    }
    Check(std::abs(volume - source.Volume()) <= 1.e-10 * source.Volume(), "volume");
}

/**
 * @brief Verifies ordered tags and independent analytic half volumes.
 * @param size Positive box dimensions.
 * @param origin Cutting plane origin.
 * @param u First plane axis.
 * @param v Second plane axis.
 * @param emit Emit comparison records.
 * @param offset Optional common translation of the box and tool.
 * @return Time in the slicing calls, excluding operand creation, checks and output.
 */
Clock::duration Compare(
    const Point& size,
    const Point& origin,
    const Point& u,
    const Point& v,
    bool         emit,
    const Point& offset = {}) {
    const auto      source = Box(Position(size), Position(offset));
    const SplitTool tool = PlaneForm{Position(origin) + Position(offset), Position(u), Position(v)};
    const auto      start   = Clock::now();
    const auto      result  = DivideBody(source, tool);
    const auto      elapsed = Clock::now() - start;
    Inspect(source, result, 2);
    const auto normal   = glm::cross(Position(u), Position(v));
    const auto absolute = glm::abs(normal);
    const int  axis     = absolute.x > .5 ? 0 : absolute.y > .5 ? 1 : 2;
    auto       middle   = Position(size) * .5;
    middle[axis]        = 0.;
    double ratio        = glm::dot(normal, Position(origin) - middle) / (normal[axis] * size[axis]);
    if (absolute.x == absolute.y && absolute.y == absolute.z) {
        /*
         * Inclusion-exclusion of translated tetrahedra under x + y + z = level.
         */
        double volume = 0.;
        for (unsigned mask = 0; mask < 8; ++mask) {
            double t = origin[0];
            for (unsigned j = 0; j < 3; ++j) {
                if (mask & (1u << j)) {
                    t -= size[j];
                }
            }
            if (t > 0.) {
                volume += (std::popcount(mask) % 2 ? -1. : 1.) * t * t * t / 6.;
            }
        }
        ratio = volume / source.Volume();
    }
    for (const auto& piece : result->pieces_) {
        const bool front = &piece != result->pieces_.data();
        Check(piece.side_ == (front ? PieceSide::FRONT : PieceSide::BACK), "side");
        const double fraction = (front == (normal[axis] > 0.)) ? 1. - ratio : ratio;
        Check(std::abs(piece.body_.Volume() - source.Volume() * fraction) < 1.e-9, "half volume");
        auto expected = Expected(size, origin, u, v, front);
        for (bool face : {true, false}) {
            const auto& ids = face ? piece.faces_ : piece.edges_;
            Entries     entries;
            for (std::size_t i = 0; i < ids.size(); ++i) {
                const auto label = ids[i] ? Label(Vertices(source, *ids[i], face), offset) : 0;
                entries.emplace_back(label, Vertices(piece.body_, i, face));
            }
            Report(entries, expected[face ? 0 : 1], emit, offset);
        }
    }
    return elapsed;
}

/**
 * @brief Covers tangent and missed tools, coincident edges, disconnected parts and curved rims.
 */
void SpecialCases() {
    const auto cube = Box(Vector(8.));
    for (double x : {-1., 0., 8., 9.}) {
        const PlaneForm plane{x * kX, kY, kZ};
        Inspect(cube, DivideBody(cube, plane), 1);
        Check(!SplitBody(cube, plane), "miss in geometry-only API");
    }
    Check(!DivideBody(cube, PlaneForm{{}, kY, kY}), "invalid plane");
    Inspect(cube, DivideBody(cube, PlaneForm{{}, kX + kY, kZ}), 2);
    const Region sheet{
        {{-1., -1.}, {9., -1.}, {9., 9.}, {-1., 9.}},
        {},
        {4. * kZ, kX, kY}
    };
    Inspect(cube, DivideBodyBySheet(cube, sheet), 2);
    const auto tool = Extrude(sheet, 1.);
    Inspect(cube, DivideBodyByFaces(cube, tool, 0), 2);
    Inspect(cube, DivideBody(cube, SplitFaceTool{tool, 0}), 2);
    auto hole   = sheet;
    hole.holes_ = {
        {{1., 1.}, {1., 2.}, {2., 2.}, {2., 1.}}
    };
    Check(!DivideBodyBySheet(cube, hole), "uncovered cap");
    const auto fork = Extrude(
        Region{
            {{0., 0.}, {8., 0.}, {8., 6.}, {6., 6.}, {6., 2.}, {2., 2.}, {2., 6.}, {0., 6.}},
            {},
            {}
    },
        3.);
    for (double y : {2., 4.}) {
        Inspect(fork, DivideBody(fork, PlaneForm{y * kY, kZ, kX}), 3);
    }
    for (const auto& source : {Cylinder(4., 8.), Frustum(4., 2., 8.), Tube(4., 1., 8.)}) {
        Inspect(source, DivideBody(source, PlaneForm{8. * kZ, kX, kY}), 1);
        Check(!DivideBody(source, PlaneForm{3. * kZ, kX + kZ, kY}), "inclined round cut");
        for (double sign : {1., -1.}) {
            const auto result = DivideBody(source, PlaneForm{3. * kZ, sign * kX, kY});
            Inspect(source, result, 2);
            for (const auto& piece : result->pieces_) {
                const bool upper = (piece.side_ == PieceSide::FRONT) == (sign > 0.);
                Check(
                    !piece.faces_[upper ? 0 : 1] &&
                        piece.faces_[upper ? 1 : 0] == (upper ? 1u : 0u),
                    "cap parent");
                const auto rims =
                    std::count(piece.edges_.begin(), piece.edges_.end(), std::nullopt);
                Check(rims == (piece.faces_.size() == 6 ? 4 : 2), "new rim count");
                for (std::size_t i = 0; i < piece.edges_.size(); ++i) {
                    const auto ends = Vertices(piece.body_, i, false);
                    if (!piece.edges_[i]) {
                        Check(ends[0][2] == 3. && ends[1][2] == 3., "new rim height");
                        continue;
                    }
                    const auto original = Vertices(source, *piece.edges_[i], false);
                    Check(
                        std::find(original.begin(), original.end(), ends[0]) != original.end() ||
                            std::find(original.begin(), original.end(), ends[1]) != original.end(),
                        "wrong rim or generator");
                }
            }
        }
    }
}

#endif

}

/**
 * @brief Exercises all principal axes, reversed normals and varying dimensions.
 * @param argc Number of command line arguments.
 * @param argv Optional sample selector or --time for the complete workload.
 * @return Zero when all checks pass.
 */
int main(int argc, char** argv) {
    const std::string_view mode   = argc == 2 ? argv[1] : "";
    const bool             timing = mode == "--time";
    const bool             all    = argc == 1 || timing;
    Clock::duration        elapsed{};
    const bool             emit    = mode == "--emit";
    const bool             holdout = mode == "--holdout", oblique = mode == "--oblique";
    const bool             diagonal   = mode == "--diagonal";
    const bool             translated = mode == "--translated";
    Check(
        all || (argc == 2 && (emit || holdout || oblique || diagonal || translated)),
        "unknown comparison mode");
    if (all || emit) {
        for (unsigned i = 0; i < 1024; ++i) {
            const Point size{8. + (i % 17), 6. + (i / 17 % 11), 4. + (i / 187)};
            Point       origin{}, u{}, v{};
            const auto  axis  = i % 3;
            origin[axis]      = size[axis] * (1. + i % 15) / 16.;
            u[(axis + 1) % 3] = i % 2 ? -1. : 1.;
            v[(axis + 2) % 3] = 1.;
            elapsed += Compare(size, origin, u, v, emit);
        }
    }
    for (const bool tilted : {false, true}) {
        if (!all && !(tilted ? oblique : holdout)) {
            continue;
        }
        std::uint32_t state = tilted ? 732469 : 273109;
        const auto    next  = [&]() {
            state = state * 1664525u + 1013904223u;
            return state >> 8;
        };
        for (unsigned i = 0; i < 2048; ++i) {
            Point size{}, origin{}, u{}, v{};
            for (auto& length : size) {
                length = 9. + (next() % 241) / 16.;
            }
            const auto   axis = next() % 3;
            const double sign = next() % 2 ? 1. : -1.;
            origin[axis]      = size[axis] * (24. + next() % 17) / 64.;
            u[(axis + 1) % 3] = sign;
            if (tilted) {
                u[axis] = (next() % 2 ? 1. : -1.) / 8.;
            }
            v[(axis + 2) % 3] = 1.;
            elapsed += Compare(size, origin, u, v, !all);
        }
    }
    if (all || diagonal) {
        for (unsigned i = 0; i < 2048; ++i) {
            const Point  size{6. + (i % 31) * .25, 7. + (i / 31 % 19) * .5, 8. + (i / 589) * 2.};
            const auto   sum   = size[0] + size[1] + size[2];
            const auto   level = .125 + .25 * ((i * 97 + 29) % static_cast<unsigned>(sum * 4.));
            const double sign  = i % 2 ? 1. : -1.;
            elapsed += Compare(size, {level, 0., 0.}, {sign, -sign, 0.}, {1., 1., -2.}, diagonal);
        }
    }
    if (all || translated) {
        for (unsigned i = 0; i < 2048; ++i) {
            const Point size{8. + (i % 37) * .25, 11. + (i / 37 % 19) * .5, 9. + (i / 703) * 2.};
            const Point offset{
                (int(i % 71) - 35) * .5, (int(i % 43) - 21) * .25, (int(i % 53) - 26) * .5};
            const auto axis = i % 3;
            Point      origin{}, u{}, v{};
            origin[axis]      = size[axis] * (25. + i % 13) / 64.;
            u[(axis + 1) % 3] = i % 2 ? 1. : -1.;
            u[axis]           = i % 4 < 2 ? .0625 : -.0625;
            v[(axis + 2) % 3] = 1.;
            elapsed += Compare(size, origin, u, v, translated, offset);
        }
    }
#ifndef TS_REFERENCE_SMLIB
    if (all || emit) {
        SpecialCases();
    }
#endif
    if (timing) {
        std::cout << std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count() << '\n';
    } else if (argc == 1) {
        std::cout << "9216 partitions passed\n";
    }
}
