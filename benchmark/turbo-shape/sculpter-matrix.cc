/**
 * @file sculpter-matrix.cc
 * @brief Replay each preset on open, mixed, disconnected and closed meshes.
 */
#include <convert/soup.h>
#include <sculpter/sculpter.h>
#include <sculpter/stroke/reach.h>
#include <sculpter/brushes/operations.h>
#include <sculpter/geo/geometry.h>
#include <soup/soup.h>
#include <surface/mesh.h>
#include <glm/geometric.hpp>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <limits>
#include <memory>
#include <numbers>
#include <queue>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace {
using namespace XOS::TS;
using namespace XOS::TS::Sculpter;
using Clock = std::chrono::steady_clock;
using Frame = Sculpter::Detail::SculptMesh;

void Check(bool ok, const char* reason) {
    if (!ok) {
        throw std::runtime_error(reason);
    }
}

double Elapsed(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

/**
 * @brief Build closed, open or layered fixtures with known index ordering.
 * @param name Topology to generate.
 * @param n Number of vertices in each row and column of a sheet.
 * @param regular Keep one diagonal throughout except for a rotated polygon start.
 * @return Compact fixture with colors and oriented faces.
 * @throws std::runtime_error If the generated face or corner count is inconsistent.
 * @throws std::bad_alloc If the geometry cannot be allocated.
 */
Soup Fixture(std::string_view name, unsigned n, bool regular = false) {
    const bool     closed   = name == "torus";
    const unsigned layers   = name == "layers" ? 2 : 1;
    const unsigned side     = closed ? n : n - 1;
    const unsigned cells    = side * side * layers;
    const unsigned split    = name == "quads" ? 0 : name == "mixed" ? (cells + 1) / 2 : cells;
    const unsigned vertices = n * n * layers;
    Soup soup(vertices, 0, vertices, 0, 0, 4 * cells + 2 * split, cells + split, cells + split, 0);
    unsigned   f = 0, c = 0;
    const auto polygon = [&](std::initializer_list<unsigned> ids) {
        soup.FacesVerticesStart().View()[f]   = c;
        soup.FacesVerticesCount().View()[f++] = ids.size();
        for (auto v : ids) {
            soup.FacesIndices().View()[c++] = v;
        }
    };
    for (unsigned i = 0; i < vertices; ++i) {
        const unsigned col = i % n, row = (i / n) % n, layer = i / (n * n);
        const double   step = n > 128 ? .012 : .065;
        const double   x = (double(col) - n / 2) * step, y = (double(row) - n / 2) * step;
        const double   u = 2 * std::numbers::pi * col / n, v = 2 * std::numbers::pi * row / n;
        const double   r = 1.2 + .47 * std::cos(v);
        const double   z = .04 * std::cos(10 * x) * std::cos(8 * y) - .12 * layer;
        soup.Vertices().View()[i] =
            closed ? (n > 128 ? 5.f : 1.f) *
                         glm::vec3(r * std::cos(u), r * std::sin(u), .47 * std::sin(v))
                   : glm::vec3(x, y, z);
        soup.VerticesColor().View()[i] = {
            .5 + .4 * std::sin(9 * x), .5 + .3 * std::cos(10 * y), .5 + 2 * z};
        if (row >= side || col >= side) {
            continue;
        }
        const unsigned a = layer * n * n + row * n + (col + 1) % n;
        const unsigned b = layer * n * n + ((row + 1) % n) * n + col;
        const unsigned d = b - col + (col + 1) % n;
        if (!split || (name == "mixed" && ((layer * side + row) * side + col) % 2)) {
            polygon({i, a, d, b});
        } else if (regular && row == 32 && col == 98) {
            /*
             * A cyclic permutation preserves all neighbors and the winding,
             * but invalidates the cached starting corner of a single run.
             */
            polygon({a, d, i});
            polygon({i, d, b});
        } else if (!regular && (row + col) % 2) {
            polygon({i, a, b});
            polygon({a, d, b});
        } else {
            polygon({i, a, d});
            polygon({i, d, b});
        }
    }
    Check(f == cells + split && c == 4 * cells + 2 * split, "bad fixture");
    return soup;
}

/**
 * @brief Independently reconstruct one surface-distance mask with a binary heap.
 * @param mesh Frozen two-layer surface, including the sheet behind the hit.
 * @param patch Reflected centers and the primary hit polygon.
 * @param copy Tip index. Only the primary tip starts at the polygon corners.
 * @param expected Per-vertex reference bits accumulated across tips.
 * @throws std::runtime_error If the fixture fails to exercise both sides of the budget.
 * @throws std::bad_alloc If the reference graph cannot be traversed.
 */
void ReferenceTip(
    const Frame&                       mesh,
    const Sculpter::Detail::Footprint& patch,
    unsigned                           copy,
    std::vector<unsigned>&             expected) {
    /*
     * Keep full distances and explore even outside the brush. This reference
     * shares neither queue scheduling nor pruning with the production walk.
     */
    using Visit        = std::pair<double, Surface::IndexType>;
    const auto& center = patch.centers_[copy];
    const auto  radius = patch.brush_.radius_;
    const auto  point  = [&](Surface::Vertex v) { return Sculpter::Detail::Position(mesh, v); };
    std::vector<double> best(mesh.VerticesSize(), std::numeric_limits<double>::infinity());
    std::priority_queue<Visit, std::vector<Visit>, std::greater<Visit>> pending;
    const auto offer = [&](Surface::Vertex v, double cost) {
        if (cost < best[v.Index()]) {
            best[v.Index()] = cost;
            pending.emplace(cost, v.Index());
        }
    };
    if (!copy) {
        for (auto v : mesh.Vertices(patch.sample_.face_)) {
            offer(v, glm::length(point(v) - center));
        }
    } else {
        /*
         * Resolve ties by a linear scan in the same immutable vertex order.
         */
        double          nearest = radius * radius;
        Surface::Vertex seed;
        for (auto v : *patch.blocks_.order_) {
            const auto d = point(v) - center;
            if (glm::dot(d, d) < nearest) {
                nearest = glm::dot(d, d);
                seed    = v;
            }
        }
        if (seed.IsValid()) {
            offer(seed, std::sqrt(nearest));
        }
    }
    while (!pending.empty()) {
        const auto [cost, id] = pending.top();
        pending.pop();
        if (best[id] != cost) {
            continue;
        }
        const Surface::Vertex v(id);
        for (auto n : mesh.Vertices(v)) {
            offer(n, cost + glm::length(point(n) - point(v)));
        }
    }

    /*
     * Count accepted and disconnected candidates separately to reject empty
     * fixtures. Neither distance nor membership is rounded at the boundary.
     */
    size_t inside = 0, disconnected = 0, overBudget = 0;
    for (auto v : *patch.blocks_.order_) {
        const auto d = point(v) - center;
        if (glm::dot(d, d) < radius * radius) {
            if (best[v.Index()] <= 1.45 * radius) {
                expected[v.Index()] |= 1u << copy;
                ++inside;
            } else if (!std::isfinite(best[v.Index()])) {
                ++disconnected;
            } else {
                ++overBudget;
            }
        }
    }
    Check(inside && disconnected, "missing connected or isolated mirror candidates");
    if (copy & 4) {
        Check(overBudget, "corrugated layer needs an over-budget surface path");
    }
}

/** @brief Compare every slot, including vertices outside the footprint and the hidden sheet. */
size_t Verify(const Frame& before, const Frame& after, Tool tool, size_t limit) {
    Check(before.rings_ == after.rings_, "topology replaced");
    const bool paint   = Sculpter::Detail::IsAttribute(tool);
    size_t     changed = 0;
    for (size_t i = 0; i < after.VerticesSize(); ++i) {
        const auto  v     = Surface::Vertex(i);
        const auto  p     = Sculpter::Detail::Position(after, v);
        const auto  color = after.colors_.Ref(i);
        const float mask  = after.mask_.size() ? after.mask_.Ref(i) : 0.f;
        Check(
            Sculpter::Detail::IsFinite(p) && Sculpter::Detail::IsFinite(glm::dvec3(color)) &&
                mask >= 0 && mask <= 1,
            "non-finite or invalid channel");
        const bool moved = p != Sculpter::Detail::Position(before, v);
        const bool dyed  = color != before.colors_.Ref(i);
        Check(!moved || !paint, "paint moved vertex");
        Check(
            !dyed || (paint && tool != Tool::MASK && tool != Tool::FACE_SET_PAINT),
            "unexpected color edit");
        Check(!mask || tool == Tool::MASK, "unexpected mask edit");
        if (moved) {
            for (auto face : before.Faces(v)) {
                // Independently sum the signed areas of the input and edited polygons.
                const auto area = [face](const Frame& frame) {
                    const auto vertices = frame.Vertices(face);
                    const auto origin   = Sculpter::Detail::Position(frame, vertices.front());
                    glm::dvec3 sum(0.);
                    for (size_t j = 2; j < vertices.size(); ++j) {
                        const auto a = Sculpter::Detail::Position(frame, vertices[j - 1]) - origin;
                        const auto b = Sculpter::Detail::Position(frame, vertices[j]) - origin;
                        sum += glm::cross(a, b);
                    }
                    return sum;
                };
                Check(glm::dot(area(before), area(after)) > 0., "collapsed or flipped face");
            }
        }
        if (moved || dyed || mask) {
            Check(i < limit, "unrelated sheet changed");
            ++changed;
        }
    }
    if (after.groups_.size()) {
        Check(tool == Tool::FACE_SET_PAINT, "unexpected face set edit");
        for (size_t i = 0; i < after.FacesSize(); ++i) {
            if (after.groups_.Ref(i)) {
                Check(
                    after.groups_.Ref(i) == 1 &&
                        after.rings_->corners_[after.rings_->faces_[i]].Index() < limit,
                    "bad face group");
                ++changed;
            }
        }
    }
    Check(changed, "empty edit");
    return changed;
}

/** @brief A second stroke from the same COW version must reproduce every value. */
void CheckRepeat(const Frame& saved, const Frame& replay) {
    const auto equal = [](const auto& a, const auto& b) {
        if (a.size() != b.size()) {
            return false;
        }
        for (size_t i = 0; i < a.size(); ++i) {
            if (a.Ref(i) != b.Ref(i)) {
                return false;
            }
        }
        return true;
    };
    Check(
        saved.rings_ == replay.rings_ && equal(saved.positions_, replay.positions_) &&
            equal(saved.colors_, replay.colors_) && equal(saved.mask_, replay.mask_) &&
            equal(saved.groups_, replay.groups_),
        "nondeterministic brush output");
}

/**
 * @brief Compare translated fans to a copy with direct corner traversal.
 * @param frame Corrugated double sheet with regular rows and one rotated face.
 * @param width Vertex slots per row.
 * @throws std::runtime_error If normal direction, winding or cache coverage changes.
 * @throws std::bad_alloc If the independent topology copy cannot be allocated.
 */
void CheckStencils(const Frame& frame, unsigned width) {
    using namespace Sculpter::Detail;
    auto rings = std::make_shared<Rings>(*frame.rings_);
    rings->stencils_.clear();
    auto direct   = frame;
    direct.rings_ = rings;

    /*
     * A single different start invalidates its entire run. Adjacent rows
     * remain eligible, including the deformed sheet beneath the hit.
     */
    Check(!frame.rings_->FindStencil(Surface::Vertex(32 * width + 90)), "rotated fan cached");
    Check(frame.rings_->FindStencil(Surface::Vertex(34 * width + 90)), "regular fan missed");
    Check(!frame.rings_->FindStencil(Surface::Vertex(34 * width)), "rim fan cached");
    for (auto v : frame.Vertices()) {
        if (!frame.rings_->FindStencil(v)) {
            continue;
        }
        const auto point = Position(frame, v);
        DrawFan    a, b;
        const auto fast = DrawNormal(frame, v, point, a);
        const auto slow = DrawNormal(direct, v, point, b);
        Check(
            fast == slow && a.count_ == b.count_ && a.starts_ == b.starts_ &&
                a.neighbors_ == b.neighbors_,
            "translated fan changed ordered triangle data");
    }
}

/**
 * @brief Exercise two batches of overlapping mirrors with different nearest sheets.
 * @param regular Compare repeated six-edge fans or alternating four- and eight-edge fans.
 * @throws std::runtime_error If a mask differs from the heap walk or an invalid hit passes.
 * @throws std::bad_alloc If the fixture or its traversal cannot be allocated.
 */
void CheckReflections(bool regular) {
    /*
     * All eight spheres contain both sheets. The Z reflections seed the
     * lower layer. Reusing another tip's distance field would paint across it.
     */
    using namespace Sculpter::Detail;
    constexpr unsigned n    = 192;
    auto               soup = Fixture("layers", n, regular);

    /*
     * Corrugate the lower sheet without changing XY coordinates or touching
     * the top sheet. Some Euclidean hits now require a long connected detour.
     */
    for (unsigned i = n * n; i < 2 * n * n; ++i) {
        auto& p = soup.Vertices().View()[i];
        p.z -= .035f * (1.f - std::cos(110.f * p.x));
    }
    Session    session(soup, 2);
    const auto frame = session.Geometry();
    if (regular) {
        CheckStencils(*frame, n);
    } else {
        Check(frame->rings_->stencils_.empty(), "irregular fan table retained");
    }
    const VertexTree tree(*frame);
    Footprint        patch;
    patch.brush_.connected_only_ = true;
    patch.brush_.radius_         = .59;
    patch.count_                 = 8;
    patch.sample_.face_          = Surface::Face(2 * ((n / 2 + 13) * (n - 1) + n / 2 + 18));
    for (auto v : frame->Vertices(patch.sample_.face_)) {
        patch.sample_.center_ += Position(*frame, v) / 3.;
    }
    for (unsigned j = 0; j < patch.count_; ++j) {
        auto& center = patch.centers_[j];
        center       = patch.sample_.center_;
        if (j & 1) {
            center.x = -center.x;
        }
        if (j & 2) {
            center.y = -center.y;
        }
        if (j & 4) {
            center.z = -.12 - center.z;
        }
    }

    /*
     * Test the raw connectivity stage before front-face culling, blending
     * and deformation can hide a missing or extraneous mirror bit.
     */
    auto& blocks     = patch.blocks_;
    blocks.capacity_ = tree.GatherBlocks(
        patch.centers_,
        patch.brush_.radius_,
        DrawBlock::kSize,
        frame->VerticesSize(),
        blocks.ranges_,
        patch.visited_);
    Check(blocks.capacity_ > 8192 && blocks.Bind(tree), "missing reflected blocks");
    std::vector<unsigned> expected(frame->VerticesSize());
    for (unsigned j = 0; j < patch.count_; ++j) {
        ReferenceTip(*frame, patch, j, expected);
    }
    /*
     * Abandoned blocks are scratch. Reusing them in the next query must
     * produce the same masks as a fresh traversal of all eight reflections.
     */
    std::stop_source cancelled;
    cancelled.request_stop();
    Check(
        !GatherReflections(*frame, tree, patch, cancelled.get_token()),
        "cancelled gather accepted partial masks");
    Check(GatherReflections(*frame, tree, patch), "reflected gather failed");
    std::vector<unsigned> actual(frame->VerticesSize());
    for (const auto& block : blocks.active_) {
        for (size_t i = block->first_; i < block->end_; ++i) {
            actual[(*blocks.order_)[i].Index()] = block->copies_[i % DrawBlock::kSize];
        }
    }
    Check(expected == actual, "surface mask differs from independent shortest paths");

    /*
     * A stale face from a previous mesh must not certify a new hit.
     */
    const auto face     = patch.sample_.face_;
    patch.sample_.face_ = Surface::Face(frame->FacesSize());
    Check(!GatherReflections(*frame, tree, patch), "out-of-range hit accepted");
    Check(session.Geometry() == frame && !session.Undo(), "query mutated the source version");

    /*
     * Replay the XY stamp through the public API. Verify checks winding,
     * attributes and isolation of the lower layer. A cancelled repeat must
     * preserve both the original COW version and the existing redo branch.
     */
    patch.sample_.face_    = face;
    patch.sample_.normal_  = {0., 0., 1.};
    patch.sample_.view_    = patch.sample_.normal_;
    patch.brush_.mirror_   = {true, true, false};
    patch.brush_.strength_ = .06;
    Check(session.Apply(patch.brush_, patch.sample_), "mirrored layer stroke rejected");
    const auto after = session.Geometry();
    Verify(*frame, *after, Tool::DRAW, n * n);
    Check(session.Undo() && session.Geometry() == frame, "mirror undo lost the source");
    Check(session.BeginStroke(patch.brush_) && session.Dab(patch.sample_), "mirror replay failed");
    CheckRepeat(*after, *session.Geometry());
    session.CancelStroke();
    Check(
        session.Geometry() == frame && session.Redo() && session.Geometry() == after,
        "mirror cancellation damaged redo");
}

/** @brief Density changes connectivity, so check the editor adapter and both history directions. */
void Density(const Soup& soup, const Brush& brush, const Sample& sample, bool quadWave) {
    auto mesh = Convert::SoupConversion::ToMesh(&soup);
    Check(bool(mesh), "conversion failed");
    Session      session(mesh, 2);
    const size_t initial = mesh->VerticesCount();
    if (quadWave) {
        // The measured Blender preset still smooths even if no edges split.
        Brush relaxed       = brush;
        relaxed.detail_     = .014;
        const auto vertex   = Surface::Vertex(initial / 2 + size_t(std::sqrt(initial)) / 2);
        const auto point    = [&] { return Sculpter::Detail::Position(*mesh, vertex); };
        const auto original = point();
        Check(
            session.Apply(relaxed, sample) && mesh->VerticesCount() == initial &&
                point() != original,
            "missing density relaxation");
        const auto edited = point();
        Check(
            session.Undo() && point() == original && session.Redo() && point() == edited &&
                session.Undo() && point() == original,
            "bad relaxation history");
    }
    const auto start = Clock::now();
    Check(session.Apply(brush, sample), "no refinement");
    const double elapsed = Elapsed(start);
    const size_t after   = mesh->VerticesCount();
    Check(after > initial && mesh->IsManifoldSurface(), "invalid refinement");
    Check(
        session.Undo() && mesh->VerticesCount() == initial && session.Redo() &&
            mesh->VerticesCount() == after && mesh->IsManifoldSurface(),
        "bad refinement history");
    std::printf("%zu,%.4f,pass\n", after - initial, elapsed);
}

/** @brief Each trial starts with identical data. Validate a coherent undo, redo and cancellation.
 */
bool Run(std::string_view name, unsigned n, bool densityOnly) {
    const auto soup = Fixture(name, n);
    Session    session(soup, 2);
    const auto root = session.Geometry();
    bool       ok   = true;
    for (const auto& preset : Presets()) {
        const auto tool = preset.tool_;
        if (n > 128 && densityOnly != (tool == Tool::DENSITY)) {
            continue;
        }
        const bool rim = tool == Tool::BOUNDARY || tool == Tool::BEND_BOUNDARY_CLOTH ||
                         tool == Tool::TWIST_BOUNDARY_CLOTH;
        std::printf(
            "%.*s,%zu,%zu,%.*s,",
            int(name.size()),
            name.data(),
            root->VerticesSize(),
            root->FacesSize(),
            int(preset.name_.size()),
            preset.name_.data());
        std::fflush(stdout);
        try {
            const auto center = Sculpter::Detail::Position(
                *root,
                Surface::Vertex(name == "torus" ? n * n / 4 : (rim ? 0 : n / 2) * n + n / 2));
            Sample sample{
                center, {   0,    0,    1},
                 {.025, .012, .018},
                 .75, .13
            };
            if (tool == Tool::GRAB_SILHOUETTE) {
                sample.normal_ = {1, 0, 0};
            }
            Brush brush(tool, .45);
            brush.strength_ = .3;
            brush.detail_   = n > 128 ? .010 : .058;
            if (name == "layers") {
                const auto hit = session.Raycast(center + glm::dvec3(.001, .001, 1), {0, 0, -1});
                Check(bool(hit), "no ray hit");
                sample.face_          = hit->face_;
                brush.connected_only_ = true;
            }
            if (tool == Tool::DENSITY) {
                Check(!session.BeginStroke(brush), "fixed geometry accepted refinement");
                Density(soup, brush, sample, name == "quads" && n > 128);
                continue;
            }
            const bool seed = tool == Tool::ERASE_DISPLACEMENT || tool == Tool::SMEAR_DISPLACEMENT;
            if (seed) {
                Brush draw(Tool::DRAW, .3);
                draw.connected_only_ = brush.connected_only_;
                Check(session.Apply(draw, sample), "failed to seed");
            }
            const auto   before  = session.Geometry();
            const auto   start   = Clock::now();
            const bool   changed = session.Apply(brush, sample);
            const double elapsed = Elapsed(start);
            if (rim && name == "torus") {
                Check(
                    !changed && session.Geometry() == root && !session.UndoCount(),
                    "closed mesh boundary");
                std::printf("0,%.4f,expected_no_rim\n", elapsed);
                continue;
            }
            Check(changed, "sample rejected");
            const auto   after = session.Geometry();
            const size_t edits = Verify(*before, *after, tool, n * n);
            Check(
                session.Undo() && session.Geometry() == before && session.Redo() &&
                    session.Geometry() == after,
                "bad history");
            Check(
                session.Undo() && session.BeginStroke(brush) && session.Dab(sample),
                "repeat failed");
            CheckRepeat(*after, *session.Geometry());
            session.CancelStroke();
            Check(
                session.Geometry() == before && session.Redo() && session.Geometry() == after,
                "cancel damaged redo");
            if (n <= 128 || tool == Tool::DRAW) {
                auto output = session.ToSoup();
                Check(output && output->IsManifoldSurface(), "invalid export");
            }
            Check(
                session.Undo() && (!seed || session.Undo()) && session.Geometry() == root,
                "dirty root");
            std::printf("%zu,%.4f,pass\n", edits, elapsed);
        } catch (const std::exception& e) {
            std::fprintf(
                stderr,
                "%.*s %.*s %s\n",
                int(name.size()),
                name.data(),
                int(preset.name_.size()),
                preset.name_.data(),
                e.what());
            std::puts("0,0,failed");
            session.CancelStroke();
            while (session.UndoCount() && session.Undo()) {
            }
            ok = false;
        }
    }
    for (size_t i = 0; i < root->VerticesSize(); ++i) {
        Check(
            Sculpter::Detail::Position(*root, Surface::Vertex(i)) ==
                    glm::dvec3(soup.Vertices().View()[i]) &&
                root->colors_.Ref(i) == soup.VerticesColor().View()[i],
            "root changed in place");
    }
    return ok;
}
}

int main(int argc, char** argv) {
    std::puts("shape,vertices,faces,brush,edits,stamp_ms,status");
    if (argc > 1 && argc <= 3) {
        const std::string_view mode(argv[1]);
        if (mode == "dense" || mode == "density") {
            const std::string_view shape = argc == 3 ? argv[2] : "triangles";
            unsigned               n     = 2240;
            if (shape == "quads") {
                n = 3164;
            } else if (shape == "mixed") {
                n = 2584;
            } else if (shape == "layers") {
                n = 1584;
            } else if (shape != "triangles" && shape != "torus") {
                return 2;
            }
            return Run(shape, n, mode == "density") ? 0 : 1;
        }
        return 2;
    }
    if (argc != 1) {
        return 2;
    }
    CheckReflections(false);
    CheckReflections(true);
    bool ok = true;
    for (auto name : {"triangles", "quads", "mixed", "layers", "torus"}) {
        ok = Run(name, 64, false) && ok;
    }
    return ok ? 0 : 1;
}
