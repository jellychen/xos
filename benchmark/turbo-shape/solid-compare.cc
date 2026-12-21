/**
 * @file solid-compare.cc
 * @brief Measures the same rational control nets with the kernel or a separately linked SMLib.
 */

#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <nurbs.h>
#include <SmBSplineSurface.h>
#include <SmTree.h>
#include <SmSurfaceCache.h>
#else
#include <solid/solid.h>
#include <solid/query/surface-cell.h>
#endif

namespace {
using Clock  = std::chrono::steady_clock;
using Values = std::array<double, 18>;

/**
 * @brief Writes the XYZ terms of a control or derivative to a flat binary stream.
 * @param out Native double stream.
 * @param point Input with x, y and z coordinates.
 */
template <class Vector>
void Write(std::ostream& out, const Vector& point) {
    const double xyz[]{double(point.x), double(point.y), double(point.z)};
    out.write(reinterpret_cast<const char*>(xyz), sizeof(xyz));
}

#ifndef TS_REFERENCE_SMLIB
using namespace XOS::TS;

/**
 * @brief Times display tessellation of the two exact upstream analytic fixtures.
 * @param name Sphere or torus fixture.
 * @param output Triangle soup used for independent error checks.
 * @param rounds Number of timed conversions.
 * @param chord Requested tolerance.
 * @return True after a complete, writable mesh.
 */
bool Mesh(const std::string& name, std::ostream& output, unsigned rounds, double chord) {
    const auto shape = name == "sphere" ? Solid::Sphere(4., {0., 0., 1.}) : Solid::Torus(6., 1.5);
    for (unsigned pass = 0; pass < rounds; ++pass) {
        const auto   start = Clock::now();
        const auto   mesh  = shape.Triangulate(chord);
        const double ms = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        if (!mesh) {
            return false;
        }
        std::cout << "mesh " << mesh.positions_.size() << " " << mesh.triangles_.size() << " " << ms
                  << " " << mesh.deviation_ << "\n";
        if (!pass) {
            for (const auto& t : mesh.triangles_) {
                for (int j = 0; j < 3; ++j) {
                    Write(output, mesh.positions_[t[j]]);
                }
            }
        }
    }
    return bool(output);
}

/**
 * @brief Writes all knots and projective controls of a tensor support.
 * @param source Rational tensor surface.
 * @param output Native double stream in U-fastest order.
 * @return True after writing both complete bases and the full net.
 */
bool WriteNet(const Solid::Surface& source, std::ostream& output) {
    const auto* net = source.ControlNet();
    if (!net) {
        return false;
    }
    for (const auto& basis : net->basis_) {
        const auto   knots  = basis.Knots();
        const double length = double(knots.size());
        output.write(reinterpret_cast<const char*>(&length), sizeof(length));
        output.write(
            reinterpret_cast<const char*>(knots.data()), std::streamsize(knots.size_bytes()));
    }
    for (const auto& h : net->controls_) {
        Write(output, h);
        output.write(reinterpret_cast<const char*>(&h.w), sizeof(h.w));
    }
    return bool(output);
}
#else
/**
 * @brief Serializes native knots and transposes the reference storage into U-fastest order.
 * @param patch SMLib surface with allocated arrays.
 * @param output Destination binary stream.
 */
void WriteNet(const NL_SURFACE& patch, std::ostream& output) {
    for (const auto* basis : {patch.knu, patch.knv}) {
        const double length = double(basis->m + 1);
        output.write(reinterpret_cast<const char*>(&length), sizeof(length));
        output.write(
            reinterpret_cast<const char*>(basis->U), std::streamsize(length * sizeof(double)));
    }
    for (int j = 0; j <= patch.net->m; ++j) {
        for (int i = 0; i <= patch.net->n; ++i) {
            const auto& h = patch.net->Pw[i][j];
            Write(output, h);
            output.write(reinterpret_cast<const char*>(&h.w), sizeof(h.w));
        }
    }
}
#endif

/**
 * @brief Compares an independent tensor permutation in each parameter direction.
 * @param surface Unmodified source in the current implementation.
 * @param axis Zero for U and one for V.
 * @param output Status, degrees, knots and homogeneous control points.
 * @param mode Select raw arrays, in-place reference, validated handle or checked modeling path.
 * @param rounds Number of complete edits, with only the first result serialized.
 * @return False on malformed output or reference failure.
 */
bool ReversePatch(
    auto&              surface,
    unsigned           axis,
    std::ostream&      output,
    const std::string& mode,
    unsigned           rounds) {
    for (unsigned pass = 0; pass < rounds; ++pass) {
        const auto start = Clock::now();
        {
#ifdef TS_REFERENCE_SMLIB
            NL_STACKS memory{};
            N_InitNurbs(&memory);
            NL_SURFACE result{};
            N_SrfInitArrays(&result);
            const bool inPlace   = mode == "reverse-in-place";
            const auto direction = axis ? NL_VDIR : NL_UDIR;
            const bool ok =
                (!inPlace || !N_SrfCopy(&surface, &result, &memory)) &&
                !N_SrfReverse(inPlace ? &result : &surface, direction, &result, &memory);
            if (ok && !pass) {
                output.put(1).put(char(result.p)).put(char(result.q));
                WriteNet(result, output);
            }
            N_EndNurbs(&memory);
            if (!ok) {
                return false;
            }
#else
            if (mode == "reverse-raw") {
                const auto data = surface.ReversedData(axis);
                if (!data) {
                    return false;
                }
                if (!pass) {
                    output.put(1).put(char(data->degrees_[0])).put(char(data->degrees_[1]));
                    for (const auto& knots : data->knots_) {
                        const double length = double(knots.size());
                        output.write(reinterpret_cast<const char*>(&length), sizeof(length));
                        output.write(
                            reinterpret_cast<const char*>(knots.data()),
                            knots.size() * sizeof(double));
                    }
                    for (const auto& h : data->controls_) {
                        Write(output, h);
                        output.write(reinterpret_cast<const char*>(&h.w), sizeof(double));
                    }
                }
            } else {
                const auto result = mode == "reverse-checked" ? surface.ReversedChecked(axis)
                                                              : surface.Reversed(axis);
                if (!pass) {
                    output.put(char(bool(result)));
                    if (const auto* net = result.ControlNet()) {
                        output.put(char(net->basis_[0].Degree()))
                            .put(char(net->basis_[1].Degree()));
                        if (!WriteNet(result, output)) {
                            return false;
                        }
                    }
                }
            }
#endif
        }
        if (pass) {
            const auto elapsed = std::chrono::duration<double, std::nano>(Clock::now() - start);
            std::cout << axis << ' ' << elapsed.count() << '\n';
        }
    }
    return bool(output);
}

/**
 * @brief Writes source, inserted and split control nets in U-fastest order for exact comparison.
 * @param surface Original support.
 * @param axis Edited parameter direction.
 * @param output Binary stream of knots and weighted control points.
 * @return True when both sides and the inserted surface are available.
 */
#ifdef TS_REFERENCE_SMLIB
bool Edits(NL_SURFACE& surface, unsigned axis, std::ostream& output) {
    NL_STACKS memory{};
    N_InitNurbs(&memory);
    NL_SURFACE refined{}, left{}, right{};
    const auto direction = axis ? NL_VDIR : NL_UDIR;
    const bool ok = !N_SrfInsertKnot(&surface, .375, 1, direction, &refined, nullptr, &memory) &&
                    !N_SrfSplit(&surface, .375, direction, &left, &right, &memory);
    if (ok) {
        for (const auto* shape : {&surface, &refined, &left, &right}) {
            WriteNet(*shape, output);
        }
    }
    N_EndNurbs(&memory);
    return ok && bool(output);
}
#else
bool Edits(const Solid::Surface& surface, unsigned axis, std::ostream& output) {
    const auto refined       = surface.Insert(axis, .375);
    const auto [left, right] = surface.Split(axis, .375);
    for (const auto* shape : {&surface, &refined, &left, &right}) {
        if (!WriteNet(*shape, output)) {
            return false;
        }
    }
    return true;
}
#endif

/**
 * @brief Collects native or reference samples in the same triangular derivative order.
 * @param surface Weighted tensor surface.
 * @param xs U stations.
 * @param ys V stations.
 * @param output Binary Cartesian coordinates.
 * @param rounds Timed passes.
 * @param mode Public position, first derivative or partial derivative entry point.
 * @return True for a complete run.
 */
bool Samples(
    auto&                      surface,
    const std::vector<double>& xs,
    const std::vector<double>& ys,
    std::ostream&              output,
    unsigned                   rounds,
    const std::string&         mode) {
    const bool fourth = mode == "partials";
    const bool first  = mode == "first" || mode == "grid-first";
    for (unsigned pass = 0; pass < rounds; ++pass) {
        const auto start = Clock::now();
#ifdef TS_REFERENCE_SMLIB
        std::vector<NL_POINT> data;
        data.reserve(xs.size() * ys.size() * (fourth ? 15 : first ? 3 : 1));
        NL_POINT  scratch[5][5]{};
        NL_POINT* table[] = {scratch[0], scratch[1], scratch[2], scratch[3], scratch[4]};
        for (auto y : ys) {
            for (auto x : xs) {
                if (!fourth && !first) {
                    if (N_SrfEvalPt(&surface, x, y, NL_LEFT, NL_LEFT, &data.emplace_back())) {
                        return false;
                    }
                    continue;
                }
                const unsigned order = fourth ? 4 : 1;
                if (N_SrfDerivs(&surface, x, y, NL_LEFT, NL_LEFT, NL_TRUE, order, order, table)) {
                    return false;
                }
                for (unsigned k = 0; k <= order; ++k) {
                    for (unsigned l = 0; l <= order - k; ++l) {
                        data.push_back(table[k][l]);
                    }
                }
            }
        }
#else
        std::vector<glm::dvec3>        data;
        std::vector<Solid::SurfaceJet> grid;
        if (mode == "grid-point" || mode == "grid-first") {
            if (!surface.SampleGrid(xs, ys, grid, first ? 1 : 0)) {
                return false;
            }
        } else {
            data.reserve(xs.size() * ys.size() * (fourth ? 15 : first ? 3 : 1));
            for (auto y : ys) {
                for (auto x : xs) {
                    if (fourth) {
                        const auto sample = surface.Partials(x, y);
                        if (!sample) {
                            return false;
                        }
                        for (unsigned k = 0; k <= 4; ++k) {
                            for (unsigned l = 0; l <= 4 - k; ++l) {
                                data.push_back((*sample)[k][l]);
                            }
                        }
                    } else if (mode == "point") {
                        const auto sample = surface.Point(x, y);
                        if (!sample) {
                            return false;
                        }
                        data.push_back(*sample);
                    } else {
                        const auto sample = surface.Jet(x, y, first ? 1 : 0);
                        if (!sample) {
                            return false;
                        }
                        data.push_back(sample->point_);
                        if (first) {
                            data.push_back(sample->dv_);
                            data.push_back(sample->du_);
                        }
                    }
                }
            }
        }
#endif
        const double ms = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        std::cout << "jet " << xs.size() << " " << ys.size() << " " << ms << "\n";
        if (!pass) {
            for (const auto& p : data) {
                Write(output, p);
            }
#ifndef TS_REFERENCE_SMLIB
            for (const auto& sample : grid) {
                Write(output, sample.point_);
                if (first) {
                    Write(output, sample.dv_);
                    Write(output, sample.du_);
                }
            }
#endif
        }
    }
    return bool(output);
}

/**
 * @brief Exercises near-parallel, transverse, boundary and exterior line intervals per leaf.
 * @param low World lower corner.
 * @param high World upper corner.
 * @param out Binary output stream.
 * @param clip Returns a pair of signed parameters or a pair of zeros on a miss.
 */
void Intervals(const auto& low, const auto& high, std::ostream& out, const auto& clip) {
    const double x = (low.x + high.x) * .5, y = (low.y + high.y) * .5, z = (low.z + high.z) * .5;
    const double rays[][6]{
        {    x,           y, z,     0.,     0.,    1.},
        {    x,           y, z,     1.,     0.,    0.},
        {    x,           y, z,    .25,    -.5,   .75},
        {    x,       low.y, z,    -1., 1.e-12,    0.},
        {low.x,      high.y, z, 1.e-11,    -1., -.125},
        {    x, high.y + 1., z,     0.,     0.,   -1.}
    };
    for (const auto& line : rays) {
        const auto interval = clip(line);
        out.write(reinterpret_cast<const char*>(interval.data()), sizeof(double) * 2);
    }
}

#ifdef TS_REFERENCE_SMLIB
/**
 * @brief Writes one record per Bezier leaf of the unmodified SMLib cache.
 * @param node Current node.
 * @param out Binary scalar stream.
 * @return Number of leaves visited.
 */
std::size_t Leaves(SmTreeNode* node, std::ostream& out) {
    if (node->m_pChild1) {
        const auto count = Leaves(node->m_pChild1, out);
        return count + Leaves(node->m_pChild2, out);
    }
    auto*        patch = node->GetBezierPatch();
    const auto&  box   = patch->GetUVDomain();
    const double domain[]{box.GetMin().x, box.GetMin().y, box.GetMax().x, box.GetMax().y};
    out.write(reinterpret_cast<const char*>(domain), sizeof(domain));
    Write(out, node->m_sBBox.GetMin());
    Write(out, node->m_sBBox.GetMax());
    const auto& bounds = patch->GetPseudoBox();
    for (unsigned i = 0; i < 3; ++i) {
        Write(out, bounds.GetBasis(i));
    }
    for (unsigned i = 0; i < 3; ++i) {
        const auto&  range = bounds.GetInterval(i);
        const double extent[]{range.GetMin(), range.GetMax()};
        out.write(reinterpret_cast<const char*>(extent), sizeof(extent));
    }
    auto world = node->m_sBBox;
    auto local = bounds;
    world.ExpandAbsolute(1.e-5);
    local.ExpandAbsolute(1.e-5);
    Intervals(node->m_sBBox.GetMin(), node->m_sBBox.GetMax(), out, [&](const auto& line) {
        SmPoint3d  p(line[0], line[1], line[2]);
        SmVector3d d(line[3], line[4], line[5]);
        ULONG      a = 0, b = 0;
        double     x0, x1, y0, y1;
        world.IntersectLine(p, d, a, x0, x1);
        local.IntersectLine(p, d, b, y0, y1);
        if (!a || !b || smos_Max(x0, y0) > smos_Min(x1, y1)) {
            return std::array<double, 2>{};
        }
        SmExtent1d range(smos_Max(x0, y0), smos_Min(x1, y1));
        range.ExpandAbsolute(2.e-5);
        return std::array<double, 2>{range.GetMin(), range.GetMax()};
    });
    return 1;
}
#endif

/**
 * @brief Processes a sequence of test surfaces in row-major control order.
 * @param input Whitespace-separated fixture stream.
 * @param output Point, two first derivatives and three second derivatives per sample.
 * @param rounds Number of timed conversions of each surface.
 * @param mode Choose single samples, a complete grid, or a rectangular restriction.
 * @return True on a complete parse and successful evaluation.
 */
bool Evaluate(std::istream& input, std::ostream& output, unsigned rounds, const std::string& mode) {
    std::size_t nu, nv, nx, ny;
    unsigned    pu, pv;
#ifdef TS_REFERENCE_SMLIB
    SmContext context;
#endif
    while (input >> nu) {
        if (!(input >> nv >> pu >> pv >> nx >> ny) || !pu || !pv || pu > 16 || pv > 16 ||
            nu <= pu || nv <= pv || nu > 1024 || nv > 1024 || !nx || !ny || nx > 4096 ||
            ny > 4096) {
            return false;
        }
        const auto values = [&](std::size_t count) {
            std::vector<double> result(count);
            for (auto& t : result) {
                if (!mode.starts_with("reverse")) {
                    input >> t;
                    continue;
                }

                // Formatted extraction can set failbit on a representable subnormal knot.
                std::string token;
                char*       end = nullptr;
                input >> token;
                t = std::strtod(token.c_str(), &end);
                if (end == token.c_str() || *end || !std::isfinite(t)) {
                    input.setstate(std::ios::failbit);
                    break;
                }
            }
            return result;
        };
        auto u = values(nu + pu + 1), v = values(nv + pv + 1);
#ifdef TS_REFERENCE_SMLIB
        std::vector<NL_CPOINT>  net(nu * nv);
        std::vector<NL_CPOINT*> rows(nu);
        for (std::size_t i = 0; i < nu; ++i) {
            rows[i] = net.data() + i * nv;
        }
        for (std::size_t j = 0; j < nv; ++j) {
            for (auto* row : rows) {
                input >> row[j].x >> row[j].y >> row[j].z >> row[j].w;
            }
        }
        NL_CNET       controls{NL_INDEX(nu - 1), NL_INDEX(nv - 1), rows.data()};
        NL_KNOTVECTOR uk{NL_INDEX(u.size() - 1), u.data()}, vk{NL_INDEX(v.size() - 1), v.data()};
        NL_SURFACE    surface{&controls, NL_DEGREE(pu), NL_DEGREE(pv), &uk, &vk};
#else
        std::vector<glm::dvec4> net(nu * nv);
        for (auto& h : net) {
            input >> h.x >> h.y >> h.z >> h.w;
        }
        const auto a = Solid::Basis::Create(pu, u), b = Solid::Basis::Create(pv, v);
        if (!a || !b) {
            return false;
        }
        const auto surface = Solid::Surface::Nurbs(*a, *b, net);
        if (!surface) {
            return false;
        }
#endif
        const auto xs = values(nx), ys = values(ny);
        if (!input) {
            return false;
        }
        if (mode == "reverse" || mode == "reverse-raw" || mode == "reverse-checked" ||
            mode == "reverse-in-place") {
            if (!ReversePatch(surface, 0, output, mode, rounds) ||
                !ReversePatch(surface, 1, output, mode, rounds)) {
                return false;
            }
            continue;
        }
        if (mode == "iso" || mode == "iso-checked") {
            for (unsigned fixed = 0; fixed < 2; ++fixed) {
                for (double t : fixed ? ys : xs) {
#ifdef TS_REFERENCE_SMLIB
                    NL_STACKS memory{};
                    N_InitNurbs(&memory);
                    NL_CURVE section{};
                    N_CrvInitArrays(&section);
                    const auto direction = fixed ? NL_UDIR : NL_VDIR;
                    const bool success =
                        !N_SrfExtractIsoCrv(&surface, t, direction, &section, &memory);
                    output.put(char(success));
                    if (success) {
                        const auto count  = fixed ? nu : nv;
                        const auto length = fixed ? u.size() : v.size();
                        if (section.pol->n + 1 != count || section.knt->m + 1 != length ||
                            section.p != (fixed ? pu : pv)) {
                            N_EndNurbs(&memory);
                            return false;
                        }
                        output.write(
                            reinterpret_cast<const char*>(section.knt->U), length * sizeof(double));
                        for (std::size_t i = 0; i < count; ++i) {
                            const auto& point = section.pol->Pw[i];
                            Write(output, point);
                            output.write(reinterpret_cast<const char*>(&point.w), sizeof(double));
                        }
                    }
                    N_EndNurbs(&memory);
#else
                    const auto section = mode == "iso" ? surface.IsoCurve(fixed, t)
                                                       : surface.IsoCurveChecked(fixed, t);
                    output.put(char(bool(section)));
                    if (section) {
                        if (section->Space().Degree() != (fixed ? pu : pv)) {
                            return false;
                        }
                        const auto knots = section->Space().Knots();
                        output.write(
                            reinterpret_cast<const char*>(knots.data()), knots.size_bytes());
                        for (const auto& point : section->Controls()) {
                            Write(output, point);
                            output.write(reinterpret_cast<const char*>(&point.w), sizeof(double));
                        }
                    }
#endif
                }
            }
            continue;
        }
        if (mode == "spans") {
            for (unsigned axis = 0; axis < 2; ++axis) {
                for (double t : axis ? ys : xs) {
                    for (bool left : {false, true}) {
#ifdef TS_REFERENCE_SMLIB
                        NL_INDEX index;
                        if (N_BasisFindSpan(
                                axis ? &vk : &uk,
                                axis ? pv : pu,
                                t,
                                left ? NL_RIGHT : NL_LEFT,
                                &index)) {
                            return false;
                        }
#else
                        const auto index = (axis ? *b : *a).Span(t, left);
#endif
                        const auto span = std::uint32_t(index);
                        output.write(reinterpret_cast<const char*>(&span), sizeof(span));
                    }
                }
            }
            continue;
        }
        if (mode == "cells") {
#ifdef TS_REFERENCE_SMLIB
            const std::unique_ptr<SmBSplineSurface> patch(new (context) SmBSplineSurface(
                nu - 1,
                nv - 1,
                pu,
                pv,
                u.size() - 1,
                v.size() - 1,
                rows.data(),
                u.data(),
                v.data()));
            auto*                                   cache = smsurf_GetSurfaceCache(patch.get());
            if (!cache || !cache->GetTree() || !cache->GetTree()->GetTopNode()) {
                return false;
            }
            const auto count = Leaves(cache->GetTree()->GetTopNode(), output);
#else
            std::vector<Solid::Detail::SurfaceCell> cells;
            if (!Solid::Detail::SurfaceCells(surface, cells)) {
                return false;
            }
            for (const auto& cell : cells) {
                const double domain[]{cell.start_.x, cell.start_.y, cell.end_.x, cell.end_.y};
                output.write(reinterpret_cast<const char*>(domain), sizeof(domain));
                Write(output, cell.low_);
                Write(output, cell.high_);
                for (const auto& axis : cell.axes_) {
                    Write(output, axis);
                }
                for (unsigned i = 0; i < 3; ++i) {
                    const double extent[]{cell.lower_[i], cell.upper_[i]};
                    output.write(reinterpret_cast<const char*>(extent), sizeof(extent));
                }
                Intervals(cell.low_, cell.high_, output, [&](const auto& line) {
                    const auto r = cell.Clip(
                        {line[0], line[1], line[2]}, {line[3], line[4], line[5]}, 1.e-5, 1.e-5);
                    return r ? std::array<double, 2>{r->x, r->y} : std::array<double, 2>{};
                });
            }
            const auto count = cells.size();
#endif
            std::cout << "cells " << count << "\n";
            continue;
        }
        if (mode == "point" || mode == "grid-point" || mode == "jet-point" || mode == "partials" ||
            mode == "first" || mode == "grid-first") {
            if (!Samples(surface, xs, ys, output, rounds, mode)) {
                return false;
            }
            continue;
        }
        if (mode == "edits") {
            if (!Edits(surface, 0, output) || !Edits(surface, 1, output)) {
                return false;
            }
            continue;
        }
#ifndef TS_REFERENCE_SMLIB
        if (mode == "cut") {
            const auto patch = surface.Segment(0, .125, .875).Segment(1, .1875, .8125);
            if (!WriteNet(patch, output)) {
                return false;
            }
            const auto* net = patch.ControlNet();
            std::cout << "cut " << net->basis_[0].Count() << " " << net->basis_[1].Count() << "\n";
            continue;
        }
#endif
        for (unsigned pass = 0; pass < rounds; ++pass) {
            const auto start = Clock::now();
#ifdef TS_REFERENCE_SMLIB
            std::vector<Values> jets;
            jets.reserve(nx * ny);
            NL_POINT  scratch[3][3]{};
            NL_POINT* table[] = {scratch[0], scratch[1], scratch[2]};
            for (double y : ys) {
                for (double x : xs) {
                    if (N_SrfDerivs(&surface, x, y, NL_LEFT, NL_LEFT, NL_TRUE, 2, 2, table) != 0) {
                        return false;
                    }
                    auto&       jet = jets.emplace_back();
                    std::size_t k   = 0;
                    for (const auto& p :
                         {table[0][0],
                          table[1][0],
                          table[0][1],
                          table[2][0],
                          table[1][1],
                          table[0][2]}) {
                        jet[k++] = p.x;
                        jet[k++] = p.y;
                        jet[k++] = p.z;
                    }
                }
            }
#else
            std::vector<Solid::SurfaceJet> jets;
            if (mode == "scalar") {
                jets.reserve(nx * ny);
                for (double y : ys) {
                    for (double x : xs) {
                        const auto jet = surface.Jet(x, y);
                        if (!jet) {
                            return false;
                        }
                        jets.push_back(*jet);
                    }
                }
            } else {
                jets = surface.SampleGrid(xs, ys);
            }
#endif
            const double ms =
                std::chrono::duration<double, std::milli>(Clock::now() - start).count();
            if (jets.size() != nx * ny) {
                return false;
            }
            std::cout << "jet " << nx << " " << ny << " " << ms << "\n";
            if (!pass) {
#ifdef TS_REFERENCE_SMLIB
                output.write(
                    reinterpret_cast<const char*>(jets.data()),
                    std::streamsize(jets.size() * sizeof(Values)));
#else
                for (const auto& j : jets) {
                    for (const auto& p : {j.point_, j.du_, j.dv_, j.duu_, j.duv_, j.dvv_}) {
                        Write(output, p);
                    }
                }
#endif
            }
        }
    }
    return input.eof() && bool(output);
}
}

/**
 * @brief Dispatches kernel and oracle runs from a common command format.
 * @param argc Number of arguments.
 * @param argv Fixture, binary output, rounds and optional chord or scalar flag.
 * @return Zero on successful measurement.
 */
int main(int argc, char** argv) {
    if (argc < 4 || argc > 5) {
        return 1;
    }
    const std::string name = argv[1];
    std::ofstream     output(argv[2], std::ios::binary);
    const auto        rounds = unsigned(std::stoul(argv[3]));
    if (!rounds || !output) {
        return 2;
    }
#ifndef TS_REFERENCE_SMLIB
    if (argc == 5 && (name == "sphere" || name == "torus")) {
        return Mesh(name, output, rounds, std::stod(argv[4])) ? 0 : 3;
    }
#endif
    std::ifstream input(name);
    return input && Evaluate(input, output, rounds, argc == 5 ? argv[4] : "grid") ? 0 : 4;
}
