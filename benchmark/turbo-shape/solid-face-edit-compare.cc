/**
 * @file solid-face-edit-compare.cc
 * @brief Replays identical support edits against SMLib and the independent held kernel.
 */

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <SmAxis2Placement.h>
#include <SmBrep.h>
#include <SmCurve.h>
#include <SmSurface.h>
#include <SmEdge.h>
#include <SmEdgeuse.h>
#include <SmFace.h>
#include <SmFaceuse.h>
#include <SmLoopuse.h>
#include <SmOffsetExecutive.h>
#include <SmPrimitiveCreation.h>
#include <SmVertex.h>
#include <SmVertexuse.h>
#else
#include <solid/held/held-kernel.h>
#endif

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Point = std::array<double, 3>;
using Ring  = std::vector<Point>;
using Face  = std::vector<Ring>;
using Clock = std::chrono::steady_clock;

/**
 * @brief Stops the comparison on a broken input fixture.
 * @param ok Required precondition.
 */
void Require(bool ok) {
    if (!ok) {
        throw std::runtime_error("face edit fixture");
    }
}

#ifdef TS_REFERENCE_SMLIB
/**
 * @brief Reads each trim in the supplied incidence order, including holes.
 * @param side Reference face use.
 * @return Directed trim rings.
 */
Face Trims(SmFaceuse& side) {
    SmTArray<SmLoopuse*> loops;
    side.GetLoopuses(loops);
    Face result;
    for (auto* loop : loops) {
        SmTArray<SmEdgeuse*> uses;
        loop->GetEdgeuses(uses);
        auto& ring = result.emplace_back();
        for (auto* use : uses) {
            const auto p = use->GetVertexuse()->GetVertex()->GetPoint();
            ring.push_back({p.x, p.y, p.z});
        }
    }
    return result;
}

/**
 * @brief Moves the right support about the bottom hinge, or translates selected supports.
 * @param context SMLib allocation domain.
 * @param source Editable box.
 * @param selected Chosen right and optionally top face.
 * @param distance Shift along the outward normal.
 * @param angle Inward inclination in radians.
 * @return Original operation status.
 */
SmStatus Replace(
    const SmContext&   context,
    SmBrep&            source,
    SmTArray<SmFace*>& selected,
    double             distance,
    double             angle) {
    SmTArray<SmSurface*> surfaces;
    const auto           c = std::cos(angle), s = std::sin(angle);
    for (auto* face : selected) {
        SmSurface* support = nullptr;
        Require(face->GetSurface()->CopyAndAddAnalytics(context, support) == SM_SUCCESS);
        const auto ring = Trims(*face->GetUpwardFaceuse()).front();
        const bool right =
            std::ranges::all_of(ring, [&](Point p) { return p[0] == ring.front()[0]; });
        const double           x = right ? ring.front()[0] : 0.;
        const SmAxis2Placement map(
            right ? x - x * c + distance : 0., 0., right ? -x * s : distance, c, 0., s, 0., 1., 0.);
        Require(support->Transform(map) == SM_SUCCESS);
        surfaces.Add(support);
    }
    return source.LocalOperation(selected, surfaces);
}
#else
using namespace XOS::TS::Solid;
#endif

/**
 * @brief Emits the operation status, elapsed time, incidence and every binary64 corner.
 * @param op Operation name.
 * @param size Box dimensions.
 * @param d Distance in model units or draft angle in radians.
 */
void Run(const std::string& op, Point size, double d) {
    const auto [x, y, z]       = size;
    const bool        two      = op == "pair" || op == "fold" || op == "corner";
    const bool        sheet    = op == "thicken" || op == "fold";
    const bool        shell    = op == "shell" || op == "corner";
    bool              closed   = false;
    std::size_t       vertices = 0, edges = 0;
    std::vector<Face> boundary;
    std::uint64_t     inward = 0;
#ifdef TS_REFERENCE_SMLIB
    SmContext               context;
    std::unique_ptr<SmBrep> source(new (context) SmBrep());
    SmPrimitiveCreation     create(source->GetInfiniteRegion());
    Require(
        create.CreateBox(x, y, z, SmAxis2Placement(0., 0., 0., 1., 0., 0., 0., 1., 0.)) ==
        SM_SUCCESS);
    SmTArray<SmFace*> faces, selected;
    source->GetFaces(faces);
    for (auto* face : faces) {
        const auto ring = Trims(*face->GetUpwardFaceuse()).front();
        if (std::ranges::all_of(ring, [&](Point p) { return p[0] == x; }) ||
            (two && std::ranges::all_of(ring, [&](Point p) { return p[2] == z; }))) {
            selected.Add(face);
        }
    }
    Require(selected.GetSize() == 1u + two);
    if (sheet) {
        std::unique_ptr<SmBrep> copy(new (context) SmBrep());
        Require(source->CopyFaces(selected, copy.get()) == SM_SUCCESS);
        source = std::move(copy);
    }
    SmBrep*    out    = nullptr;
    SmStatus   status = SM_ERR;
    const auto start  = Clock::now();
    if (sheet || shell) {
        SmTArray<SmFace*> none;
        SmBoolean         consumed = FALSE;
        status                     = SmOffsetExecutive::ShellBrep(
            context,
            source.get(),
            sheet ? d : -d,
            TRUE,
            TRUE,
            TRUE,
            sheet ? none : selected,
            out,
            consumed);
        if (consumed) {
            source.release();
        }
    } else if (op == "tool") {
        status = SmOffsetExecutive::OffsetBrep(context, source.get(), d, TRUE, TRUE, out);
    } else {
        status = Replace(
            context,
            *source,
            selected,
            op == "draft" ? 0. : d,
            op == "draft"  ? d
            : op == "turn" ? .125
            : op == "flip" ? std::acos(-1.)
                           : 0.);
        out = source.release();
    }
    const auto              stop = Clock::now();
    std::unique_ptr<SmBrep> result(out);
    const bool              ok = status == SM_SUCCESS && out;
    if (ok) {
        SmTArray<SmFace*>   edited;
        SmTArray<SmEdge*>   segments;
        SmTArray<SmVertex*> corners;
        result->GetFaces(edited);
        result->GetEdges(segments);
        result->GetVertices(corners);
        closed   = result->IsManifoldSolid();
        vertices = corners.GetSize();
        edges    = segments.GetSize();
        for (auto* face : edited) {
            auto* use = face->GetUpwardFaceuse();
            Require(boundary.size() < 64);
            if (use->GetRegion() != result->GetInfiniteRegion()) {
                inward |= std::uint64_t(1) << boundary.size();
                if (closed) {
                    use = use->GetMate();
                    Require(use->GetRegion() == result->GetInfiniteRegion());
                }
            }
            boundary.push_back(Trims(*use));
        }
    }
#else
    const auto source = HeldKernel::Hold(Box({x, y, z}));
    Require(bool(source));
    const std::array<glm::dvec3, 2> points{
        {{x, y * .5, z * .5}, {x * .5, y * .5, z}}
    };
    const auto               picks = std::span(points).first(1 + two);
    std::optional<HeldSheet> copy;
    if (sheet) {
        copy = HeldKernel::CopyFaces(*source, picks);
        Require(bool(copy));
    }
    std::optional<HeldBody> result;
    const auto              start = Clock::now();
    if (sheet) {
        result = HeldKernel::Thicken(*copy, d);
    } else if (shell) {
        result = HeldKernel::Shell(*source, picks, d);
    } else if (op == "tool") {
        result = HeldKernel::OffsetTool(*source, std::nullopt, d);
    } else if (op == "draft") {
        result = HeldKernel::Draft(
            *source,
            picks,
            {
                {},
                {1, 0, 0},
                {0, 1, 0}
        },
            {0, 0, 1},
            d);
    } else if (op == "turn" || op == "flip" || op == "move") {
        result = HeldKernel::TransformFace(
            *source,
            picks[0],
            {d, 0, 0},
            {x, 0, 0},
            {0, -1, 0},
            op == "turn"   ? .125
            : op == "flip" ? std::acos(-1.)
                           : 0.);
    } else {
        result = HeldKernel::OffsetFaces(*source, picks, d);
    }
    const auto stop = Clock::now();
    const bool ok   = bool(result);
    if (ok) {
        const auto& body = result->Native();
        const auto& b    = body.Shell();
        closed           = b.IsClosedManifold() && bool(body.Check());
        vertices         = b.vertices_.size();
        edges            = b.edges_.size();
        for (std::size_t f = 0; f < b.faces_.size(); ++f) {
            auto& face = boundary.emplace_back();
            for (const auto& loop : body.FaceLoops(f)) {
                auto& ring = face.emplace_back();
                for (std::size_t k = 0; k < loop.size_; ++k) {
                    const auto p = b.vertices_[b.uses_[loop.first_ + k].vertex_];
                    ring.push_back({p.x, p.y, p.z});
                }
            }
        }
    }
#endif
    std::cout << ok << ' ' << closed << ' ' << vertices << ' ' << edges << ' ' << boundary.size()
              << ' ' << inward;
    for (const auto& face : boundary) {
        std::cout << ' ' << face.size();
        for (const auto& ring : face) {
            std::cout << ' ' << ring.size();
            for (const auto& p : ring) {
                for (auto v : p) {
                    std::cout << ' ' << std::bit_cast<std::uint64_t>(v);
                }
            }
        }
    }
    std::cout << ' ' << std::chrono::duration_cast<std::chrono::nanoseconds>(stop - start).count()
              << '\n';
}
}

/**
 * @brief Executes the supplied batch in order.
 * @return Zero after a complete replay.
 */
int main() {
    std::string op;
    Point       size{};
    double      d = 0.;
    while (std::cin >> op >> size[0] >> size[1] >> size[2] >> d) {
        Run(op, size, d);
    }
    return std::cin.eof() ? 0 : 1;
}
