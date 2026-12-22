/**
 * @file solid-planar-compare.cc
 * @brief Compares planar support nets, directed trim identities and independent sheet measures.
 */

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <SmBSplineCurve.h>
#include <SmBrep.h>
#include <SmEdge.h>
#include <SmEdgeuse.h>
#include <SmFace.h>
#include <SmLoop.h>
#include <SmPlane.h>
#include <SmRegion.h>
#else
#include <solid/solid.h>
#include <glm/glm.hpp>
#endif

#include <array>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <numbers>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {
using Clock = std::chrono::steady_clock;
using Pole  = std::array<double, 4>;
using Row   = std::vector<Pole>;

/**
 * @brief Writes the construction time excluding input decoding and result inspection.
 * @param start Start of the operation.
 * @param ok Construction status.
 */
void Timing(Clock::time_point start, bool ok) {
    const auto elapsed = Clock::now() - start;
    std::cout << std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count() << ' ' << ok;
}

#ifdef TS_REFERENCE_SMLIB
/**
 * @brief Reports native control coordinates and signed one-based input curve numbers.
 * @param rows Euclidean control polygons with weights.
 * @param time Whether to measure construction only.
 */
void Run(const std::vector<Row>& rows, bool time) {
    SmContext               context;
    std::unique_ptr<SmBrep> body(new (context) SmBrep());
    SmTArray<SmCurve*>      input;
    for (const auto& row : rows) {
        SmBSplineCurve*     curve = nullptr;
        SmTArray<SmPoint3d> points;
        SmTArray<double>    weights, knots;
        SmTArray<ULONG>     counts;
        for (const auto& p : row) {
            points.Add(SmPoint3d(p[0], p[1], p[2]));
            weights.Add(p[3]);
        }
        if (row.size() == 2) {
            SmBSplineCurve::CreateLineSegment(context, 3, points[0], points[1], curve);
        } else {
            knots.Add(0.);
            knots.Add(1.);
            counts.Add(ULONG(row.size()));
            counts.Add(ULONG(row.size()));
            SmBSplineCurve::CreateCanonical(
                context,
                3,
                ULONG(row.size() - 1),
                points,
                SM_CF_UNSPECIFIED,
                counts,
                knots,
                SM_KT_UNSPECIFIED,
                &weights,
                nullptr,
                curve);
        }
        if (!curve) {
            throw std::runtime_error("Invalid fixture");
        }
        input.Add(curve);
    }
    SmTArray<SmFace*> faces;
    const auto        start = Clock::now();
    const auto        ok    = body->CreatePlanarFacesWith3DCurves(
                        body->GetInfiniteRegion(), input, .01, faces) == SM_SUCCESS &&
                    faces.GetSize() > 0;
    if (time) {
        Timing(start, ok);
        return;
    }
    if (!ok) {
        std::cout << 0;
        return;
    }
    std::cout << faces.GetSize();
    for (ULONG i = 0; i < faces.GetSize(); ++i) {
        const auto* plane = dynamic_cast<const SmPlane*>(faces[i]->GetSurface());
        if (!plane) {
            throw std::runtime_error("Missing native support");
        }
        for (unsigned j = 0; j < 4; ++j) {
            SmPoint3d p;
            double    w = 0.;
            plane->GetControlPoint(SM_CP_HOMOGENEOUS_RATIONAL, j % 2, j / 2, p, w);
            std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
        }
        SmTArray<SmLoop*> loops;
        faces[i]->GetLoops(loops);
        std::cout << ' ' << loops.GetSize();
        for (ULONG l = 0; l < loops.GetSize(); ++l) {
            SmTArray<SmEdgeuse*> uses;
            loops[l]->GetEdgeuses(uses);
            std::cout << ' ' << uses.GetSize();
            for (ULONG j = 0; j < uses.GetSize(); ++j) {
                ULONG index = 0;
                if (!input.FindElement(uses[j]->GetEdge()->GetCurve(), index)) {
                    throw std::runtime_error("Unknown trim");
                }
                std::cout << ' '
                          << (uses[j]->GetOrientation() == SM_OT_SAME ? 1 : -1) * int(index + 1);
            }
        }
    }
}
#else
using namespace XOS::TS::Solid;

/**
 * @brief Checks exact trimming geometry and reports the measured and tessellated areas.
 * @param sheet Published planar sheet.
 */
void Verify(const PlanarSheet& sheet) {
    const auto& top   = sheet.Incidence();
    const auto& chart = sheet.Chart();
    const auto& frame = chart.frame_;
    const auto  count = top.Faces().Ids().size();
    if (!top.CheckStructure() || top.MaterialRegions() || top.FaceShells() != count ||
        top.OpenFaceShells().size() != count ||
        top.Vertices().Ids().size() != sheet.Edges().size() || (count == 1 && !top.IsSheet()) ||
        sheet.Properties(count)) {
        throw std::runtime_error("Invalid sheet incidence");
    }
    const auto mesh = sheet.Triangulate(chart.scale_.x * 1.e-4);
    if (!mesh || mesh.triangles_.empty() || mesh.triangles_.size() != mesh.triangle_faces_.size()) {
        throw std::runtime_error("Invalid sheet mesh " + std::to_string(int(mesh.status_)));
    }
    std::map<std::pair<unsigned, unsigned>, unsigned> incidence;
    std::vector<double>                               areas(count);
    for (std::size_t j = 0; j < mesh.triangles_.size(); ++j) {
        const auto       t = mesh.triangles_[j];
        const glm::dvec3 a = mesh.positions_.at(t.x), b = mesh.positions_.at(t.y),
                         c = mesh.positions_.at(t.z);
        for (unsigned k = 0; k < 3; ++k) {
            const auto     u = t[k], v = t[(k + 1) % 3];
            auto&          flags = incidence[std::minmax(u, v)];
            const unsigned side  = u < v ? 1u : 2u;
            if (flags & side) {
                throw std::runtime_error("Repeated oriented triangle edge");
            }
            flags |= side;
        }
        areas.at(mesh.triangle_faces_[j]) += .5 * glm::length(glm::cross(b - a, c - a));
    }
    std::vector<unsigned> boundary(mesh.positions_.size());
    for (const auto& [pair, flags] : incidence) {
        if (flags != 3) {
            ++boundary[pair.first];
            ++boundary[pair.second];
        }
    }
    if (std::ranges::any_of(boundary, [](unsigned n) { return n != 2; })) {
        throw std::runtime_error("Non-manifold sheet boundary");
    }
    for (std::size_t i = 0; i < count; ++i) {
        std::size_t index = 0;
        const auto  trims = sheet.Trims(i);
        const auto  loops = *top.FaceLoops(i);
        for (const auto& loop : loops) {
            for (const auto& [edge, forward] : std::get<0>(loop)) {
                const auto& curve = sheet.Edges()[top.Edges().Ids()[edge]];
                if (index >= trims.size()) {
                    throw std::runtime_error("Missing trim");
                }
                const auto& trim = trims[index++];
                const auto  r = curve.Space().Range(), s = trim.Space().Range();
                for (double t : {0., .25, .5, .75, 1.}) {
                    const auto uv = trim.Point(s.x + t * (s.y - s.x)).value() * chart.scale_;
                    const auto p  = curve.Point(r.x + (forward ? t : 1. - t) * (r.y - r.x)).value();
                    if (glm::distance(p, frame.origin_ + uv.x * frame.du_ + uv.y * frame.dv_) >
                        chart.scale_.x * 1.e-9) {
                        throw std::runtime_error("Trim direction");
                    }
                }
            }
        }
        if (index != trims.size()) {
            throw std::runtime_error("Extra trim");
        }
        const auto [area, c] = sheet.Properties(i).value();
        std::cout << ' ' << area << ' ' << c.x << ' ' << c.y << ' ' << c.z << ' ' << areas[i];
    }
}

/**
 * @brief Reports retained control points and directed boundary incidence.
 * @param rows Euclidean control polygons with weights.
 * @param time Whether to measure construction only.
 */
void Run(const std::vector<Row>& rows, bool time) {
    std::vector<PlacedSegment> curves;
    for (const auto& row : rows) {
        std::vector<glm::dvec4> poles;
        for (const auto& p : row) {
            poles.emplace_back(p[0] * p[3], p[1] * p[3], p[2] * p[3], p[3]);
        }
        if (poles.size() == 2) {
            curves.emplace_back(SpatialLine{glm::dvec3(poles[0]), glm::dvec3(poles[1])});
        } else {
            curves.emplace_back(
                Curve::Create(*Basis::Uniform(unsigned(poles.size() - 1)), poles).value());
        }
    }
    const auto start = Clock::now();
    const auto sheet = PlanarFaces(curves);
    if (time) {
        Timing(start, sheet.has_value());
        return;
    }
    if (!sheet) {
        std::cout << 0;
        return;
    }
    const auto& top = sheet->Incidence();
    const auto  net = sheet->Support();
    std::cout << top.Faces().Ids().size();
    for (std::size_t i = 0; i < top.Faces().Ids().size(); ++i) {
        for (auto p : net.controls_) {
            std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
        }
        const auto loops = *top.FaceLoops(i);
        std::cout << ' ' << loops.size();
        for (const auto& loop : loops) {
            const auto& uses = std::get<0>(loop);
            std::cout << ' ' << uses.size();
            for (const auto& [id, forward] : uses) {
                std::cout << ' ' << (forward ? 1 : -1) * int(top.Edges().Ids()[id] + 1);
            }
        }
    }
    Verify(*sheet);
}

/**
 * @brief Checks closed circular trims, rejection paths and empty failed render buffers.
 */
void Smoke() {
    const auto circle = [](double radius) {
        return SpatialArc{
            {0., 0., 0.},
            {0., 0., 1.},
            {1., 0., 0.},
            radius, 0., 2. * std::numbers::pi
        };
    };
    const std::array<PlacedSegment, 2> arcs{circle(3.), circle(1.)};
    const auto                         annulus = PlanarFaces(arcs);
    if (!annulus ||
        std::abs(annulus->Properties(0).value().first - 8. * std::numbers::pi) > 1.e-7 ||
        annulus->Triangulate(0.) || PlanarFaces({})) {
        throw std::runtime_error("Annular trim");
    }
    Verify(*annulus);
    std::vector<PlacedSegment> nested;
    for (int r = 6; r > 0; --r) {
        nested.emplace_back(circle(double(r)));
    }
    const auto islands = PlanarFaces(nested);
    if (!islands || islands->Incidence().Faces().Ids().size() != 3) {
        throw std::runtime_error("Nested circular islands");
    }
    Verify(*islands);
    const auto failed = islands->Triangulate(1.e-16);
    if (failed || !failed.positions_.empty() || !failed.triangles_.empty()) {
        throw std::runtime_error("Precision rejection");
    }
    const auto cubic = Curve::Create(
        *Basis::Uniform(3),
        std::array<glm::dvec4, 4>{
            glm::dvec4(0., 0., 0., 1.), {0., 4., 0., 1.},
                {4., 4., 0., 1.},
                {4., 0., 0., 1.}
    });
    const std::array<PlacedSegment, 2> cap{
        *cubic, SpatialLine{glm::dvec3(0.), glm::dvec3(4., 0., 0.)}
    };
    const auto arch = PlanarFaces(cap);
    if (!arch || std::abs(arch->Properties(0).value().first - 9.6) > 1.e-8) {
        throw std::runtime_error("Cubic cap");
    }
    Verify(*arch);
}
#endif
}

/**
 * @brief Replays independent planar construction rows.
 * @param argc Number of command arguments.
 * @param argv Optional timing or smoke mode.
 * @return Zero on success.
 */
int main(int argc, char** argv) {
    std::cout << std::setprecision(17);
    const std::string_view mode = argc > 1 ? argv[1] : "";
#ifndef TS_REFERENCE_SMLIB
    if (mode == "--smoke") {
        Smoke();
        std::cout << '\n';
        return 0;
    }
#endif
    unsigned n = 0, index = 0;
    while (std::cin >> n) {
        if (n > 16384) {
            return 1;
        }
        std::vector<Row> rows(n);
        for (auto& row : rows) {
            unsigned degree = 0;
            if (!(std::cin >> degree) || !degree || degree > 16) {
                return 1;
            }
            row.resize(degree + 1);
            for (auto& point : row) {
                for (auto& x : point) {
                    if (!(std::cin >> x)) {
                        return 1;
                    }
                }
            }
        }
        try {
            Run(rows, mode == "--time");
        } catch (const std::exception& e) {
            std::cerr << "Row " << index << " " << e.what() << '\n';
            return 2;
        }
        std::cout << '\n';
        ++index;
    }
}
