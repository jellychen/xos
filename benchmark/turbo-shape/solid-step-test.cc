/**
 * @file solid-step-test.cc
 * @brief Checks STEP solid exchange, geometric validity, editing and transactional rejection.
 */

#include <solid/solid.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <limits>
#include <map>
#include <numbers>
#include <stdexcept>
#include <string>
#include <string_view>
#include <glm/geometric.hpp>

namespace {
using namespace XOS::TS::Solid;
using View  = std::string_view;
using Point = glm::dvec3;

/**
 * @brief Enforces invariants with assertions disabled.
 * @param valid Required condition.
 * @param message Failure diagnostic.
 * @throws std::runtime_error When the condition is false.
 */
void Check(bool valid, const char* message) {
    if (!valid) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Substitutes one exact field in a controlled fixture.
 * @param input Complete document.
 * @param from Original token sequence.
 * @param to Replacement token sequence.
 * @return New document with one edit.
 */
std::string Replace(std::string input, View from, View to) {
    const auto pos = input.find(from);
    Check(pos != input.npos, "missing fixture token");
    input.replace(pos, from.size(), to);
    return input;
}

/**
 * @brief Places an entity before the end of the data section.
 * @param input Existing fixture.
 * @param extra One or more terminated records.
 * @return Updated fixture.
 */
std::string Append(std::string input, View extra) {
    input.insert(input.rfind("ENDSEC;"), extra);
    return input;
}

/**
 * @brief Encodes one validated solid.
 * @param body Complete source snapshot.
 * @return Part 21 text.
 */
std::string Encode(const Body& body) {
    std::string bytes;
    Check(SaveGeometry(body, GeometryFormat::STEP, bytes), "encode STEP solid");
    return bytes;
}

/**
 * @brief Requires an owned, renderable, correctly measured single body.
 * @param bytes Part 21 text.
 * @param volume Expected volume in cubic millimeters.
 * @return The accepted body.
 */
Body Decode(View bytes, double volume) {
    const auto data = LoadGeometry(bytes);
    Check(data && data.format_ == GeometryFormat::STEP && data.bodies_.size() == 1, "single root");
    const auto& body = data.bodies_[0];
    Check(body && body.Shell().IsClosedManifold() && body.Triangulate(), "solid validity");
    Check(std::abs(body.Volume() - volume) <= 1e-10 * volume, "volume");
    const auto& shell = body.Shell();
    for (const auto& use : shell.uses_) {
        const auto& plane = shell.faces_[shell.loops_[use.loop_].face_].plane_;
        const auto  p     = plane.origin_ + use.uv_.x * plane.du_ + use.uv_.y * plane.dv_;
        Check(glm::length(p - shell.vertices_[use.vertex_]) < 1e-10, "reconstructed pcurve");
    }
    return body;
}

/**
 * @brief Requires atomic failure even if a preceding body was valid.
 * @param bytes Corrupted or unsupported input.
 */
void Reject(View bytes) {
    const auto data = LoadGeometry(bytes, GeometryFormat::STEP);
    Check(
        !data && data.assembly_.parts_.empty() && data.bodies_.empty() &&
            data.circular_sheets_.empty() && data.surfaces_.empty() && data.curves_.empty() &&
            data.cloud_.Empty() && data.mesh_.Empty(),
        "partial or invalid read");
}

/**
 * @brief Builds triangular faces without relying on aggregate defaults.
 * @param a First vertex.
 * @param b Second vertex.
 * @param c Third vertex.
 * @return Oriented face.
 */
PlanarFace Triangle(unsigned a, unsigned b, unsigned c) {
    PlanarFace face;
    face.outer_ = {a, b, c};
    return face;
}

/**
 * @brief Validates non-prism solids, shell faults and intersecting closed geometry.
 */
void Shells() {
    const std::array<Point, 4> points{
        Point{},
        Point{3, 0, 0},
        Point{0, 4, 0},
        Point{0, 0, 5}
    };
    std::vector<PlanarFace> faces{
        Triangle(0, 2, 1), Triangle(0, 1, 3), Triangle(0, 3, 2), Triangle(1, 2, 3)};
    const auto tetra = Body::FromFaces(points, faces);
    Check(
        tetra && !tetra.IsExtrusion() && !tetra.SketchFace() && tetra.Volume() == 10.,
        "tetrahedron");
    const auto imported = Decode(Encode(tetra), 10.);
    Check(
        imported.Centroid() == Point(.75, 1., 1.25) && imported.Triangles().size() == 4,
        "centroid");
    Check(imported.WithHeight(1.).Status() == BodyStatus::NOT_EXTRUSION, "false prism");
    Check(!Body::FromFaces(points, std::span(faces).first(3)), "open");
    faces[0].outer_ = {0, 1, 2};
    Check(!Body::FromFaces(points, faces), "face winding");
    faces[0].outer_ = {0, 2, 1, 2};
    Check(!Body::FromFaces(points, faces), "support edge");
    faces[0].outer_ = {0, 2, 8};
    Check(!Body::FromFaces(points, faces), "out of range");
    faces[0].outer_ = {0, 2, 1};
    faces.push_back(faces[0]);
    Check(!Body::FromFaces(points, faces), "multiple edge use");

    std::array<Point, 6> tips{
        Point{-1, -1,  0},
        Point{ 1, -1,  0},
        Point{ 1,  1,  0},
        Point{-1,  1,  0},
        Point{ 0,  0,  3},
        Point{ 0,  0, -1}
    };
    faces.clear();
    for (unsigned i = 0; i < 4; ++i) {
        faces.push_back(Triangle(i, (i + 1) % 4, 4));
        faces.push_back(Triangle((i + 1) % 4, i, 5));
    }
    Check(bool(Body::FromFaces(tips, faces)), "valid double pyramid");
    tips[5] = {2, 0, 1};
    Check(Body::FromFaces(tips, faces).Status() == BodyStatus::INTERSECTION, "face crossing");
    tips[5] = tips[4];
    Check(!Body::FromFaces(tips, faces), "duplicate position pinch");
}

/**
 * @brief Exercises polygon closure, deduplication, wrapper reversal and record order.
 */
void Facets() {
    const std::string tetra =
        "ISO-10303-21;HEADER;FILE_SCHEMA(('CONFIG_CONTROL_DESIGN'));ENDSEC;DATA;"
        "#50=FACETED_BREP('',#51);#51=ORIENTED_CLOSED_SHELL('',*,#52,.T.);"
        "#52=CLOSED_SHELL('',(#31,#32,#33,#34));"
        "#31=FACE('',(#21));#32=FACE('',(#22));#33=FACE('',(#23));"
        "#34=ORIENTED_FACE('',*,#35,.F.);#35=FACE('',(#24));"
        "#21=FACE_BOUND('',#11,.T.);#22=FACE_BOUND('',#12,.F.);"
        "#23=FACE_OUTER_BOUND('',#13,.T.);#24=FACE_OUTER_BOUND('',#14,.T.);"
        "#11=POLY_LOOP('',(#1,#3,#3,#2,#1));#12=POLY_LOOP('',(#1,#4,#2));"
        "#13=POLY_LOOP('',(#1,#4,#3));#14=POLY_LOOP('',(#2,#4,#3));"
        "#1=CARTESIAN_POINT('O''Brien (0)',(0.,0.,0.));#2=CARTESIAN_POINT('',(3.,0.,0.));"
        "#3=CARTESIAN_POINT('',(0.,4.,0.));/* ) (#1 */#4=CARTESIAN_POINT('',(0.,0.,5.));"
        "ENDSEC;END-ISO-10303-21;";
    const auto body = Decode(tetra, 10.);
    Check(body.Shell().edges_.size() == 6, "faceted pairing");
    Reject(Replace(tetra, "#35,.F.", "#35,.T."));
    Reject(Replace(tetra, "#1,#3,#3,#2", "#1,#3,#1,#2"));
    Reject(Replace(tetra, "#51=ORIENTED_CLOSED_SHELL", "#51=ORIENTED_OPEN_SHELL"));
    Reject(Replace(tetra, "#31,#32", "#31,#31"));
    Reject(Replace(tetra, "#35,.F.", "#34,.F."));
    Reject(Replace(tetra, "/* ) (#1 */", "/*"));
    for (std::size_t n = 0; n < tetra.size(); ++n) {
        Reject(View(tetra).substr(0, n));
    }
}

/**
 * @brief Checks millimeters, meters and nested conversion factors without guessing bad units.
 * @param cube Millimeter reference.
 */
void Units(const std::string& cube) {
    const auto meters = Replace(cube, ".MILLI.,.METRE.", "$,.METRE.");
    Check(Decode(meters, 24.e9).Height() == 2000., "meter scaling");
    const auto inches = Append(
        Replace(cube, "(#10,#11,#12)", "(#900,#11,#12)"),
        "#900=(CONVERSION_BASED_UNIT('INCH',#901) LENGTH_UNIT() NAMED_UNIT(*));"
        "#901=LENGTH_MEASURE_WITH_UNIT(LENGTH_MEASURE(25.4),#10);");
    const auto body = Decode(inches, 24. * 25.4 * 25.4 * 25.4);
    Check(std::abs(body.Height() - 50.8) < 1e-12, "inch scaling");
    Reject(Replace(inches, "25.4),#10", "25.4),#900"));
    Reject(Replace(inches, "25.4),#10", "-25.4),#10"));
    Reject(Replace(cube, "(#10,#11,#12)", "(#10,#10,#12)"));
    Reject(Replace(cube, ".MILLI.,.METRE.", ".UNKNOWN.,.METRE."));
}

/**
 * @brief Confirms that 3D edge geometry determines the rebuilt trim even with stale PCURVEs.
 * @param cube Reference box.
 */
void Curves(const std::string& cube) {
    const auto surface = Append(
        Replace(cube, "#16,#33,.T.", "#16,#900,.T."),
        "#900=SURFACE_CURVE('',#33,(#901),.CURVE_3D.);"
        "#901=PCURVE('',#83,#902);#902=DEFINITIONAL_REPRESENTATION('',(#903),#904);"
        "#903=LINE('',#905,#906);#904=PARAMETRIC_REPRESENTATION_CONTEXT('','2');"
        "#905=CARTESIAN_POINT('',(4.,0.));#906=VECTOR('',#907,4.);"
        "#907=DIRECTION('',(-1.,0.));");
    Decode(surface, 24.);
    Decode(Replace(surface, "(4.,0.)", "(4.,20.)"), 24.);
    Decode(Replace(cube, "#16,#33,.T.", "#16,$,.T."), 24.);
    const auto reversed = Replace(
        Replace(cube, "#31=DIRECTION('',(-1.0", "#31=DIRECTION('',(1.0"),
        "#16,#33,.T.",
        "#16,#33,.F.");
    Decode(reversed, 24.);
    Decode(
        Append(
            Replace(cube, "#16,#33,.T.", "#16,#900,.T."),
            "#900=TRIMMED_CURVE('',#33,(#17),(#15),.T.,.CARTESIAN.);"),
        24.);
    Decode(
        Append(Replace(cube, "*,*,#34,.T.", "*,*,#900,.F."), "#900=ORIENTED_EDGE('',*,*,#34,.F.);"),
        24.);
    Reject(Replace(surface, "#900=SURFACE_CURVE('',#33", "#900=SURFACE_CURVE('',#900"));
    Reject(Replace(surface, "#33=LINE('',#17", "#33=LINE('',#21"));
    Reject(Replace(cube, "#16,#33,.T.", "#16,#33,.F."));
    Reject(Replace(cube, "#32=VECTOR('',#31,4.0)", "#32=VECTOR('',#31,0.0)"));
    Reject(Replace(cube, "#89),#83,.F.", "#89),#83,.T."));
    Reject(Replace(cube, "#84,#85,#86", "#85,#84,#86"));
    Reject(Replace(cube, "#83=PLANE", "#83=CYLINDRICAL_SURFACE"));
    Reject(Replace(cube, "#90,#102,#114", "#90,#114"));
    Reject(Replace(cube, "MANIFOLD_SOLID_BREP", "BREP_WITH_VOIDS"));
    Reject(Append(cube, "#151=CLOSED_SHELL('',());"));
    Reject(Append(cube, "#990=OPEN_SHELL('',());"));
    Reject(Append(cube, "#991=MAPPED_ITEM('',#1,#2);"));
}

/**
 * @brief Checks public point order, opposite windings, repeated closure and exact hole area.
 */
void Profiles() {
    const std::vector<std::vector<glm::dvec2>> loops{
        {{0, 0}, {0, 9}, {10, 9}, {10, 0}, {0, 0}},
        {{1, 1}, {5, 1},  {5, 3},  {1, 3}, {1, 1}}
    };
    const auto mesh = TriangulatePlanar(loops);
    Check(
        mesh && mesh.points_.size() == 8 && mesh.triangles_.size() == 8, "standalone planar mesh");
    for (std::size_t i = 0; i < 8; ++i) {
        Check(mesh.points_[i] == loops[i / 4][i % 4], "corner order");
    }
    double area = 0.;
    for (const auto t : mesh.triangles_) {
        const auto a = mesh.points_.at(t.x);
        const auto b = mesh.points_.at(t.y) - a, c = mesh.points_.at(t.z) - a;
        const auto twice = b.x * c.y - b.y * c.x;
        Check(twice > 0., "planar fill direction");
        area += .5 * twice;
    }
    Check(area == 82., "retained opening");
    Region sketch;
    sketch.outer_ = {
        {0, 0},
        {0, 1},
        {1, 1}
    };
    const auto triangle = TriangulatePlanar(sketch);
    Check(triangle && triangle.triangles_[0] == glm::uvec3(0, 2, 1), "clockwise triangle");
    sketch.outer_ = {
        {0, 0},
        {2, 2},
        {0, 2},
        {2, 0}
    };
    const auto invalid = TriangulatePlanar(sketch);
    Check(!invalid && invalid.points_.empty() && invalid.triangles_.empty(), "self crossing");
}

/**
 * @brief Distinguishes combinatorial defects, trim gaps and advisory short edges.
 */
void Inspect() {
    const auto body  = Box({4, 3, 2});
    const auto count = body.Counts();
    Check(
        count.faces_ == 6 && count.vertices_ == 8 && count.edges_ == 12 &&
            body.FaceEdges(0).size() == 4 && body.FaceLoops(0).size() == 1 &&
            body.LoopEdges(0).size() == 4,
        "box adjacency");
    Check(
        !body.EdgeFaces(count.edges_) && !body.EdgeVertices(count.edges_) &&
            body.FaceEdges(count.faces_).empty() && body.FaceLoops(count.faces_).empty() &&
            body.LoopEdges(body.Shell().loops_.size()).empty() && Body{}.Counts().edges_ == 0,
        "query bounds");
    const auto report = body.Check(CheckLevel::ALL, 2.5);
    Check(
        report && report.short_edges_.size() == 4 && report.minimum_length_ == 2. &&
            report.largest_gap_ == 0. && report.worst_use_ && report.shortest_edge_,
        "inspection");
    auto copy = body.Shell();
    copy.uses_[0].uv_.x += .125;
    const auto mismatch = copy.Check(CheckLevel::GEOMETRY);
    Check(
        copy.Check(CheckLevel::BASIC) && mismatch.status_ == CheckStatus::GAP &&
            mismatch.largest_gap_ == .125 && mismatch.worst_use_ == 0 && mismatch.fraction_ == 0.,
        "trim mismatch");
    copy.uses_[0].twin_ = 0;
    Check(copy.Check().status_ == CheckStatus::TOPOLOGY, "invalid links");
    Check(
        body.Check(CheckLevel::ALL, -1.).status_ == CheckStatus::INVALID_REQUEST,
        "invalid settings");
    copy                      = body.Shell();
    copy.faces_[0].plane_.du_ = {};
    Check(copy.Check().status_ == CheckStatus::GEOMETRY, "collapsed support");
    Check(body.Check(CheckLevel::GEOMETRY).largest_gap_ == 0., "isolated inspection");
}

/**
 * @brief Rechecks height, holes, undo, multi-body transactions and single-file replacement.
 */
void Editing() {
    Region region;
    region.outer_ = {
        { 0,  0},
        {24,  0},
        {24, 30},
        { 0, 30}
    };
    for (unsigned i = 0; i < 4; ++i) {
        const double x = 2. + 10. * (i % 2), y = 2. + 15. * (i / 2);
        region.holes_.push_back({
            {    x,     y},
            {    x, y + 8},
            {x + 5, y + 8},
            {x + 5,     y}
        });
    }
    region.frame_.origin_ = {466.0625, -505.9375, 79.75};
    region.frame_.du_     = {std::cos(.27), std::sin(.27), 0};
    region.frame_.dv_     = {-std::sin(.27), std::cos(.27), 0};
    auto plate            = Decode(Encode(Extrude(region, -3.)), 1680.);
    Check(
        plate.IsExtrusion() && plate.Height() == -3. && plate.Profile().holes_.size() == 4,
        "signed depth and through holes");
    BodyHistory history;
    Check(
        history.Commit(plate) && history.Commit(plate.WithHeight(4.)) && history.Undo() &&
            &history.Current().Shell() == &plate.Shell() && !history.Commit(plate.WithHeight(0.)) &&
            history.Redo() && std::abs(history.Current().Volume() - 2240.) < 1e-9,
        "editable snapshot");
    Geometry data;
    data.bodies_ = {Box({4, 3, 2}), plate};
    std::string bytes;
    Check(SaveGeometry(data, GeometryFormat::STEP, bytes), "multi-body write");
    const auto loaded = LoadGeometry(bytes);
    Check(
        loaded && loaded.bodies_.size() == 2 && loaded.bodies_[1].Profile().holes_.size() == 4,
        "second solid");
    const auto last = bytes.rfind("PLANE('',");
    Check(last != bytes.npos, "second plane");
    auto invalid = bytes;
    invalid.replace(last, 5, "SPHERICAL_SURFACE");
    Reject(invalid);
    const auto before = bytes;
    data.curves_.push_back(Curve::Line({0, 0, 0}, {1, 0, 0}).value());
    Check(!SaveGeometry(data, GeometryFormat::STEP, bytes) && before == bytes, "mixed output");
    Check(!SaveGeometry(plate, GeometryFormat::IGES, bytes) && bytes == before, "lossy output");
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto path =
        std::filesystem::temp_directory_path() / ("ts-solid-" + std::to_string(stamp) + ".stp");
    Check(!std::filesystem::exists(path) && SaveGeometryFile(plate, path), "publish");
    Check(!SaveGeometryFile(Body{}, path), "invalid overwrite");
    const auto restored = LoadGeometryFile(path);
    Check(
        std::filesystem::remove(path) && restored && restored.bodies_.size() == 1 &&
            restored.bodies_[0].Height() == -3.,
        "file recovery");
}

/**
 * @brief Audits packed topology, winding, topology of both boundary loops and UV reconstruction.
 * @param sheet Exact face.
 * @param tolerance Maximum chord and packing error.
 */
void SheetMesh(const CircularSheet& sheet, double tolerance) {
    const auto& plane   = sheet.plane_;
    const auto  mesh    = sheet.Triangulate(tolerance, plane.origin_);
    const auto  normal  = glm::cross(plane.du_, plane.dv_);
    const auto  count   = mesh.positions_.size();
    const bool  hole    = sheet.inner_radius_ > 0.;
    const auto  sectors = hole ? count / 2 : count - 1;
    Check(
        mesh && mesh.deviation_ <= tolerance && mesh.origin_ == plane.origin_ && sectors >= 3 &&
            mesh.weld_.size() == count && mesh.uvs_.size() == count &&
            mesh.normals_.size() == count,
        "sheet streams");

    /*
     * Cancel directed pairs by index. Remaining edges must make one or two simple cycles.
     */
    std::map<std::pair<unsigned, unsigned>, unsigned> edges;
    double                                            area = 0.;
    for (const auto t : mesh.triangles_) {
        const Point a(mesh.positions_.at(t.x)), b(mesh.positions_.at(t.y)),
            c(mesh.positions_.at(t.z));
        const auto twice = glm::dot(normal, glm::cross(b - a, c - a));
        Check(twice > 0., "sheet winding");
        area += .5 * twice;
        for (int i = 0; i < 3; ++i) {
            Check(++edges[{t[i], t[(i + 1) % 3]}] == 1, "duplicate sheet halfedge");
        }
    }
    std::map<unsigned, unsigned> boundary;
    for (const auto& [edge, uses] : edges) {
        const auto [a, b] = edge;
        if (!edges.contains({b, a})) {
            Check(boundary.emplace(a, b).second, "sheet boundary fork");
            const auto p      = Point(mesh.positions_[a]);
            const auto q      = Point(mesh.positions_[b]);
            const auto radius = a < sectors ? sheet.radius_ : sheet.inner_radius_;
            Check(std::abs(radius - glm::length(.5 * (p + q))) <= tolerance, "chord error");
            Check((a < sectors) == (glm::dot(glm::cross(p, q), normal) > 0.), "rim orientation");
        }
    }
    Check(boundary.size() == sectors * (hole ? 2 : 1), "sheet boundary count");
    unsigned cycles = 0;
    while (!boundary.empty()) {
        const auto first = boundary.begin()->first;
        auto       i     = first;
        do {
            const auto next = boundary.at(i);
            boundary.erase(i);
            i = next;
        } while (i != first);
        ++cycles;
    }
    Check(cycles == (hole ? 2u : 1u), "sheet boundary loops");
    const double step = 2. * std::numbers::pi / sectors;
    Check(
        std::abs(area - sheet.Area() * std::sin(step) / step) < 2e-6 * sheet.Area(), "patch area");
    for (std::size_t i = 0; i < count; ++i) {
        const auto uv       = glm::dvec2(mesh.uvs_[i]) * 2. - 1.;
        const auto expected = sheet.radius_ * (uv.x * plane.du_ + uv.y * plane.dv_);
        Check(
            mesh.weld_[i] == i && glm::length(Point(mesh.normals_[i]) - normal) < 1e-6 &&
                glm::length(Point(mesh.positions_[i]) - expected) <= 1e-6 * sheet.radius_,
            "sheet UV");
    }
}

/**
 * @brief Checks circular sheet exchange, reversed boundaries and all-or-nothing mixed files.
 */
void Sheets() {
    const CircularSheet disk{{}, 4.};
    const CircularSheet ring{
        {{4., 5., 6.}, {0., .6, .8}, {1., 0., 0.}},
        7., 3., 1.2
    };
    Check(!disk.Rim(true) && disk.Rim()->IsClosed() && ring.Rim(true)->IsClosed(), "exact trims");
    Check(std::abs(ring.Area() - 40. * std::numbers::pi) < 1e-12, "exact annulus area");
    for (const double tolerance : {.0001, .01, 1., 10.}) {
        SheetMesh(disk, tolerance);
        SheetMesh(ring, tolerance);
    }
    auto far           = ring;
    far.plane_.origin_ = {1e10, -1e9, 1e10};
    SheetMesh(far, .001);
    Check(far.Triangulate().status_ == MeshStatus::PRECISION, "large center");
    Check(!ring.Triangulate(-1.) && !disk.Triangulate(1e-20), "unavailable precision");
    const auto tiny = CircularSheet{{}, 1., 1. - 1.e-9};
    Check(tiny && tiny.Triangulate().status_ == MeshStatus::PRECISION, "thin ring");
    Check(
        !CircularSheet{{}, 1., 1.} && !CircularSheet{{}, 1., -1.} &&
            !CircularSheet{{}, 1., 0., 1.} &&
            !CircularSheet{{}, 1., .1, std::numeric_limits<double>::infinity()},
        "invalid trim");

    Geometry data;
    data.circular_sheets_ = {disk, ring};
    std::string bytes;
    Check(SaveGeometry(data, GeometryFormat::STEP, bytes), "write separate sheets");
    const auto restored = LoadGeometry(bytes);
    Check(
        restored && restored.bodies_.empty() && restored.circular_sheets_.size() == 2,
        "sheet roles");
    const auto& other = restored.circular_sheets_.back();
    Check(
        std::abs(other.inner_angle_ - ring.inner_angle_) < 1e-12 &&
            std::abs(other.Area() - ring.Area()) < 1e-12,
        "rotated seam");
    for (bool inner : {false, true}) {
        const auto a = ring.Rim(inner), b = other.Rim(inner);
        Check(a && b, "spline trim");
        for (int i = 0; i <= 16; ++i) {
            const auto p = a->Point(i / 16.), q = b->Point(i / 16.);
            Check(p && q && glm::length(*p - *q) < 1e-11, "preserve exact seam");
        }
    }

    /*
     * These edits affect the first sheet only. The same basic circle can be
     * represented with two compensating reversals, never just one.
     */
    const auto reversed =
        Replace(bytes, "ORIENTED_EDGE('',*,*,#23,.T.)", "ORIENTED_EDGE('',*,*,#23,.F.)");
    Reject(reversed);
    Check(bool(LoadGeometry(Replace(reversed, "#25,.T.)", "#25,.F.)"))), "bound sense");
    const auto flip = Append(
        Replace(bytes, "MODEL('',(#28))", "MODEL('',(#991))"),
        "#991=ORIENTED_OPEN_SHELL('',*,#28,.F.);");
    const auto opposite = LoadGeometry(flip);
    Check(
        opposite && opposite.circular_sheets_.front().plane_.dv_ == -disk.plane_.dv_,
        "reverse sheet");
    Reject(Replace(bytes, "#21,#21,#22", "#21,#36,#22"));
    Reject(Replace(bytes, "#18,4.0)", "#18,-4.0)"));
    Reject(Replace(bytes, "#18,4.0)", "#18,4.01)"));
    Reject(Replace(bytes, "OPEN_SHELL('',(#27))", "OPEN_SHELL('',(#27,#27))"));
    Reject(Append(bytes, "#990=OPEN_SHELL('',(#27));"));
    Reject(Replace(bytes, "FACE_BOUND('',#47", "FACE_OUTER_BOUND('',#47"));
    Reject(Replace(bytes, "ORIENTED_EDGE('',*,*,#45,.F.)", "ORIENTED_EDGE('',*,*,#45,.T.)"));
    const auto centimeters = LoadGeometry(Replace(bytes, ".MILLI.", ".CENTI."));
    Check(centimeters && centimeters.circular_sheets_.front().radius_ == 40., "sheet length unit");

    data.bodies_.push_back(Box({1., 2., 3.}));
    Check(SaveGeometry(data, GeometryFormat::STEP, bytes), "mixed write");
    const auto mixed = LoadGeometry(bytes);
    Check(
        mixed && mixed.bodies_.size() == 1 && mixed.bodies_[0].Volume() == 6. &&
            mixed.circular_sheets_.size() == 2,
        "separate open and closed roots");
    Reject(Replace(bytes, ",4.0);\n", ",3.9);\n"));
    std::string unchanged = "original";
    Check(
        !SaveGeometry(data, GeometryFormat::IGES, unchanged) && unchanged == "original",
        "no dropped sheets");
    data.circular_sheets_.back().inner_radius_ = 7.;
    Check(
        !SaveGeometry(data, GeometryFormat::STEP, unchanged) && unchanged == "original",
        "partial mixed write");
}

/**
 * @brief Verifies shared local definitions, physical units and nested affine placement.
 */
void Products() {
    Geometry model;
    model.format_ = GeometryFormat::STEP;
    model.bodies_.push_back(Box({2., 4., 6.}, {-1., -2., -3.}));
    const auto single = model.Instances();
    Check(single.size() == 1 && single.front().transform_ == glm::dmat4(1.), "implicit origin");
    auto& parts = model.assembly_.parts_;
    parts.push_back({"Standalone", {0}, {}});
    std::string standalone;
    Check(SaveGeometry(model, GeometryFormat::STEP, standalone), "write named part");
    const auto named = LoadGeometry(standalone);
    Check(
        named && named.assembly_.parts_.size() == 1 &&
            named.assembly_.parts_[0].name_ == "Standalone",
        "independent part name");
    parts[0].bodies_.clear();
    parts.resize(3);
    parts[0].name_   = "Fixture's frame";
    parts[1].name_   = "Holder";
    parts[2].name_   = "Block";
    parts[2].bodies_ = {0};
    parts[1].children_.push_back({2, glm::dmat4(1.), "insert"});
    for (const auto x : {-3., 3.}) {
        glm::dmat4 at(1.);
        at[3] = glm::dvec4(x, 0., 0., 1.);
        parts[0].children_.push_back({1, at, x < 0. ? "A'1" : "A'2"});
    }
    const auto measured = model.MassProperties(std::array{7.8}).value();
    const auto mass     = 96. * 7.8e-6;
    Check(
        std::abs(measured.volume_mm3_ - 96.) < 1e-10 &&
            std::abs(measured.mass_kg_ - mass) < 1e-16 && glm::length(measured.center_mm_) < 1e-12,
        "placed mass");
    const Point diagonal{52. / 12., 40. / 12. + 9., 20. / 12. + 9.};
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            Check(
                std::abs(measured.inertia_kg_mm2_[i][j] - (i == j ? mass * diagonal[i] : 0.)) <
                    1e-14,
                "parallel axis");
        }
    }
    Check(
        !model.MassProperties(std::array{0.}) && !model.MassProperties(std::array{-1.}) &&
            !model.MassProperties(std::array{1., 2.}) &&
            !model.MassProperties(std::array{std::numeric_limits<double>::quiet_NaN()}),
        "bad density");
    std::string text;
    Check(SaveGeometry(model, GeometryFormat::STEP, text), "write assembly");
    const auto copy = LoadGeometry(text);
    Check(
        copy && copy.bodies_.size() == 1 && copy.assembly_.parts_.size() == 3 &&
            copy.assembly_.parts_[0].name_ == parts[0].name_ &&
            copy.assembly_.parts_[0].children_.size() == 2 &&
            copy.assembly_.parts_[0].children_[1].name_ == "A'2" && copy.Instances().size() == 2 &&
            copy.MassProperties().has_value(),
        "shared assembly");
    const auto restored = copy.Instances();
    for (unsigned i = 0; i < 2; ++i) {
        Check(
            restored[i].body_ == 0 && restored[i].transform_ == parts[0].children_[i].transform_,
            "shared placement");
    }

    /*
     * A reflected and stretched part retains positive volume. The body stays
     * in its original frame, so the other occurrence remains unchanged.
     */
    auto& frame       = parts[0].children_[0].transform_;
    frame[0].x        = -2.;
    frame[1].y        = 3.;
    frame[2].z        = 4.;
    const auto scaled = model.MassProperties().value();
    Check(
        std::abs(scaled.volume_mm3_ - 1200.) < 1e-9 && std::abs(scaled.center_mm_.x + 2.76) < 1e-12,
        "affine mass");
    Check(SaveGeometry(model, GeometryFormat::STEP, text), "write scaled assembly");
    const auto second     = LoadGeometry(text);
    const auto placements = second.Instances();
    Check(
        second && placements.size() == 2 && placements[0].transform_ == frame &&
            placements[1].transform_ == restored[1].transform_,
        "operator axes");
    const auto op = text.find("CARTESIAN_TRANSFORMATION_OPERATOR_3D_NON_UNIFORM(");
    Check(op != text.npos, "expected a nonuniform operator");
    Reject(text.substr(0, op) + Replace(text.substr(op), ",2.0,#", ",0.0,#"));

    const auto refuse = [&] {
        std::string out = "retained";
        Check(
            model.Instances().empty() && !model.MassProperties() &&
                !SaveGeometry(model, GeometryFormat::STEP, out) && out == "retained",
            "atomic assembly failure");
    };
    frame[1] = frame[0];
    refuse();
    frame      = glm::dmat4(1.);
    frame[1].w = .5;
    refuse();
    frame                            = glm::dmat4(1.);
    parts[1].children_.front().part_ = 9;
    refuse();
    parts[1].children_.front().part_ = 0;
    refuse();
    parts[1].children_.front().part_ = 2;
    parts[2].bodies_[0]              = 1;
    refuse();
    parts[2].bodies_[0] = 0;
    parts.emplace_back().children_.push_back({3, glm::dmat4(1.), "disconnected"});
    refuse();
}

/**
 * @brief Exercises the exact depth and visit limits on shared subgraphs.
 */
void PlacementLimits() {
    Assembly graph;
    graph.parts_.resize(33);
    for (unsigned i = 0; i < 32; ++i) {
        graph.parts_[i].children_.push_back({i + 1, glm::dmat4(1.), {}});
    }
    graph.parts_[32].bodies_ = {0};
    Check(graph.IsValid(1) && !graph.IsValid(2), "assembly depth and unused body");
    graph.parts_.emplace_back();
    graph.parts_[32].children_.push_back({33, glm::dmat4(1.), {}});
    Check(!graph.IsValid(1), "assembly depth overflow");

    /*
     * 1 root, 99 intermediate placements and 99,900 leaves. The local
     * description holds only 1,999 uses. Adding one more child must fail.
     */
    graph.parts_.resize(3);
    graph.parts_[0].children_.assign(99, {1, glm::dmat4(1.), {}});
    graph.parts_[1].children_.assign(1000, {2, glm::dmat4(1.), {}});
    graph.parts_[2].children_.clear();
    graph.parts_[2].bodies_ = {0};
    graph.parts_[0].children_.insert(graph.parts_[0].children_.end(), 900, {2, glm::dmat4(1.), {}});
    Check(graph.IsValid(1) && graph.Instances(1).size() == 99900, "100000 visits");
    graph.parts_[0].children_.push_back({2, glm::dmat4(1.), {}});
    Check(!graph.IsValid(1) && graph.Instances(1).empty(), "100001 visits");
}
}

/**
 * @brief Runs the complete solid STEP regression.
 * @return Zero after every check succeeds.
 */
int main() {
    try {
        Profiles();
        Inspect();
        Shells();
        Facets();
        const auto cube = Encode(Box({4, 3, 2}));
        Units(cube);
        Curves(cube);
        Editing();
        Sheets();
        Products();
        PlacementLimits();
        std::cout << "STEP solid import, topology, units, editing, assembly and rejection passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
