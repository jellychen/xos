/**
 * @file solid-body-test.cc
 * @brief Exercises closed planar solids, trim diagnostics, transactional edits and exchange.
 */

#include <solid/solid.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <string>
#include <glm/geometric.hpp>

namespace {
using namespace XOS::TS::Solid;

/**
 * @brief Keeps checks active in all configurations.
 * @param pass Expected condition.
 * @param message Name of the failed invariant.
 * @throws std::runtime_error When the invariant is false.
 */
void Check(bool pass, const char* message) {
    if (!pass) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Creates a rectangle and a reversed-winding through hole, explicitly closing the outer.
 * @return A fresh sketch with one bore.
 */
Region Plate() {
    Region region;
    region.outer_ = {
        { 0,  0},
        { 0, 30},
        {40, 30},
        {40,  0},
        { 0,  0}
    };
    region.holes_ = {
        {{2, 2}, {6, 2}, {6, 8}, {2, 8}}
    };
    return region;
}

/**
 * @brief Checks the direction threshold, the second fallback and finite overflow handling.
 */
void SketchAxesChecks() {
    const glm::dvec3 zero(0.), x(1., 0., 0.), y(0., 1., 0.), z(0., 0., 1.);
    const auto       fallback = OrthonormalAxes(y, -y);
    Check(fallback && (*fallback)[0] == y && (*fallback)[1] == z, "parallel sketch axes");

    const auto boundary = OrthonormalAxes(1.e-12 * x, zero);
    Check(boundary && (*boundary)[0] == x && (*boundary)[1] == y, "inclusive direction threshold");
    Check(
        !OrthonormalAxes(std::nextafter(1.e-12, 0.) * x, y) && !OrthonormalAxes(zero, y),
        "singular sketch direction");

    const auto large = OrthonormalAxes(1.e300 * x, 1.e300 * z);
    Check(large && (*large)[0] == x && (*large)[1] == z, "overflowing squared lengths");
    Check(
        !OrthonormalAxes(x, glm::dvec3(std::numeric_limits<double>::infinity())),
        "nonfinite preferred direction");
}

/**
 * @brief Exercises exact and display face picks without modifying the snapshots.
 */
void RoundPickChecks() {
    const PlaneForm flipped{
        {3.,  7., 10.},
        {1.,  0.,  0.},
        {0., -1.,  0.}
    };
    const auto      body = Tube(5., 2., 4., flipped);
    const BodyQuery query(body);
    auto            mesh = body.Triangulate(.005, flipped.origin_);
    const auto      end  = query.CylinderEndAt({3., 7., 6.});
    Check(
        end && end->axis_.z == 1. && end->range_.x == -4. && end->range_.y == 0. &&
            !end->internal_ && !query.CylinderEndAt({3., 7., 8.}),
        "canonical end and face order");
    for (unsigned face = 2; face < 6; ++face) {
        const auto   wall   = query.CylinderBetweenRims(face);
        const auto   facets = query.MeshCylinder(mesh, face);
        const bool   inside = face >= 4;
        const double radius = inside ? 2. : 5.;
        Check(
            wall && wall->axis_.z == -1. && wall->radius_ == radius && wall->internal_ == inside &&
                glm::distance(wall->range_, glm::dvec2(0., 4.)) < 1.e-10 && facets &&
                facets->internal_ == inside &&
                glm::distance(facets->range_, glm::dvec2(0., 4.)) < 1.e-12,
            "native cylinder extents");
        unsigned count = 0;
        for (const auto edge : body.FaceEdgeIndices(face)) {
            if (const auto circle = query.EdgeCircle(edge)) {
                ++count;
                const auto mid = *body.Shell().EdgePoint(edge, .5);
                Check(
                    std::abs(circle->radius_ - radius) < 1.e-10 &&
                        std::abs(circle->angle_ - std::numbers::pi) < 1.e-10 &&
                        glm::dot(
                            glm::cross(circle->start_ - circle->center_, mid - circle->center_),
                            circle->axis_) > 0. &&
                        circle->start_ == *body.Shell().EdgePoint(edge, 0.) &&
                        circle->end_ == *body.Shell().EdgePoint(edge, 1.),
                    "oriented rim arc");
            }
        }
        Check(count == 2, "two curved rims per half chart");
    }
    const auto bore = query.CylinderFaceAt({5., 7., 8.}, &mesh);
    const auto rim  = query.CylinderFaceAt({8., 7., 10.});
    Check(
        bore && bore->internal_ && bore->radius_ == 2. && bore->axis_.z == 1. && rim &&
            !rim->internal_ && !query.CylinderFaceAt({6., 7., 10.}, &mesh) &&
            !query.CylinderFaceAt({8., 7., 30.}, &mesh),
        "side, shared rim, cap and distant picks");
    Check(
        !query.CylinderBetweenRims(0) && !query.ConeFace(2) && !query.EdgeCircle(500) &&
            !query.MeshCylinder(mesh, 500),
        "noncylindrical and missing elements");
    mesh.triangles_.front().x = std::numeric_limits<unsigned>::max();
    Check(!query.CylinderFaceAt({5., 7., 8.}, &mesh), "invalid triangle index");
    mesh.normals_.clear();
    Check(!query.MeshCylinder(mesh, 2), "missing mesh normals");

    for (double r : {1., 5.}) {
        const BodyQuery cone(Frustum(r, 6. - r, 4., flipped));
        const auto      pick = cone.ConeFace(2);
        Check(
            pick && pick->first.axis_.z == (r == 1. ? -1. : 1.) &&
                std::abs(pick->first.axis_point_.z - (r == 1. ? 11. : 5.)) < 1.e-12 &&
                glm::distance(pick->first.range_, glm::dvec2(1., 5.)) < 1.e-10 &&
                std::abs(pick->first.radius_ - 5.) < 1.e-10 && !pick->first.internal_ &&
                std::abs(pick->second - std::numbers::pi / 4.) < 1.e-12 &&
                !cone.CylinderBetweenRims(2) && !cone.ConeFace(0),
            "cone apex, limits and sense");
    }

    Check(
        query.MaterialInRing(*end, {2.5, 3.}, {-3., -1.}) == true &&
            query.MaterialInRing(*end, {0., 1.}, {-3., -1.}) == false &&
            query.MaterialInRing(*end, {2.5, 3.}, {1., 2.}) == false &&
            !query.MaterialInRing(*end, {3., 2.}, {-3., -1.}) && body.Shell().IsClosedManifold(),
        "material, bore, outside and invalid ring");

    const auto      box = Box({1., 1., 1.});
    const BodyQuery other(Box({1., 1., 1.}, {100., 0., 0.}));
    const BodyQuery source(box);
    for (std::size_t edge = 0; edge < box.Shell().edges_.size(); ++edge) {
        const auto p = box.Shell().EdgePoint(edge, .5);
        Check(
            p && source.EdgeMiddleOffset(edge, other) == 100. - p->x, "unbounded middle distance");
    }
    const glm::dvec3 corner(-64.125, -58., 193.3125), size(14.625, 14.4375, 11.6875);
    const BodyQuery  moved(Box(size, corner + glm::dvec3(-3.65625, 43.3125, -2.921875)));
    const auto       exact = Box(size, corner);
    const BodyQuery  measured(exact);
    bool             found = false;
    for (std::size_t i = 0; i < exact.Shell().edges_.size(); ++i) {
        const auto mid = *exact.Shell().EdgePoint(i, .5);
        if (mid == corner + glm::dvec3(size.x * .5, 0., 0.)) {
            found = true;
            Check(measured.EdgeMiddleOffset(i, moved) == 43.3125, "exact plane projection");
        }
    }
    Check(
        found && end->Off({9., 7., 11.}) == 2. && !source.EdgeMiddleOffset(99, other) &&
            !source.EdgeCircle(0) && !source.ConeFace(0) && !source.CylinderFaceAt({}) &&
            !source.CylinderEndAt({}),
        "planar and invalid queries");
}

/**
 * @brief Pins arc-length knots, mirrored bottom caps and the stitched vertex tolerance.
 */
void RoundMomentChecks() {
    const BodyQuery cylinder(Cylinder(.31105784249088386, 11.396584912000698));
    const auto lower = cylinder.PlanarFaceProperties(0), upper = cylinder.PlanarFaceProperties(1);
    Check(
        lower && upper && lower->first == .30397102188975911 &&
            lower->second.y == -1.0456727888606913e-11 && upper->first == .30397102188975905 &&
            upper->second.x == 1.0456512585061575e-11,
        "arc-length seams and mirrored cap");

    const BodyQuery cone(Frustum(9.98109743798737, 3.6492985281676855, 6.581639239408939));
    const auto      top = cone.PlanarFaceProperties(1);
    Check(
        top && top->first == 41.83778238291336 && top->second.x == 1.2267107421133362e-10 &&
            top->second.z == 6.5816392394089398 && !cone.PlanarFaceProperties(2),
        "stitched cone vertex bounds");

    const auto near = BodyQuery(Frustum(2., 2.00001, 10.)).PlanarFaceProperties(0);
    const auto far  = BodyQuery(Frustum(2., 2.0003, 10.)).PlanarFaceProperties(0);
    Check(
        near && far && near->first == 12.566370615114584 && far->first == 12.56637061511455,
        "parallel generator threshold");

    const auto ring = BodyQuery(Tube(4., 1., 3.)).PlanarFaceProperties(1);
    Check(ring && std::abs(ring->first - 15. * std::numbers::pi) < 1.e-7, "annulus keeps the bore");
}

/**
 * @brief Exercises inclined seams, the fallback reference axis and a remote short radius.
 */
void TiltedCapChecks() {
    const PlaneForm frame{
        {  3.,  5., 7.},
        {  .6,  .8, 0.},
        {-.48, .36, .8}
    };
    const auto cylinder = Cylinder(3., 5., frame);
    const auto cone     = Frustum(3., 12., 5., frame);
    const auto lower    = BodyQuery(cylinder).PlanarFaceProperties(0);
    const auto upper    = BodyQuery(cone).PlanarFaceProperties(1);
    Check(
        lower && upper && lower->first == 28.274333883834949 &&
            upper->first == 452.38934212026328 &&
            glm::length(upper->second - glm::dvec3(6.2, 2.6, 10.)) < 1.e-8,
        "inclined cap placement and area");

    const PlaneForm vertical{
        {},
        {1., 0., 0.},
        {0., 0., -1.}
    };
    const auto side = BodyQuery(Cylinder(2., 10., vertical)).PlanarFaceProperties(1);
    Check(
        side && side->first == 12.566370615114579 && side->second.y == 10.,
        "circle normal along reference Y");

    const PlaneForm remote{
        {  -9486.244431589186,  -9443.484334363176,   5629.756086173871},
        {-.002045624509129319,   .9998948545700093, .014356017023798007},
        { -.35084139856001895, -.01416111678234138,   .9363278142979236}
    };
    const auto body = Cylinder(.26396418493125595, 1.2542730347522764, remote);
    const auto cap  = BodyQuery(body).PlanarFaceProperties(0);
    Check(cap && cap->first == .21889703698663954, "mirrored frame perpendicularity threshold");

    BodyHistory history(3);
    Check(
        history.Commit(body) && history.Commit(cone) && history.Undo() &&
            history.Current().Shell().IsClosedManifold() &&
            BodyQuery(history.Current()).PlanarFaceProperties(0) == cap && history.Redo() &&
            history.Current().Shell().IsClosedManifold() &&
            BodyQuery(history.Current()).PlanarFaceProperties(1) == upper,
        "inclined placements survive undo and redo");
}

/**
 * @brief Protects analytic lines, mirrored splines and unrelated four-sided sweeps.
 */
void BoxMomentChecks() {
    const auto      body = Box({222.57560063324956, .6856077032034512, 2.5102192122602576});
    const BodyQuery held(body);
    const auto      side = held.PlanarFaceProperties(2);
    const auto      top  = held.PlanarFaceProperties(1);
    Check(
        side && side->first == 558.7135488899493 && top && top->second.y == .34280385160172566,
        "analytic UV lines on unflipped faces");

    const auto translated =
        Box({17.62683970588546, 187.73532085817382, 4.843989030954547},
            {-95.27947911951875, 26.414792314144748, 32.9159881826551});
    const auto base = BodyQuery(translated).PlanarFaceProperties(0);
    Check(base && base->second.y == 120.28245274323164, "mirrored plane clamps the UV domain");

    BodyHistory history(2);
    Check(history.Commit(body) && history.Commit(body.WithHeight(5.)), "box height edit");
    const BodyQuery changed(history.Current());
    const auto      raised = changed.PlanarFaceProperties(2);
    Check(
        raised && std::abs(raised->first - 222.57560063324956 * 5.) < 1.e-10 &&
            held.PlanarFaceProperties(2) == side && history.Undo() &&
            BodyQuery(history.Current()).PlanarFaceProperties(2) == side && history.Redo() &&
            history.Current().Shell().IsClosedManifold(),
        "box moments survive edits and undo");

    Region trapezoid;
    trapezoid.outer_ = {
        {0., 0.},
        {4., 0.},
        {3., 2.},
        {0., 2.}
    };
    const auto other = Extrude(trapezoid, 3.);
    const auto face  = BodyQuery(other).PlanarFaceProperties(1);
    Check(
        face && std::abs(face->first - 7.) < 1.e-12,
        "four edges alone do not imply a rectangular domain");
}

/**
 * @brief Checks trim orientation, holes, the tool-side convention and contact multiplicity.
 */
void FlushChecks() {
    const SpatialLine base{
        {{0., 0., 0.}, {4., 0., 0.}}
    };
    const SpatialLine reverse{
        {{3., 0., 0.}, {1., 0., 0.}}
    };
    const auto overlap = IntersectSegments(base, reverse, 0.);
    Check(
        overlap && overlap->count_ == 2 && overlap->points_ == reverse,
        "reversed overlap in discovery order");
    const auto point = IntersectSegments(base, {reverse[0], reverse[0]}, 0.);
    Check(
        point && point->count_ == 1 && point->points_[0] == reverse[0] &&
            !IntersectSegments(base, reverse, -1.),
        "collapsed segment and invalid band");

    PlanarChart chart;
    chart.high_  = {8., 6., 0.};
    chart.scale_ = {2., 3.};
    std::vector<UVSpline> trims;
    const auto            loop = [&](std::array<glm::dvec2, 4> corners) {
        constexpr std::array knots{0., 0., 1., 1.};
        for (unsigned i = 0; i < corners.size(); ++i) {
            trims.push_back(
                UVSpline::Create(knots, std::array{corners[i], corners[(i + 1) % 4]}).value());
        }
    };
    loop({
        {{0., 0.}, {4., 0.}, {4., 2.}, {0., 2.}}
    });
    loop({
        {{1., .5}, {1., 1.5}, {2., 1.5}, {2., .5}}
    });
    const auto measure = chart.Properties(trims);
    Check(
        measure && std::abs(measure->first - 42.) < 1.e-10 &&
            glm::distance(measure->second, glm::dvec3(29. / 7., 3., 0.)) < 1.e-10,
        "oriented UV moments subtract the off-center hole");
    chart.scale_.x = 0.;
    Check(!chart.Properties(trims), "zero chart scale");

    const BodyQuery plate(Extrude(Plate(), 3.));
    const BodyQuery plug(Box({4., 6., 1.}, {2., 2., 1.}));
    const auto      sides = plate.FlushContactPoints(plug);
    Check(sides && sides->size() == 4, "four planar bore contacts");
    for (const glm::dvec3 center :
         {glm::dvec3(2., 5., 1.5),
          glm::dvec3(6., 5., 1.5),
          glm::dvec3(4., 2., 1.5),
          glm::dvec3(4., 8., 1.5)}) {
        Check(
            std::ranges::any_of(*sides, [&](auto p) { return glm::distance(p, center) < 1.e-10; }),
            "each bore side contributes its own tool centroid");
    }
    const BodyQuery lower(Tube(4., 1., 3.)), upper(Tube(
                                                 4.,
                                                 1.,
                                                 2.,
                                                 {
                                                     {0., 0., 3.}
    }));
    const auto      ring = lower.FlushContactPoints(upper);
    Check(
        ring && ring->size() == 1 && glm::distance(ring->front(), glm::dvec3(0., 0., 3.)) < 1.e-8,
        "annular contact with centroid inside void");
    const BodyQuery block(Box({10., 10., 1.})), strip(Box({36., .5, 2.}, {-3., 1., 1.}));
    const auto across = block.FlushContactPoints(strip), back = strip.FlushContactPoints(block);
    Check(
        across && back && across->size() == 1 && back->size() == 1 &&
            glm::distance(across->front(), glm::dvec3(15., 1.25, 1.)) < 1.e-10 &&
            glm::distance(back->front(), glm::dvec3(5., 5., 1.)) < 1.e-10,
        "crossing strips return tool-side centroids");
    Check(
        !block.FlushContactPoints(BodyQuery({})) && !block.PlanarFaceProperties(99),
        "invalid contact snapshot and face");
}

/**
 * @brief Replays saved picks across edits, trim holes, periodic walls and ambiguous vertices.
 */
void PickChecks() {
    const auto       plate = Extrude(Plate(), 3.);
    const BodyQuery  held(plate);
    const glm::dvec3 top(10., 10., 3.);
    const glm::dvec3 up(0., 0., 1.);
    const glm::dvec3 border(20., 0., 3.);
    const auto       edge    = NearestEdge(plate, border).value().edge_;
    const auto       indices = plate.FaceEdgeIndices(1);
    Check(
        indices.size() == 8 && std::is_sorted(indices.begin(), indices.end()) &&
            std::adjacent_find(indices.begin(), indices.end()) == indices.end() &&
            plate.FaceEdgeIndices(999).empty(),
        "sorted trim edges");
    for (const auto& use : plate.FaceEdges(1)) {
        Check(std::binary_search(indices.begin(), indices.end(), use.edge_), "missing trim edge");
    }
    Check(held.StoredFace(1, top) == true && held.StoredFace(0, top) == false, "named cap");
    Check(held.StoredFace(1, {4., 4., 3.}) == false, "saved pick in bore");
    Check(held.StoredFace(1, {2., 4., 3.}) == true, "saved pick on bore");
    Check(
        held.StoredEdge(edge, border) == true && held.StoredEdge(edge, top) == false, "named edge");
    Check(
        held.StoredFace(1, top + .06 * up) == false &&
            held.StoredFace(1, top + .06 * up, .07) == true,
        "record tolerance");
    Check(
        held.StoredEdge(edge, border + .06 * up) == false &&
            held.StoredEdge(edge, border + .06 * up, .07) == true,
        "edge tolerance");
    const auto end = held.PickEdgeEnd(border, up, .1);
    Check(end && end->kind_ == EdgeEndKind::FACE && end->face_ == 1, "extrusion cap");
    Check(
        held.PickEdgeEnd(border, {0., 1., 1.}, .1).value().kind_ == EdgeEndKind::BOTH,
        "crease preserves level");
    Check(
        held.PickEdgeEnd(border, {1., 0., 0.}, .1).value().kind_ == EdgeEndKind::NOT_EDGE,
        "parallel to both");
    Check(held.PickEdgeEnd({0., 0., 3.}, up, .1).value().face_ == 1, "vertex cap");
    Check(
        held.PickEdgeEnd({.02, .01, 3.}, up, .1).value().kind_ == EdgeEndKind::NOT_EDGE,
        "ambiguous edges");
    Check(held.PickEdgeEnd({.02, .01, 3.}, up, .1, .015).value().face_ == 1, "merged vertex");
    Check(held.PickEdgeEnd(top, up, .1).value().kind_ == EdgeEndKind::NOT_EDGE, "interior pick");

    BodyHistory history(2);
    Check(history.Commit(plate) && history.Commit(plate.WithHeight(4.)), "pick edit");
    const BodyQuery changed(history.Current());
    Check(
        changed.StoredFace(1, top) == false && changed.StoredEdge(edge, border) == false,
        "pick moved");
    Check(
        held.StoredFace(1, top) == true && held.StoredEdge(edge, border) == true, "saved snapshot");
    Check(
        history.Undo() && BodyQuery(history.Current()).StoredFace(1, top) == true &&
            BodyQuery(history.Current()).StoredEdge(edge, border) == true,
        "restored picks");
    Check(history.Redo() && history.Current().Shell().IsClosedManifold(), "pick redo");

    const double     scale = 1.5486260949286954;
    const BodyQuery  nearCorner(Box({scale, 2. * scale, 3. * scale}));
    const glm::dvec3 sample(1.5455206659127478, 3.0955422294732764, 4.642752668107626);
    const double     radius = .005794428267440837;
    const std::array<std::size_t, 12> order{11, 6, 10, 2, 8, 0, 9, 4, 7, 3, 1, 5};
    const auto                        tol = 2. * nearCorner.ZoneTolerance();
    Check(
        nearCorner.PickEdgeEnd(sample, up, radius, tol, order).value().face_ == 1 &&
            nearCorner.PickEdgeEnd(sample, up, radius, 0., order).value().kind_ ==
                EdgeEndKind::NOT_EDGE &&
            nearCorner.PickEdgeEnd(sample, up, radius).value().kind_ == EdgeEndKind::NOT_EDGE,
        "record order and tolerance at a vertex");
    auto invalid = order;
    invalid[0]   = 6;
    Check(!nearCorner.PickEdgeEnd(sample, up, radius, tol, invalid), "duplicate record edge");
    invalid[0] = 12;
    Check(
        !nearCorner.PickEdgeEnd(sample, up, radius, tol, invalid) &&
            !nearCorner.PickEdgeEnd(sample, up, radius, tol, std::span(order).first(11)),
        "invalid edge permutation");

    const auto      tube = Tube(4., 1., 3.);
    const BodyQuery round(tube);
    Check(round.StoredFace(1, {0., 0., 3.}) == false, "annulus hole");
    Check(
        round.PickEdgeEnd({4., 0., 1.}, up, .1).value().kind_ == EdgeEndKind::NOT_EDGE,
        "split seam");
    Check(round.PickEdgeEnd({0., 4., 3.}, up, .1).value().face_ == 1, "outer rim");
    Check(round.PickEdgeEnd({0., 1., 0.}, up, .1).value().face_ == 0, "inner rim");
    std::vector<std::size_t> ids;
    for (std::size_t e = 0; e < tube.Shell().edges_.size(); ++e) {
        ids.push_back(e);
    }
    ids.push_back(0);
    const auto smooth = round.EdgesWithin(ids, .01).value();
    Check(smooth.size() == ids.size(), "sector count");
    for (std::size_t i = 0; i < ids.size(); ++i) {
        const auto pair = tube.EdgeFaces(ids[i]).value();
        Check(smooth[i] == (std::min(pair.x, pair.y) >= 2), "wall tangency");
    }
    ids.push_back(999);
    const double nan = std::numeric_limits<double>::quiet_NaN();
    Check(
        !held.StoredEdge(999, top) && !held.StoredFace(999, top) &&
            !held.StoredEdge(edge, top, -1.) && !held.StoredFace(1, top, nan) &&
            !held.StoredFace(1, glm::dvec3(nan)) && !held.PickEdgeEnd(top, {}, .1) &&
            !held.PickEdgeEnd(top, up, 1.e6) && !held.PickEdgeEnd(top, up, 0.) &&
            !held.PickEdgeEnd(top, up, .1, nan) && !round.EdgesWithin(ids, .01) &&
            !round.EdgesWithin({}, 0.) && !round.TangentEdge(0, std::numbers::pi / 2.) &&
            !BodyQuery({}).StoredEdge(0, top),
        "invalid picks");
}

/**
 * @brief Verifies oriented edge samples, independent circle data and retained curve lifetime.
 */
void HeldCurveChecks() {
    Check(!Body{}.EdgeCurve(0) && !Body{}.DatumOfEdge(0), "empty edge lookup");
    const auto corner = Curve::Adopt(
                            Basis::Adopt(
                                1,
                                {
                                    -2., -2., 1., 4., 4.
    })
                                .value(),
                            {{0., 0., 0., 1.}, {1., 0., 0., 1.}, {1., 3., 0., 1.}})
                            .value();
    const glm::dvec3 x{1., 0., 0.}, y{0., 1., 0.}, z{0., 0., 1.};
    Check(
        EdgeTangent(corner, 0.) == x && EdgeTangent(corner, 1.) == y &&
            EdgeTangent(corner, 4.) == y && !EdgeTangent(corner, 5.) && !RecognizeCircle(corner),
        "outgoing direction at a knot");
    const auto stopped = Curve::Adopt(
                             Basis::Adopt(
                                 2,
                                 {
                                     0., 0., 0., 1., 1., 1.
    })
                                 .value(),
                             {{0., 0., 0., 1.}, {0., 0., 0., 1.}, {1., 0., 0., 1.}})
                             .value();
    Check(!EdgeTangent(stopped, 0.) && !RecognizeCircle(stopped), "stationary endpoint");
    const glm::dvec3 center{3., -2., 7.};
    for (const auto axis : {z, -z, y}) {
        for (const double sweep : {.75, 2., 4.5, 2. * std::numbers::pi}) {
            const auto curve = Curve::Arc(center, 3. * x, axis, sweep).value();
            const auto arc   = RecognizeCircle(curve);
            Check(
                arc && glm::distance(arc->center_, center) < 1.e-11 &&
                    glm::distance(arc->axis_, axis) < 1.e-11 &&
                    glm::distance(arc->reference_, x) < 1.e-11 &&
                    std::abs(arc->radius_ - 3.) < 1.e-11 && std::abs(arc->end_ - sweep) < 1.e-11,
                "independent circle frame");
        }
    }
    std::optional<HeldCurve> retained;
    std::optional<EdgeExact> definition;
    for (const auto& [body, expected] : std::array{
             std::pair{Box({1., 2., 3.}), 0u},
             std::pair{Extrude(Plate(), 3.), 0u},
             std::pair{Cylinder(2., 3.), 4u},
             std::pair{Frustum(4., 1., 3.), 4u},
             std::pair{Tube(4., 1., 3.), 8u}
    }) {
        const BodyQuery query(body);
        const auto&     shell = body.Shell();
        const auto      n     = shell.edges_.size();
        Check(
            body && shell.IsClosedManifold() && !body.EdgeCurve(n) && !body.DatumOfEdge(n),
            "edge query bounds");
        unsigned circles = 0;
        for (std::size_t e = 0; e < n; ++e) {
            const auto edge  = body.EdgeCurve(e).value();
            const auto datum = body.DatumOfEdge(e).value();
            const auto range = edge.Interval();
            const auto exact = edge.Exact();
            Check(
                range == query.EdgeInterval(e) && exact.interval_ == range &&
                    !edge.Point(std::numeric_limits<double>::quiet_NaN()) &&
                    !edge.Tangent(std::numeric_limits<double>::infinity()) &&
                    !edge.Point(range.x - 1.) && !edge.Tangent(range.y + 1.),
                "edge domain");
            const auto& g      = shell.geometry_;
            const auto* stored = g && g->curves_[e] ? &*g->curves_[e] : nullptr;
            Check(exact.Parameters().get() == stored, "edge spline storage shared");
            for (double t : {range.x, (range.x + range.y) * .5, range.y}) {
                const auto [p, v] = query.EdgeAt(e, t).value();
                Check(
                    glm::distance(edge.Point(t).value(), p) < 1.e-12 &&
                        glm::distance(edge.Tangent(t).value(), glm::normalize(v)) < 1.e-12,
                    "native point and unit tangent");
            }
            if (edge.Kind() == EdgeKind::CIRCLE) {
                ++circles;
                const auto& arc    = std::get<SpatialArc>(exact.curve_);
                const auto  p      = edge.Point(range.x).value();
                const auto  radial = glm::dvec3(p.x, p.y, 0.);
                Check(
                    !datum.line_ && datum.circle_ && datum.circle_->radius_ == arc.radius_ &&
                        glm::distance(arc.center_, p.z * z) < 1.e-11 &&
                        std::abs(arc.radius_ - glm::length(radial)) < 1.e-11 &&
                        glm::dot(glm::cross(arc.axis_, radial), edge.Tangent(range.x).value()) > 0.,
                    "oriented circular edge");
                retained   = edge;
                definition = exact;
            } else {
                Check(
                    edge.Kind() == EdgeKind::LINE && datum.line_ && !datum.circle_ &&
                        std::holds_alternative<SpatialLine>(exact.curve_),
                    "linear edge");
            }
        }
        Check(circles == expected, "primitive arc count");
    }
    const auto t = retained.value().Interval().x;
    const auto p = retained->Point(t).value();
    retained.reset();
    Check(definition.value().Parameters()->Point(t) == p, "detached curve lifetime");
}

/**
 * @brief Verifies stored and outward loop orientation against the actual immutable half-edges.
 * @param body Validated body after construction or editing.
 * @return True if a face of the body has reversed surface orientation.
 */
bool CheckNumbering(const Body& body) {
    const auto held = HeldTopology::FromBody(body);
    Check(held && body.Shell().IsClosedManifold(), "expected a closed shell");
    TopologyError error  = TopologyError::INDEX_LIMIT;
    const auto    result = Topology::Canonical(*held, &error);
    Check(result && error == TopologyError::SUCCESS, "native numbering");
    const auto& t  = *result;
    const auto& b  = body.Shell();
    const auto  nf = b.faces_.size(), ne = b.edges_.size();
    Check(
        t.MaterialRegions() == 1 && t.FaceShells() == 1 && t.Shells().size() == 1 &&
            t.Regions().size() == 2 && !t.IsSheet() && t.OpenFaceShells().empty() &&
            t.LoopPlaces() == 2 * ne && t.Vertices().Ids().size() == b.vertices_.size() &&
            t.Faces().Ids().size() == nf && t.Edges().Ids().size() == ne,
        "native incidence counts");
    bool        reversed = false;
    const auto& outer    = std::get<0>(t.Shells().front());
    for (std::size_t f = 0; f < nf; ++f) {
        const bool forward = !b.geometry_ || !b.geometry_->reversed_[f];
        reversed |= !forward;
        Check(
            t.Faces().Ids()[f] == f && outer.faces_[f].first == f &&
                outer.faces_[f].second == forward,
            "native face sense");
        const auto rings = t.FaceLoops(f).value();
        Check(rings.size() == body.FaceLoops(f).size(), "native loop count");
        const auto native = body.FaceNeighbours(f);
        Check(native == t.FaceNeighbours(f) && !native.empty(), "adjacent face order");
        for (const auto neighbour : native) {
            const auto other = body.FaceNeighbours(neighbour);
            Check(
                neighbour != f && std::binary_search(other.begin(), other.end(), f),
                "reciprocal neighbour");
        }
        for (std::size_t l = 0; l < rings.size(); ++l) {
            const auto& list = std::get<0>(rings[l]);
            const auto& ring = body.FaceLoops(f)[l];
            Check(list.size() == ring.size_, "native edge count");
            for (std::size_t p = 0; p < list.size(); ++p) {
                const auto [edge, direction] = list[p];
                const auto  u                = ring.first_ + (forward ? p : ring.size_ - 1 - p);
                const auto& use              = b.uses_[u];
                Check(t.Edges().Ids()[edge] == use.edge_, "edge id");
                /*
                 * An explicit spatial curve can run opposite to the first face that visits it.
                 */
                const bool first   = u < use.twin_;
                const bool primary = b.edges_[use.edge_].x == u;
                const auto ends    = t.EdgeVertices(edge).value();
                const auto uses    = t.EdgeUses(edge).value();
                Check(
                    uses.size() == 2 && uses[first ? 0 : 1] == glm::uvec3(f, l, p) &&
                        (direction == forward) == primary &&
                        t.Vertices().Ids()[ends[primary ? 0 : 1]] == use.vertex_ &&
                        t.Vertices().Ids()[ends[primary ? 1 : 0]] == b.uses_[use.next_].vertex_,
                    "edge location and directed endpoints");
            }
        }
    }
    Check(body.FaceNeighbours(nf).empty(), "invalid native face");
    return reversed;
}

/**
 * @brief Checks exact boundary copies, native curve payloads and failed record queries.
 */
void ContactChecks() {
    const auto block  = Box({1., 1., 1.});
    const auto corner = Box({1., 1., 1.}, {1., 1., 1.});
    const auto gap    = Box({1., 1., 1.}, {std::nextafter(1., 2.), 1., 1.});
    Check(!RegionContacts(std::array{block, Body{}}), "invalid contact body");
    Check(RegionContacts(std::array{block}).value().empty(), "self contact");
    Check(RegionContacts(std::array{block, gap}).value().empty(), "one ulp gap");
    const auto before   = block.Volume();
    const auto contacts = RegionContacts(std::array{block, corner, block}).value();
    Check(
        contacts.size() == 3 && contacts[0].kind_ == ContactKind::VERTEX &&
            contacts[1].kind_ == ContactKind::EDGE && contacts[2].kind_ == ContactKind::VERTEX &&
            contacts[1].regions_ == std::array<std::size_t, 2>{0, 2},
        "native contact order");
    Check(block.Volume() == before && block.Shell().IsClosedManifold(), "snapshot changed");
    const auto round = RegionContacts(std::array{Cylinder(2., 3.), Cylinder(2., 3.)}).value();
    Check(round.size() == 1 && round.front().kind_ == ContactKind::EDGE, "round copies");

    const auto t      = Topology::Canonical(HeldTopology::FromBody(block).value()).value();
    const auto points = block.Shell().vertices_;
    const std::vector<glm::dvec2> intervals(t.Edges().Ids().size(), {0., 1.});
    const auto                    same = [](auto, auto) { return true; };
    Check(
        !RegionContacts(t, {}, intervals, same) && !RegionContacts(t, points, {}, same) &&
            !RegionContacts(t, points, intervals, {}),
        "incomplete contact geometry");
}

/**
 * @brief Verifies entity identity across shared pieces, ordered groups and retained selections.
 */
void CompoundChecks() {
    PlaneForm plane;
    plane.origin_ = {60., 20., 0.};
    const std::array pieces{
        Extrude(Plate(), 3.), Tube(4., 1., 3., plane), Box({1., 2., 3.}, {80., 0., 0.})};
    const auto compound = BodyCompound::JoinPieces(pieces).value();
    Check(
        !BodyCompound::JoinPieces(std::array{pieces[0]}) &&
            !BodyCompound::JoinPieces(std::array{pieces[0], Body{}}),
        "invalid compound");
    const auto all = compound.Numbered().value();
    Check(all.CheckStructure() && all.MaterialRegions() == 3, "compound shell membership");
    const auto separated = all.SeparateBodies().value();
    Check(separated.size() == 3, "compound separation");
    const std::vector<std::vector<std::size_t>> groups{
        {2, 0},
        {1},
        {1, 0, 2}
    };
    const auto selected = compound.Parts(groups).value();
    const auto records  = all.Parts(groups).value();
    Check(selected.size() == groups.size() && records.size() == groups.size(), "selection count");
    for (std::size_t i = 0; i < groups.size(); ++i) {
        const auto& group = selected[i];
        const auto  t     = group.Numbered().value();
        const auto& part  = records[i];
        Check(t.CheckStructure() && part.CheckStructure(), "selected record membership");
        for (std::size_t k = 0; k < groups[i].size(); ++k) {
            const auto  source = groups[i][k];
            const auto& piece  = group.Pieces()[k];
            Check(
                group.Sources()[k] == source && &piece.Shell() == &pieces[source].Shell() &&
                    piece.Shell().IsClosedManifold() && piece.Volume() == pieces[source].Volume(),
                "retained geometry");
        }

        /*
         * Every new index must lead back to the same original piece and native entity
         * whether the selection is performed before or after canonical numbering.
         */
        const auto checkOrder = [&](const TopologyOrder& current,
                                    const TopologyOrder& map,
                                    const TopologyOrder& original) {
            Check(current.Ids().size() == map.Ids().size(), "selected cardinality");
            for (std::size_t j = 0; j < current.Ids().size(); ++j) {
                Check(
                    map.Ids()[j] < original.Ids().size() &&
                        current.Ids()[j] == original.Ids()[map.Ids()[j]],
                    "retained entity");
            }
        };
        checkOrder(t.Faces(), part.Faces(), all.Faces());
        checkOrder(t.Edges(), part.Edges(), all.Edges());
        checkOrder(t.Vertices(), part.Vertices(), all.Vertices());
    }
    const std::vector<std::vector<std::size_t>> nested{
        {1, 0}
    };
    const auto subset = selected[0].Parts(nested).value();
    Check(subset[0].Sources()[0] == 0 && subset[0].Sources()[1] == 2, "nested source ids");
    for (const std::vector<std::size_t>& bad : std::vector<std::vector<std::size_t>>{
             {},
             {0, 0},
             {3}
    }) {
        const std::array invalid{groups[0], bad};
        Check(!compound.Parts(invalid) && !all.Parts(invalid), "failed group must be atomic");
    }
    Check(compound.Pieces().size() == 3 && all.CheckStructure(), "source changed on refusal");

    /*
     * Stress ordered selection with no geometric re-evaluation or per-piece shell copies.
     */
    std::vector<Body>                     blocks;
    std::vector<std::vector<std::size_t>> singles;
    for (std::size_t i = 0; i < 1024; ++i) {
        blocks.push_back(Box({1., 1., 1.}, {2. * i, 0., 0.}));
        singles.push_back({1023 - i});
    }
    const auto grid       = BodyCompound::JoinPieces(blocks).value();
    const auto split      = grid.Parts(singles).value();
    const auto topology   = grid.Numbered().value();
    const auto individual = topology.Parts(singles).value();
    Check(split.size() == 1024 && individual.size() == 1024, "grid partition");
    for (std::size_t i = 0; i < split.size(); ++i) {
        Check(
            &split[i].Pieces()[0].Shell() == &blocks[1023 - i].Shell() &&
                individual[i].Faces().Ids().front() == 6 * (1023 - i) &&
                individual[i].CheckStructure(),
            "grid identity");
    }
}

/**
 * @brief Checks native id lookup across changes of table size, ordering and density.
 */
void NumberingTables() {
    using Id = HeldTopology::Id;
    for (Id n = 3; n <= 48; ++n) {
        HeldTopology input;
        input.regions_.emplace_back().shells_.emplace_back(FaceShell<Id>{{{7, true}}, {}});
        auto& face        = input.faces_.emplace_back();
        face.first        = 7;
        auto&      rim    = std::get<0>(face.second.emplace_back());
        const auto vertex = [](Id i) { return UINT64_MAX - i * 17; };
        for (Id i = 0; i < n; ++i) {
            input.edges_.emplace_back(i, std::array{vertex(i), vertex((i + 1) % n)});
            rim.emplace_back((i + 2) % n, true);
        }
        for (unsigned pass = 0; pass < 2; ++pass) {
            const auto top = Topology::Canonical(input);
            Check(top && top->CheckStructure() && top->IsSheet(), "ring structure");
            const auto& edges    = top->Edges();
            const auto& vertices = top->Vertices();
            for (Id i = 0; i < n; ++i) {
                const Id slot = (i + 2) % n;
                Check(edges.Index(slot) == i && edges.Ids()[i] == slot, "edge order");
                Check(
                    vertices.Index(vertex(slot)) == i && vertices.Ids()[i] == vertex(slot),
                    "sparse vertex order");
                const auto pair = top->EdgeVertices(i);
                Check(pair && (*pair)[0] == i && (*pair)[1] == (i + 1) % n, "edge endpoints");
            }
            Check(!edges.Index(n) && !vertices.Index(1), "unlisted identifier");
            std::ranges::reverse(input.edges_);
        }
        TopologyError error{};
        rim.front().first = UINT64_MAX;
        Check(
            !Topology::Canonical(input, &error) && error == TopologyError::MISSING_EDGE,
            "invalid dense edge lookup");
        input.edges_.back().first = 0;
        Check(
            !Topology::Canonical(input, &error) && error == TopologyError::DUPLICATE_EDGE,
            "duplicate record precedes missing edge");
    }
}

/**
 * @brief Checks incidence across native round seams, invalid references and snapshots.
 */
void TopologyChecks() {
    Check(!HeldTopology::FromBody({}), "empty body topology");
    CheckNumbering(Box({3., 4., 5.}));
    CheckNumbering(Extrude(Plate(), -3.));
    CheckNumbering(Cylinder(2., 5.));
    CheckNumbering(Frustum(4., 1., 3.));
    Check(CheckNumbering(Tube(4., 1., 3.)), "missing reversed inner wall");

    auto       held  = HeldTopology::FromBody(Extrude(Plate(), 3.)).value();
    const auto saved = Topology::Canonical(held);
    std::reverse(held.faces_.begin(), held.faces_.end());
    std::reverse(held.edges_.begin(), held.edges_.end());
    const auto shuffled = Topology::Canonical(held);
    Check(
        saved && shuffled && std::ranges::equal(saved->Faces().Ids(), shuffled->Faces().Ids()) &&
            std::ranges::equal(saved->Edges().Ids(), shuffled->Edges().Ids()) &&
            std::ranges::equal(saved->Vertices().Ids(), shuffled->Vertices().Ids()),
        "record ordering");
    held.edges_.pop_back();
    TopologyError error{};
    Check(
        !Topology::Canonical(held, &error) && error == TopologyError::MISSING_EDGE &&
            saved->Edges().Ids().size() == 24 && saved->FaceNeighbours(0).size() == 8,
        "dangling edge changed prior snapshot");

    using Id = HeldTopology::Id;
    HeldTopology  sheet;
    FaceShell<Id> outer;
    outer.faces_ = {
        {7, false}
    };
    sheet.regions_.push_back({{outer}, false});
    sheet.faces_.push_back({
        7, {std::vector<std::pair<Id, bool>>{{2, true}, {5, true}, {2, false}}, Id(3)}
    });
    sheet.edges_ = {
        {2, {8, 8}},
        {5, {8, 8}}
    };
    const auto seam = Topology::Canonical(sheet);
    Check(
        seam && seam->IsSheet() && seam->LoopPlaces() == 4 &&
            seam->EdgeFaces(0) == std::vector<std::uint32_t>{0} &&
            seam->FaceEdges(0).value() == std::vector<std::uint32_t>{0, 1} &&
            seam->EdgeUses(0)->front().z == 2 && seam->EdgeUses(0)->back().z == 0 &&
            seam->OpenFaceShells() == std::vector<std::uint32_t>{0},
        "backward seam");
    sheet.regions_[0].shells_.emplace_back(Id(3));
    Check(!Topology::Canonical(sheet)->IsSheet(), "sheet with isolated shell");
}

/**
 * @brief Checks outward trim directions, material measures and the effect of reversing height.
 */
void Measures() {
    const auto block = Box({2, 3, 4}, {10, 20, 30});
    Check(
        block && block.Shell().IsClosedManifold() && block.Area() == 52 && block.Volume() == 24,
        "box");
    Check(
        block.Centroid() == glm::dvec3(11, 21.5, 32) && block.Triangles().size() == 12,
        "box centroid");
    const auto plate = Extrude(Plate(), 3.);
    Check(plate && plate.Volume() == 3528 && plate.Area() == 2832, "drilled plate");
    Check(plate.Shell().faces_.size() == 10 && plate.Shell().edges_.size() == 24, "auxiliary edge");
    Check(plate.Shell().faces_[0].size_ == 2 && plate.Shell().faces_[1].size_ == 2, "lost hole");
    const auto down = plate.WithHeight(-3.);
    Check(down && down.Volume() == plate.Volume() && down.Centroid().z == -1.5, "reverse");
    const auto& shell = down.Shell();
    for (const auto& u : shell.uses_) {
        const auto& plane = shell.faces_[shell.loops_[u.loop_].face_].plane_;
        const auto  point = Surface::Plane(plane).Point(u.uv_.x, u.uv_.y);
        Check(point && *point == shell.vertices_[u.vertex_], "inconsistent trim point");
    }
    auto region = plate.Profile();
    region.holes_.push_back({
        {20, 2},
        {24, 2},
        {24, 8},
        {20, 8}
    });
    const auto two = Extrude(region, 3.);
    Check(two && two.Volume() == 3456 && two.Shell().faces_.size() == 14, "two bores");
    Check(plate.Volume() == 3528 && plate.Profile().holes_.size() == 1, "snapshot isolation");
    region.frame_ = {
        {1, 2, 3},
        {0, 1, 0},
        {0, 0, 1}
    };
    const auto tilted = Extrude(region, -3.);
    Check(tilted && tilted.Centroid().x == -.5 && tilted.Volume() == two.Volume(), "sketch frame");
    region.holes_.clear();
    region.outer_ = {
        { 0,  0},
        { 6,  0},
        {12,  0},
        {12,  3},
        { 4,  3},
        { 4, 10},
        { 0, 10}
    };
    const auto bracket = Extrude(region, 5.);
    Check(
        bracket && bracket.Volume() == 320 && bracket.Shell().edges_.size() == 21,
        "split straight edge");
}

/**
 * @brief Covers all supported inner rings and the original thin-ear regression case.
 */
void TrimStress() {
    Region r;
    r.outer_ = {
        {  0,   0},
        {100,   0},
        {100, 100},
        {  0, 100}
    };
    for (unsigned i = 0; i < 64; ++i) {
        const double x = 2 + 12 * (i % 8), y = 2 + 12 * (i / 8);
        r.holes_.push_back({
            {    x,     y},
            {x + 5,     y},
            {x + 5, y + 5},
            {    x, y + 5}
        });
    }
    const auto panel = Extrude(r, 2.);
    CheckNumbering(panel);
    Check(
        panel && panel.Volume() == 16800 && panel.Shell().faces_.size() == 262 &&
            panel.Triangulate(),
        "perforated panel");
    r.frame_ = {
        {           -510.125,           -213.625,              346.},
        {  .9637708963658905, .26673143668883115,                0.},
        {-.25401730130261974,  .9178313782880825, .3050586364434435}
    };
    r.outer_ = {
        {     9.877371524068415,                     0.},
        {    13.820017058474127,      7.978990568915256},
        {     4.759987755401547,      8.244540635761215},
        { 9.454364235443622e-16,     15.440148526131974},
        {    -4.026586109908795,      6.974251723413156},
        {   -14.716369652911867,      8.496499980602703},
        {    -9.375220947772705, 1.1481334324989058e-15},
        {   -13.450710347442236,     -7.765771239887455},
        {    -4.920145171637928,     -8.521941417891574},
        {-2.871269878289965e-15,    -15.630465209991186},
        {     4.026933658254517,     -6.974853694806028},
        {    13.580937345141363,     -7.840957832064817}
    };
    r.holes_ = {
        {{-2, -2}, {-2, 2}, {2, 2}, {2, -2}}
    };
    const auto star = Extrude(r, 12.41796875);
    Check(star && star.Triangulate(.001), "thin cap near a bore");
}

/**
 * @brief Rejects sketch contact and invalid geometry before publishing any records.
 */
void Invalid() {
    const auto reject = [](const Region& region, BodyStatus expected) {
        const auto fail = Extrude(region, 3.);
        Check(
            !fail && fail.Status() == expected && fail.Shell().vertices_.empty() &&
                fail.Triangles().empty() && !fail.Triangulate(),
            "diagnostic or partial candidate");
    };
    auto r         = Plate();
    r.holes_[0][0] = {0, 1};
    reject(r, BodyStatus::INTERSECTION);
    r = Plate();
    r.holes_.push_back({
        {3, 3},
        {4, 3},
        {4, 4},
        {3, 4}
    });
    reject(r, BodyStatus::INVALID_HOLE);
    r = Plate();
    r.holes_.push_back({
        {45, 1},
        {48, 3},
        {47, 7}
    });
    reject(r, BodyStatus::INVALID_HOLE);
    r = Plate();
    r.holes_.push_back({
        {4,  4},
        {7,  4},
        {6, 10}
    });
    reject(r, BodyStatus::INTERSECTION);
    r.holes_.clear();
    r.outer_ = {
        {0, 0},
        {4, 4},
        {0, 4},
        {4, 0}
    };
    reject(r, BodyStatus::INTERSECTION);
    r.outer_ = {
        {0, 0},
        {4, 0},
        {2, 0},
        {2, 3},
        {0, 3}
    };
    reject(r, BodyStatus::INTERSECTION);
    r           = Plate();
    r.outer_[2] = r.outer_[1];
    reject(r, BodyStatus::INVALID_PROFILE);
    r            = Plate();
    r.frame_.dv_ = r.frame_.du_;
    reject(r, BodyStatus::INVALID_FRAME);
    r                  = Plate();
    r.frame_.origin_.x = 1e22;
    reject(r, BodyStatus::PRECISION);
    r = Plate();
    r.holes_.resize(65);
    reject(r, BodyStatus::LIMIT);
    Check(
        !Box({0, 3, 2}) && !Box({4, 3, -2}) && !Extrude(Plate(), 0.) &&
            !Extrude(Plate(), std::numeric_limits<double>::infinity()),
        "invalid size");
    const auto far = Box({2, 3, 4}, {1e12, 1e12, 1e12});
    Check(
        far && far.Triangulate().status_ == MeshStatus::PRECISION &&
            far.Triangulate(.001, {1e12, 1e12, 1e12}),
        "local rendering");
}

/**
 * @brief Corrupts independent shell copies to force each incidence check to fail safely.
 */
void Corruption() {
    const auto source     = Extrude(Plate(), 4.);
    auto       broken     = source.Shell();
    broken.uses_[0].next_ = ~0u;
    Check(!broken.IsClosedManifold(), "use index");
    broken           = source.Shell();
    broken.edges_[1] = broken.edges_[0];
    Check(!broken.IsClosedManifold(), "duplicate pair");
    broken                 = source.Shell();
    broken.loops_[0].size_ = ~0u;
    Check(!broken.IsClosedManifold(), "loop overflow");
    broken                 = source.Shell();
    broken.faces_[0].size_ = 1;
    Check(!broken.IsClosedManifold(), "orphan loop");
    broken                = source.Shell();
    broken.uses_[1].twin_ = 1;
    Check(!broken.IsClosedManifold(), "twin mismatch");
    broken = source.Shell();
    for (auto& use : broken.uses_) {
        if (use.vertex_ == 2) {
            use.vertex_ = 0;
        }
    }
    Check(!broken.IsClosedManifold() && source.Shell().IsClosedManifold(), "pinched vertex");
}

/**
 * @brief Exercises branch replacement and restoration of identical, still-owned snapshots.
 */
void History() {
    const auto  original = Extrude(Plate(), 3.);
    BodyHistory history(3);
    Check(!history.Current() && !history.Undo() && !history.Redo(), "empty history");
    Check(history.Commit(original) && !history.Commit(original.WithHeight(3.)), "no-op edit");
    for (int i = 0; i < 1024; ++i) {
        const auto edit = original.WithHeight(4. + i);
        Check(history.Commit(edit) && history.Undo(), "edit and undo");
        Check(
            &history.Current().Shell() == &original.Shell() && history.Current().Volume() == 3528,
            "restore");
        Check(!history.Commit(original.WithHeight(0.)) && history.Redo(), "preserve redo");
        CheckNumbering(history.Current());
        Check(&history.Current().Shell() == &edit.Shell() && history.Undo(), "redo snapshot");
        CheckNumbering(history.Current());
    }
    Check(history.Commit(original.WithHeight(8.)) && !history.Redo(), "new branch");
    Check(
        history.Commit(original.WithHeight(9.)) && history.Commit(original.WithHeight(10.)),
        "retain");
    Check(
        history.Undo() && history.Undo() && !history.Undo() && history.Current().Height() == 8.,
        "bound");
    history.Clear();
    Check(!history.Current() && !history.Redo() && original.Height() == 3., "clear");
}

/**
 * @brief Reuses exact face labels for tagged manufacturing and welded streams for mesh export.
 */
void Exchange() {
    const auto       body  = Extrude(Plate(), 3.);
    const auto&      shell = body.Shell();
    const TaggedBody tag{
        "Plate",
        shell.vertices_,
        body.Triangles(),
        body.TriangleFaces(),
        std::uint32_t(shell.faces_.size())};
    std::string data;
    Check(SaveTagged3mf(std::span(&tag, 1), data), "encode tags");
    const auto copy = LoadGeometry(data);
    Check(
        copy && copy.mesh_.points_.size() == 16 && copy.mesh_.sizes_.size() == 32, "tagged reload");
    const auto obj = TessellateGeometry(body, .01, true);
    Check(obj && obj.mesh_.points_.size() == 16 && obj.mesh_.uv_.size() == 96, "UV corner stream");
    Check(SaveGeometry(obj, GeometryFormat::OBJ, data) && LoadGeometry(data), "OBJ");
    const auto triangles = TessellateGeometry(body);
    for (const auto format : {GeometryFormat::STL, GeometryFormat::GLB, GeometryFormat::THREE_MF}) {
        Check(SaveGeometry(triangles, format, data) && LoadGeometry(data), "triangle mesh export");
    }
}
}

/**
 * @brief Executes solid construction and independent transactional regression cases.
 * @return Zero after all invariants pass.
 */
int main() {
    try {
        BoxMomentChecks();
        RoundMomentChecks();
        SketchAxesChecks();
        RoundPickChecks();
        TiltedCapChecks();
        FlushChecks();
        PickChecks();
        HeldCurveChecks();
        NumberingTables();
        TopologyChecks();
        ContactChecks();
        CompoundChecks();
        Measures();
        TrimStress();
        Invalid();
        Corruption();
        History();
        Exchange();
        std::cout << "Solid body, boundary, 1024 history cycles and mesh exchange passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
