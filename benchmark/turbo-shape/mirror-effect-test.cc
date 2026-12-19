/**
 * @file mirror-effect-test.cc
 * @brief Checks absolute mirror results against analytic copies, oriented corners and box extents.
 */

#include "doctor-fixtures.h"
#include "surface-operator-rollback.h"

#include <surface/modifier/mirror-editor.h>

#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <stdexcept>
#include <vector>

namespace {

using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;
using Model = std::shared_ptr<Mesh>;
using Key   = std::array<Scalar, 3>;

/**
 * @brief Turns test mask bits into X, Y, Z flags.
 * @param bits Enabled coordinate directions.
 * @return Independent boolean for each axis.
 */
glm::bvec3 Axes(unsigned bits) {
    return {bool(bits & 1), bool(bits & 2), bool(bits & 4)};
}

/**
 * @brief Predicts a point directly from its control coordinates, without modifier code.
 * @param point Authored or analytically displaced coordinate.
 * @param pivot Mirror origin in model space.
 * @param copy Subset of reflected axes.
 * @return Exact dyadic coordinates of the point in this copy.
 */
Key Reflect(const Point& point, glm::dvec3 pivot, unsigned copy) {
    Key key{};
    for (int i = 0; i < 3; ++i) {
        key[i] = copy & (1u << i) ? Scalar(2 * pivot[i] - point[i]) : point[i];
    }
    return key;
}

/**
 * @brief Checks each directed side, welded vertex identity, incoming tag, color and UV.
 * @param control Expected cage. It comes from the fixture and the requested translation.
 * @param output Evaluated preview, committed mesh or display after restoring a version.
 * @param mirror Modifier settings.
 * @param axes Nonempty set of reflection planes.
 */
void CheckCopies(const Mesh& control, const Model& output, const Mirror& mirror, unsigned axes) {
    RequireSurface(bool(output), "Missing mirrored surface");
    CheckManifold(*output, 0, 2);
    const auto copies = 1u << std::popcount(axes);
    RequireSurface(output->FacesCount() == copies * control.FacesCount(), "Unexpected face copies");
    std::map<Key, Vertex> byPoint;
    for (auto v : output->Vertices()) {
        const auto key = Reflect(output->GetPosition(v), mirror.origin_, 0);
        RequireSurface(byPoint.emplace(key, v).second, "Duplicate seam vertex");
    }
    const auto id = [&](Vertex v, unsigned copy) {
        const auto key = Reflect(control.GetPosition(v), mirror.origin_, copy);
        RequireSurface(byPoint.contains(key), "Incorrect reflected coordinate");
        return byPoint.at(key);
    };

    const auto  vin    = control.GetVertexProperty<uint32_t>("v:sample");
    const auto  ein    = control.GetEdgeProperty<uint32_t>("e:sample");
    const auto  hin    = control.GetHalfedgeProperty<uint32_t>("h:sample");
    const auto  fin    = control.GetFaceProperty<uint32_t>("f:sample");
    const auto  color  = control.GetVertexProperty<glm::vec3>("v:topo:color");
    const auto  uv     = control.GetHalfedgeProperty<glm::vec2>("h:topo:uv");
    const auto& result = *output;
    const auto  vout   = result.GetVertexProperty<uint32_t>("v:sample");
    const auto  eout   = result.GetEdgeProperty<uint32_t>("e:sample");
    const auto  hout   = result.GetHalfedgeProperty<uint32_t>("h:sample");
    const auto  fout   = result.GetFaceProperty<uint32_t>("f:sample");
    const auto  colors = result.GetVertexProperty<glm::vec3>("v:topo:color");
    const auto  chart  = result.GetHalfedgeProperty<glm::vec2>("h:topo:uv");
    RequireSurface(vout && eout && hout && fout && colors && chart, "Lost a mirror property");
    std::set<unsigned> found;
    for (unsigned copy = 0; copy < 8; ++copy) {
        if ((copy & axes) != copy) {
            continue;
        }
        const bool reverse = std::popcount(copy) % 2 != 0;
        for (auto face : control.Faces()) {
            Face target;
            for (auto h : control.Halfedges(face)) {
                const auto edge   = reverse ? control.NextHalfedge(h) : h;
                const auto from   = reverse ? control.ToVertex(edge) : control.FromVertex(edge);
                const auto v      = control.ToVertex(h);
                const auto corner = result.FindHalfedge(id(from, copy), id(v, copy));
                RequireSurface(corner.IsValid(), "Missing or reversed side");
                const auto f = result.GetFace(corner);
                RequireSurface(
                    f.IsValid() && (!target.IsValid() || target == f), "Wrong face loop");
                target        = f;
                const auto to = result.ToVertex(corner);
                RequireSurface(
                    vout[to] == vin[v] && colors[to] == color[v], "Incorrect vertex attributes");
                RequireSurface(
                    eout[result.GetEdge(corner)] == ein[control.GetEdge(edge)],
                    "Incorrect edge tag");
                RequireSurface(
                    hout[corner] == hin[h] && fout[f] == fin[face], "Incorrect face or corner tag");
                auto expected = uv[h];
                if (reverse && mirror.flip_u_) {
                    expected.x = 1 - expected.x;
                }
                if (reverse && mirror.flip_v_) {
                    expected.y = 1 - expected.y;
                }
                RequireSurface(chart[corner] == expected, "Incorrect reflected UV");
            }
            RequireSurface(
                found.insert(target.Index()).second &&
                    result.Valence(target) == control.Valence(face),
                "Incorrect reflected polygon");
        }
    }
    RequireSurface(found.size() == result.FacesCount(), "Unaccounted mirror faces");
}

/**
 * @brief Creates an open box sector, dropping the lids at the active planes.
 * @param mirror Model-space reflection planes.
 * @param far Corner opposite the intersection of all three coordinate planes.
 * @return Labeled cage with intentionally discontinuous UV charts.
 */
Model Sector(const Mirror& mirror, glm::vec3 far) {
    auto            control = std::make_shared<Mesh>();
    const glm::vec3 pivot(mirror.origin_);
    Solids::Box(*control, glm::min(pivot, far), glm::max(pivot, far));
    std::vector<Face> lids;
    for (auto face : control->Faces()) {
        auto planes = mirror.axes_;
        for (auto v : control->Vertices(face)) {
            for (int d = 0; d < 3; ++d) {
                planes[d] = planes[d] && control->GetPosition(v)[d] == pivot[d];
            }
        }
        if (glm::any(planes)) {
            lids.push_back(face);
        }
    }
    RequireSurface(control->TryDeleteFaces(lids), "Could not create sector");
    CheckManifold(*control, 1, 1);
    LabelSurface(*control, 43);
    AddHistoryAttributes(*control);
    auto corners = control->GetHalfedgeProperty<glm::vec2>("h:topo:uv");
    for (auto h : control->Halfedges()) {
        corners.Set(h, {float(h.Index() + 1) / 32, float(27 - h.Index()) / 32});
    }
    return control;
}

/**
 * @brief Moves one seam point, checks the prepared preview and replays both committed states.
 * @param axes Reflection mask.
 * @param signs Side of each enabled plane occupied by the control.
 * @param flags Independent clipping, texture and merge tolerance switches.
 */
void Exercise(unsigned axes, unsigned signs, unsigned flags) {
    Mirror mirror;
    mirror.axes_           = Axes(axes);
    mirror.origin_         = {4, -2, .5};
    mirror.flip_u_         = flags & 1;
    mirror.flip_v_         = flags & 2;
    mirror.clipping_       = flags & 4;
    mirror.merge_distance_ = flags & 8 ? 0 : 1. / 512;
    mirror.require_closed_ = true;
    const glm::vec3 pivot(mirror.origin_);
    const auto      span  = glm::vec3(signs & 1 ? -2 : 2, signs & 2 ? -3 : 3, signs & 4 ? -4 : 4);
    auto            mesh  = Sector(mirror, pivot + span);
    const auto      start = mesh->MakeSnapshot();
    const HistoryEvidence original(*mesh);
    History               history(mesh, 2);
    const auto            before = history.MakeSnapshot();
    MirrorEditor          editor(mesh, mirror);
    CheckCopies(*start, editor.Preview(), mirror, axes);
    auto applied = mesh->MakeSnapshot();
    RequireSurface(mirror.Apply(*applied), "Failed to apply valid mirror");
    CheckCopies(*start, applied, mirror, axes);

    const auto axis  = std::countr_zero(axes);
    const auto along = (axis + 1) % 3;
    Vertex     selected;
    for (auto v : mesh->Vertices()) {
        const auto p = mesh->GetPosition(v);
        if (p[axis] == pivot[axis] && p[along] == pivot[along] + span[along] &&
            p[3 - axis - along] != pivot[3 - axis - along]) {
            selected = v;
        }
    }
    RequireSurface(selected.IsValid() && editor.PrepareTransform(), "Cannot prepare seam motion");
    const std::array selection{selected};
    glm::mat4        translate(1.f);
    translate[3][along] = span[along] / 16;
    if (mirror.clipping_) {
        translate[3][axis] = span[axis] / 8;
    }
    auto expected = mesh->MakeSnapshot();
    auto p        = expected->GetPosition(selected);
    p[along] += translate[3][along];
    expected->SetPosition(selected, p);
    const auto preview = editor.PreviewTransform(selection, translate);
    CheckCopies(*expected, preview, mirror, axes);
    original.Verify(*mesh);
    RequireSurface(editor.Transform(selection, translate), "Seam transform rejected");
    CheckManifold(*mesh, 1, 1);
    RequireSurface(
        SurfaceState(*mesh) == SurfaceState(*expected), "Clipping moved an unintended point");
    CheckCopies(*expected, editor.Preview(), mirror, axes);
    const HistoryEvidence moved(*mesh);
    const auto            after = history.MakeSnapshot();
    RequireSurface(history.Rollback(before), "Missing mirror parent");
    original.Verify(*mesh);
    CheckCopies(*start, editor.Preview(), mirror, axes);
    RequireSurface(history.Rollback(after), "Missing mirror result");
    moved.Verify(*mesh);
    CheckCopies(*expected, editor.Preview(), mirror, axes);
    original.Verify(*start);
}

/**
 * @brief Rejects a shifted cap, internal wall, wrong trim side or inverted boundary.
 * @param axes Enabled axes, including already open halves.
 * @param trim Axes cutting the asymmetric solid.
 * @param flip Axes retaining the negative side.
 */
void Bisect(unsigned axes, unsigned trim, unsigned flip) {
    Mirror mirror;
    mirror.axes_           = Axes(axes);
    mirror.origin_         = {1, -2, .5};
    mirror.bisect_         = Axes(trim);
    mirror.flip_           = Axes(flip);
    mirror.require_closed_ = true;
    const glm::vec3 center(mirror.origin_);
    auto            low  = center - glm::vec3(1, 2, 3);
    auto            high = center + glm::vec3(4, 5, 6);
    for (int i = 0; i < 3; ++i) {
        if (mirror.axes_[i] && !mirror.bisect_[i]) {
            low[i] = center[i];
        }
    }
    auto source = std::make_shared<Mesh>();
    Solids::Box(*source, low, high);
    LabelSurface(*source, 41);
    AddHistoryAttributes(*source);
    const HistoryEvidence input(*source);
    auto                  reject = mirror;
    reject.bisect_               = glm::bvec3(false);
    RequireSurface(!reject.Apply(*source), "Untrimmed crossing committed");
    input.Verify(*source);
    auto mesh = mirror.Preview(*source);
    input.Verify(*source);
    RequireSurface(bool(mesh), "Bisect failed on rectangular input");
    CheckManifold(*mesh, 0, 2);
    for (int i = 0; i < 3; ++i) {
        if (mirror.axes_[i]) {
            const auto half = mirror.flip_[i] ? center[i] - low[i] : high[i] - center[i];
            low[i]          = center[i] - half;
            high[i]         = center[i] + half;
        }
    }

    std::array<double, 6> area{};
    std::set<Key>         unique;
    for (auto v : mesh->Vertices()) {
        const auto p = mesh->GetPosition(v);
        RequireSurface(
            unique.insert(Reflect(p, mirror.origin_, 0)).second, "Bisect seam duplicate");
        for (int i = 0; i < 3; ++i) {
            RequireSurface(p[i] >= low[i] && p[i] <= high[i], "Bisect kept the wrong side");
        }
    }
    for (auto f : mesh->Faces()) {
        glm::dvec3 vector(0);
        glm::bvec3 minimum(true), maximum(true);
        for (auto h : mesh->Halfedges(f)) {
            const auto a = mesh->GetPosition(mesh->FromVertex(h));
            const auto b = mesh->GetPosition(mesh->ToVertex(h));
            vector += glm::cross(glm::dvec3(a[0], a[1], a[2]), glm::dvec3(b[0], b[1], b[2]));
            for (int i = 0; i < 3; ++i) {
                minimum[i] = minimum[i] && a[i] == low[i];
                maximum[i] = maximum[i] && a[i] == high[i];
            }
        }
        int sides = 0;
        for (int i = 0; i < 3; ++i) {
            if (minimum[i] || maximum[i]) {
                RequireSurface((maximum[i] ? 1 : -1) * vector[i] > 0, "Wrong wall orientation");
                area[2 * i + int(maximum[i])] += .5 * std::abs(vector[i]);
                ++sides;
            }
        }
        RequireSurface(sides == 1, "Internal bisect wall or missing corner");
    }
    const auto size = high - low;
    for (int i = 0; i < 3; ++i) {
        const double expected = size[(i + 1) % 3] * size[(i + 2) % 3];
        RequireSurface(
            area[2 * i] == expected && area[2 * i + 1] == expected, "Incorrect retained extent");
    }
}

/**
 * @brief Pulls a complete seam off its plane at, above and below the strict weld radius.
 * @param axis Axis normal to the seam.
 * @param clip Pin the two seam endpoints.
 * @param displacement Requested signed normal movement.
 */
void Detach(int axis, bool clip, float displacement) {
    Mirror mirror;
    mirror.axes_           = Axes(1u << axis);
    mirror.clipping_       = clip;
    mirror.merge_distance_ = 1. / 128;
    auto       mesh        = std::make_shared<Mesh>();
    const auto point       = [&](float x, float y) {
        Point p(0);
        p[axis]           = x;
        p[(axis + 1) % 3] = y;
        return p;
    };
    const float sign = displacement < 0 ? -1.f : 1.f;
    const auto  a = mesh->AddVertex(point(0, 0)), b = mesh->AddVertex(point(sign, 0));
    const auto  c = mesh->AddVertex(point(sign, 2)), d = mesh->AddVertex(point(0, 2));
    RequireSurface(mesh->AddQuad(a, b, c, d).IsValid(), "Missing seam fixture");
    LabelSurface(*mesh, 79);
    AddHistoryAttributes(*mesh);
    History               history(mesh, 1);
    const HistoryEvidence initial(*mesh);
    const auto            before = history.MakeSnapshot();
    MirrorEditor          editor(mesh, mirror);
    const std::array      selection{a, d};
    glm::mat4             move(1);
    move[3][axis]     = displacement;
    const bool shared = clip || 2 * std::abs(displacement) < mirror.merge_distance_;
    const auto check  = [&](const Model& result) {
        RequireSurface(bool(result), "Open mirror disappeared");
        CheckManifold(*result, shared ? 1 : 2, shared ? 1 : 2);
        RequireSurface(
            result->VerticesCount() == (shared ? 6 : 8) && result->FacesCount() == 2,
            "Incorrect weld threshold");
        std::set<Key> expected;
        for (float y : {0.f, 2.f}) {
            for (float side : {1.f, -1.f}) {
                expected.insert(Reflect(point(side, y), {}, 0));
                expected.insert(Reflect(point(shared ? 0.f : side * displacement, y), {}, 0));
            }
        }
        for (auto v : result->Vertices()) {
            RequireSurface(
                expected.erase(Reflect(result->GetPosition(v), {}, 0)) == 1,
                "Moved a different seam endpoint");
        }
        RequireSurface(expected.empty(), "Missing mirrored endpoint");
    };
    RequireSurface(editor.PrepareTransform(), "Cannot prepare open transform");
    check(editor.PreviewTransform(selection, move));
    initial.Verify(*mesh);
    RequireSurface(editor.Transform(selection, move), "Failed to move seam");
    CheckManifold(*mesh, 1, 1);
    RequireSurface(
        mesh->GetPosition(a) == point(clip ? 0.f : displacement, 0) &&
            mesh->GetPosition(d) == point(clip ? 0.f : displacement, 2),
        "Clipping changed cage incorrectly");
    check(editor.Preview());
    const HistoryEvidence edited(*mesh);
    mirror.require_closed_ = true;
    RequireSurface(!mirror.Apply(*mesh), "Open sheet accepted as a solid");
    edited.Verify(*mesh);
    RequireSurface(history.Rollback(before), "Lost open sheet");
    initial.Verify(*mesh);
}

/**
 * @brief Checks every corner of the selected inset and extruded cap at its analytic target.
 * @param axes Active X, Y and Z bits.
 * @param axis Outward normal of the selected face.
 * @param clip Omit seam walls from the authored extrusion.
 * @param border Include the open edges in the inset.
 */
void Region(unsigned axes, int axis, bool clip, bool border) {
    Mirror mirror;
    mirror.axes_           = Axes(axes);
    mirror.origin_         = {1, -2, .5};
    mirror.require_closed_ = true;
    mirror.clipping_       = clip;
    const glm::vec3 low(mirror.origin_), high = low + glm::vec3(2, 3, 4);
    auto            mesh = Sector(mirror, high);
    Face            selected;
    for (auto f : mesh->Faces()) {
        bool cap = true;
        for (auto v : mesh->Vertices(f)) {
            cap = cap && mesh->GetPosition(v)[axis] == high[axis];
        }
        if (cap) {
            selected = f;
        }
    }
    RequireSurface(selected.IsValid(), "No outer cap");
    const std::array faces{selected};
    const int        b = (axis + 1) % 3, c = (axis + 2) % 3;
    const auto       minimum = [&](int i) {
        return low[i] + ((border || !mirror.axes_[i]) ? .125f : 0.f);
    };
    const auto check = [&](float height) {
        CheckManifold(*mesh, 1, 1);
        std::set<Key> corners;
        for (auto x : {minimum(b), high[b] - .125f}) {
            for (auto y : {minimum(c), high[c] - .125f}) {
                Key key{};
                key[axis] = high[axis] + height;
                key[b]    = x;
                key[c]    = y;
                corners.insert(key);
            }
        }
        for (auto v : mesh->Vertices(selected)) {
            RequireSurface(
                corners.erase(Reflect(mesh->GetPosition(v), {}, 0)) == 1, "Wrong cap coordinate");
        }
        RequireSurface(corners.empty(), "Incomplete cap");
    };
    MirrorEditor          editor(mesh, mirror);
    History               history(mesh, 3);
    const HistoryEvidence root(*mesh);
    const auto            first = history.MakeSnapshot();
    RequireSurface(editor.Inset(faces, .125f, border), "Cap inset failed");
    check(0);
    const HistoryEvidence inset(*mesh);
    const auto            middle = history.MakeSnapshot();
    const auto            flat   = editor.Preview();
    RequireSurface(bool(flat), "Missing inset preview");
    CheckManifold(*flat, 0, 2);
    const HistoryEvidence flatState(*flat);
    RequireSurface(editor.Extrude(faces, .25f), "Cap extrusion failed");
    check(.25f);
    const HistoryEvidence raised(*mesh);
    const auto            final   = history.MakeSnapshot();
    const auto            display = editor.Preview();
    RequireSurface(bool(display), "Missing extruded display");
    CheckManifold(*display, 0, 2);
    const HistoryEvidence visible(*display);
    const auto            area   = (high[b] - .125 - minimum(b)) * (high[c] - .125 - minimum(c));
    const auto            copies = 1u << std::popcount(axes);
    const auto            volume = copies * (24. + .25 * area);
    RequireSurface(
        std::abs(Solids::Volume(*display) - volume) < 1.e-6 * volume, "Wrong extrusion volume");
    for (auto f : display->Faces()) {
        auto planes = mirror.axes_;
        for (auto v : display->Vertices(f)) {
            for (int i = 0; i < 3; ++i) {
                planes[i] = planes[i] && display->GetPosition(v)[i] == low[i];
            }
        }
        RequireSurface(!glm::any(planes), "Retained an internal seam wall");
    }
    RequireSurface(history.Rollback(first), "Missing original cage");
    root.Verify(*mesh);
    RequireSurface(history.Rollback(middle), "Missing inset");
    inset.Verify(*mesh);
    auto restored = editor.Preview();
    RequireSurface(bool(restored), "Missing inset after undo");
    flatState.Verify(*restored);
    RequireSurface(history.Rollback(final), "Missing extrusion");
    raised.Verify(*mesh);
    restored = editor.Preview();
    RequireSurface(bool(restored), "Missing extrusion after redo");
    visible.Verify(*restored);
}

/**
 * @brief Proves the effect comparison detects errors even when topology and counts stay valid.
 */
void CheckCounterexamples() {
    Mirror mirror;
    mirror.axes_       = Axes(3);
    mirror.flip_u_     = true;
    auto       control = Sector(mirror, {2, 3, 4});
    const auto valid   = mirror.Preview(*control);
    CheckCopies(*control, valid, mirror, 3);
    const auto reject = [&](const auto& change) {
        const auto altered = valid->MakeSnapshot();
        change(*altered);
        CheckManifold(*altered, 0, 2);
        try {
            CheckCopies(*control, altered, mirror, 3);
        } catch (const std::runtime_error&) {
            return;
        }
        throw std::runtime_error("Undetected error on a manifold output");
    };
    reject([](Mesh& mesh) {
        const auto v = *mesh.Vertices().begin();
        mesh.SetPosition(v, mesh.GetPosition(v) + Point(.125, 0, 0));
    });
    reject([](Mesh& mesh) {
        mesh.GetHalfedgeProperty<glm::vec2>("h:topo:uv").Set(*mesh.Halfedges().begin(), {-1, -1});
    });
    reject([](Mesh& mesh) {
        mesh.GetEdgeProperty<uint32_t>("e:sample").Set(*mesh.Edges().begin(), 0);
    });
    reject([](Mesh& mesh) {
        mesh.GetFaceProperty<uint32_t>("f:sample").Set(*mesh.Faces().begin(), 0);
    });
    CheckCopies(*control, valid, mirror, 3);
}

}

/**
 * @brief Runs all active axis subsets, both control sides and independent mode switches.
 * @return Nonzero with a reproducible case on the first discrepancy.
 */
int main() {
    unsigned count = 0;
    for (unsigned axes = 1; axes < 8; ++axes) {
        for (unsigned signs = 0; signs < 8; ++signs) {
            if ((signs & axes) != signs) {
                continue;
            }
            for (unsigned flags = 0; flags < 16; ++flags) {
                try {
                    Exercise(axes, signs, flags);
                    ++count;
                } catch (const std::exception& error) {
                    std::fprintf(
                        stderr,
                        "Mirror axes=%u signs=%u flags=%u failed: %s\n",
                        axes,
                        signs,
                        flags,
                        error.what());
                    return 1;
                }
            }
        }
    }
    unsigned bisects = 0, regions = 0, seams = 0;
    try {
        CheckCounterexamples();
        for (unsigned axes = 1; axes < 8; ++axes) {
            for (unsigned trim = axes; trim; trim = (trim - 1) & axes) {
                for (unsigned flip = 0; flip < 8; ++flip) {
                    if ((flip & trim) == flip) {
                        Bisect(axes, trim, flip);
                        ++bisects;
                    }
                }
            }
            for (int axis = 0; axis < 3; ++axis) {
                for (bool clip : {false, true}) {
                    for (bool border : {false, true}) {
                        Region(axes, axis, clip, border);
                        ++regions;
                    }
                }
            }
        }
        for (int axis = 0; axis < 3; ++axis) {
            for (bool clip : {false, true}) {
                for (float step : {-2.f, -1.f, -.5f, .5f, 1.f, 2.f}) {
                    Detach(axis, clip, step / 256);
                    ++seams;
                }
            }
        }
    } catch (const std::exception& error) {
        std::fprintf(
            stderr,
            "Mirror failed after %u bisects, %u regions, %u seams: %s\n",
            bisects,
            regions,
            seams,
            error.what());
        return 1;
    }
    std::printf("copies,bisects,regions,seams\n%u,%u,%u,%u\n", count, bisects, regions, seams);
}
