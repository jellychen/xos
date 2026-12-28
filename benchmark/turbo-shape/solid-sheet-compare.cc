/**
 * @file solid-sheet-compare.cc
 * @brief Replays face operations against the original topology and directed boundary geometry.
 */

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <SmAxis2Placement.h>
#include <SmBrep.h>
#include <SmEdge.h>
#include <SmEdgeuse.h>
#include <SmFace.h>
#include <SmFaceuse.h>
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
#include <cstdint>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <vector>

namespace {
using Triple = std::array<double, 3>;
using Ring   = std::vector<Triple>;

/**
 * @brief Stops the replay if a supposedly well-formed input is rejected.
 * @param condition Expected observation.
 */
void Check(bool condition) {
    if (!condition) {
        throw std::runtime_error("sheet replay failed");
    }
}

/**
 * @brief Identifies a box face independently of the kernel numbering.
 * @param ring Four ordered box corners.
 * @return One of the six axis and side slots.
 */
unsigned Slot(const Ring& ring) {
    Check(ring.size() == 4);
    for (unsigned i = 0; i < 3; ++i) {
        if (std::ranges::all_of(
                ring, [&](const Triple& point) { return point[i] == ring.front()[i]; })) {
            return 2 * i + unsigned(ring.front()[i] > 0.);
        }
    }
    throw std::runtime_error("missing planar side");
}

/**
 * @brief Records topology counts and directed loops in canonical face and start order.
 */
struct Record {
    /**
     * @brief Counts of unique vertices, edges and free edges across the parts.
     */
    std::size_t vertices_ = 0, edges_ = 0;

    /**
     * @brief Presence of a closed material region with manifold edges.
     */
    bool closed_ = false;

    /**
     * @brief Free edges in canonical endpoint order including multiplicity.
     */
    std::vector<std::array<Triple, 2>> free_;

    /**
     * @brief Records the location of a single exposed edge.
     * @param a First endpoint.
     * @param b Second endpoint.
     */
    void Free(Triple a, Triple b) {
        if (b < a) {
            std::swap(a, b);
        }
        free_.push_back({a, b});
    }

    /**
     * @brief Directed cycles without a repeated endpoint.
     */
    std::vector<Ring> faces_;

    /**
     * @brief Writes exact coordinates, keeping winding and signed zero intact.
     * @param ns Elapsed operation time in nanoseconds.
     */
    void Print(long long ns) {
        std::cout << ns << ' ' << vertices_ << ' ' << edges_ << ' ' << free_.size() << ' '
                  << faces_.size() << ' ' << closed_;
        std::ranges::sort(free_);
        for (const auto& edge : free_) {
            for (const auto& point : edge) {
                for (double value : point) {
                    std::cout << ' ' << std::bit_cast<std::uint64_t>(value);
                }
            }
        }
        for (auto& face : faces_) {
            std::rotate(face.begin(), std::min_element(face.begin(), face.end()), face.end());
        }
        std::ranges::sort(faces_);
        for (const auto& ring : faces_) {
            for (const auto& point : ring) {
                for (double value : point) {
                    std::cout << ' ' << std::bit_cast<std::uint64_t>(value);
                }
            }
        }
        std::cout << '\n';
    }
};

using Clock = std::chrono::steady_clock;

#ifdef TS_REFERENCE_SMLIB
/**
 * @brief Reads the upward loop sense from the original face use.
 * @param face Native rectangle.
 * @return Directed sequence of corners.
 */
Ring Corners(SmFace& face) {
    SmTArray<SmEdgeuse*> uses;
    face.GetUpwardFaceuse()->GetEdgeuses(uses);
    Ring ring;
    for (auto* use : uses) {
        const auto p = use->GetVertexuse()->GetVertex()->GetPoint();
        ring.push_back({p.x, p.y, p.z});
    }
    return ring;
}

/**
 * @brief Calls the original editing operation on an independent solid.
 * @param size Box dimensions.
 * @param origin Lower corner with each coordinate nonpositive.
 * @param mask Axis-side bitset.
 * @param op Operation code in the shared input.
 */
void Replay(const Triple& size, const Triple& origin, unsigned mask, unsigned op) {
    SmContext               context;
    std::unique_ptr<SmBrep> source(new (context) SmBrep()), copy(new (context) SmBrep());
    SmPrimitiveCreation     create(source->GetInfiniteRegion());
    Check(
        create.CreateBox(
            size[0],
            size[1],
            size[2],
            SmAxis2Placement(origin[0], origin[1], origin[2], 1., 0., 0., 0., 1., 0.)) ==
        SM_SUCCESS);
    SmTArray<SmFace*> faces, picked;
    source->GetFaces(faces);
    for (auto* face : faces) {
        if (mask & (1u << Slot(Corners(*face)))) {
            picked.Add(face);
        }
    }
    auto* target = source.get();
    auto  start  = Clock::now();
    if (op == 0 || op == 2) {
        target = copy.get();
        Check(source->CopyFaces(picked, target) == SM_SUCCESS);
        if (op == 2) {
            target->GetFaces(faces);
            start = Clock::now();
            for (auto* face : faces) {
                Check(face->FlipFaceOrientation() == SM_SUCCESS);
            }
        }
    } else if (op == 1) {
        source->m_bEditingEnabled = TRUE;
        Check(source->RemoveFaces(picked) == SM_SUCCESS);
        source->m_bEditingEnabled = FALSE;
    } else {
        source->UnStitch(&picked);
        if (op == 4) {
            start = Clock::now();
            Check(source->StitchAndOrient() == SM_SUCCESS);
        }
    }
    const auto          elapsed = Clock::now() - start;
    Record              record;
    SmTArray<SmVertex*> vertices;
    SmTArray<SmEdge*>   edges;
    target->GetVertices(vertices);
    target->GetEdges(edges);
    target->GetFaces(faces);
    record.closed_   = target->IsManifoldSolid();
    record.vertices_ = vertices.GetSize();
    record.edges_    = edges.GetSize();
    for (auto* edge : edges) {
        if (edge->IsLamina()) {
            const auto a = edge->GetStartVertex()->GetPoint(), b = edge->GetEndVertex()->GetPoint();
            record.Free({a.x, a.y, a.z}, {b.x, b.y, b.z});
        }
    }
    for (auto* face : faces) {
        record.faces_.push_back(Corners(*face));
    }
    record.Print(std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count());
}
#else
using namespace XOS::TS::Solid;

/**
 * @brief Adds one independently numbered sheet to a result record.
 * @param record Collected output.
 * @param sheet Selected component or remainder.
 */
void Append(Record& record, const HeldSheet& sheet) {
    const auto& topo = sheet.Incidence();
    Check(topo.CheckStructure());
    record.vertices_ += topo.Vertices().Ids().size();
    record.edges_ += topo.Edges().Ids().size();
    const auto& vertices = sheet.Source().Native().Shell().vertices_;
    record.closed_ |= topo.MaterialRegions() != 0 && sheet.Rims().empty();
    for (const auto& rim : sheet.Rims()) {
        for (const auto& item : rim) {
            const auto ends = *topo.EdgeVertices(item.first);
            const auto a    = vertices[topo.Vertices().Ids()[ends[0]]],
                       b    = vertices[topo.Vertices().Ids()[ends[1]]];
            record.Free({a.x, a.y, a.z}, {b.x, b.y, b.z});
        }
    }
    for (const auto& part : topo.Shells()) {
        for (const auto& [f, forward] : std::get<0>(part).faces_) {
            const auto loops = *topo.FaceLoops(f);
            Check(loops.size() == 1);
            Ring ring;
            for (const auto& [edge, sense] : std::get<0>(loops[0])) {
                const auto ends = *topo.EdgeVertices(edge);
                const auto p    = vertices[topo.Vertices().Ids()[ends[!sense]]];
                ring.push_back({p.x, p.y, p.z});
            }
            if (!forward) {
                std::ranges::reverse(ring);
            }
            record.faces_.push_back(std::move(ring));
        }
    }
}

/**
 * @brief Replays a checked immutable edit using the same box and geometric selection.
 * @param size Box dimensions.
 * @param origin Lower corner with each coordinate nonpositive.
 * @param mask Axis-side bitset.
 * @param op Operation code.
 */
void Replay(const Triple& size, const Triple& origin, unsigned mask, unsigned op) {
    const auto source =
        HeldKernel::Hold(Box({size[0], size[1], size[2]}, {origin[0], origin[1], origin[2]}));
    Check(bool(source));
    const auto&              body = source->Native();
    std::vector<std::size_t> picked;
    for (std::size_t f = 0; f < body.Counts().faces_; ++f) {
        Ring ring;
        for (const auto& use : body.FaceEdges(f)) {
            const auto p = body.Shell().vertices_[use.vertex_];
            ring.push_back({p.x, p.y, p.z});
        }
        if (mask & (1u << Slot(ring))) {
            picked.push_back(f);
        }
    }
    std::optional<HeldSheet>  sheet;
    std::optional<SheetParts> parts;
    auto                      start = Clock::now();
    if (op == 0 || op == 2) {
        sheet = HeldKernel::CopyFacesByIndex(*source, picked);
        if (op == 2) {
            Check(bool(sheet));
            start = Clock::now();
            sheet = HeldKernel::ReverseFaces(*sheet);
        }
    } else if (op == 1) {
        sheet = HeldKernel::RemoveFaces(*source, picked);
    } else {
        parts = HeldKernel::UnstitchFaces(*source, picked);
        Check(bool(parts));
        if (op == 4) {
            start = Clock::now();
            sheet = HeldKernel::Stitch(*parts);
        }
    }
    const auto elapsed = Clock::now() - start;
    Record     record;
    if (op == 3) {
        for (const auto& piece : parts->pieces_) {
            Append(record, piece);
        }
        if (parts->rest_) {
            Append(record, *parts->rest_);
        }
    } else {
        Check(bool(sheet));
        if (op == 4) {
            Check(bool(sheet->ClosedBody()));
        }
        Append(record, *sheet);
    }
    record.Print(std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count());
}
#endif
}

/**
 * @brief Processes one source box and selection per line.
 * @return Zero after all rows complete.
 */
int main() {
    Triple   size, origin;
    unsigned mask, op;
    while (std::cin >> size[0] >> size[1] >> size[2] >> origin[0] >> origin[1] >> origin[2] >>
           mask >> op) {
        Replay(size, origin, mask, op);
    }
    return std::cin.eof() ? 0 : 1;
}
