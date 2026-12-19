/**
 * @file corner-cut.h
 * @brief Builds an isolated corner strip or cap on a private mesh version.
 */

#ifndef TS_SURFACE_OPERATOR_VERTEX_CORNER_CUT_H
#define TS_SURFACE_OPERATOR_VERTEX_CORNER_CUT_H

#include "surface/mesh.h"

#include <algorithm>
#include <vector>

namespace XOS::TS::Surface::VertexOps::Detail {

/**
 * @brief Splits outgoing edges in fan order and optionally caps the truncated corner.
 * @tparam Entry Captured interpolation record used by the corresponding drag.
 * @param mesh Candidate with valid incident cycles.
 * @param vertex Original corner in the candidate.
 * @param t Interior fraction along each outgoing edge.
 * @param cap Remove the original corner and close its rim when true.
 * @param changes Optional interpolation records owned by the pending operation.
 * @return False if the corner cannot be rebuilt without an incomplete fan.
 */
template <class Entry>
bool CutCorner(Mesh& mesh, Vertex vertex, float t, bool cap, std::vector<Entry>* changes) {
    if (!mesh.Available(vertex) || mesh.IsIsolated(vertex) || (cap && mesh.IsBoundary(vertex))) {
        return false;
    }

    /*
     * Reserve one split per incident edge, in cyclic order. Copy endpoint
     * positions since insertion can detach their property pages.
     */
    const auto origin = mesh.GetPosition(vertex);
    const auto count  = mesh.Valence(vertex);
    if (count < (mesh.IsBoundary(vertex) ? 2u : 3u)) {
        return false;
    }
    std::vector<Halfedge> spokes;
    std::vector<Point>    positions;
    spokes.reserve(count);
    positions.reserve(count);
    auto current = mesh.GetHalfedge(vertex);
    for (size_t i = 0; i < count; ++i) {
        const auto end = mesh.GetPosition(mesh.ToVertex(current));
        const auto p   = origin * (1 - t) + end * t;
        spokes.push_back(current);
        positions.push_back(p);
        current = mesh.NextHalfedge(mesh.OppositeHalfedge(current));
    }
    if (current != spokes.front()) {
        return false;
    }

    std::vector<Vertex> rim;
    if (cap) {
        rim.reserve(count);
    }
    /*
     * Emit chords immediately after the second endpoint so existing
     * selections and redo records retain their edge and face slots.
     */
    const auto connect = [&](Halfedge a, Halfedge b) {
        return mesh.IsBoundary(a) ||
               (mesh.GetFace(a) == mesh.GetFace(b) && mesh.InsertEdge(a, b).IsValid());
    };
    Halfedge previous;
    for (size_t i = 0; i < count; ++i) {
        const auto end   = mesh.GetPosition(mesh.ToVertex(spokes[i]));
        const auto split = mesh.AddVertex(positions[i]);
        spokes[i]        = mesh.InsertVertex2(spokes[i], split);
        if (!spokes[i].IsValid()) {
            return false;
        }
        if (cap) {
            rim.push_back(split);
        }
        if (changes) {
            changes->push_back({split, ToGLM(origin), ToGLM(end)});
        }
        const auto incoming = mesh.OppositeHalfedge(mesh.NextHalfedge(spokes[i]));
        if (i && !connect(previous, spokes[i])) {
            return false;
        }
        previous = incoming;
    }
    if (!connect(previous, spokes.front())) {
        return false;
    }
    if (!cap) {
        return true;
    }
    std::reverse(rim.begin(), rim.end());
    mesh.DeleteVertex(vertex);
    return mesh.AddFace(rim).IsValid();
}

/**
 * @brief Constructs the selected disks on a private version and retains the input on failure.
 * @tparam Entry Optional per-split interpolation record.
 * @param source Mesh whose original handles define the selection.
 * @param vertex One selected vertex, or null for all eligible original vertices.
 * @param t Interior edge fraction.
 * @param cap True for a cap and false for a connected triangular fan.
 * @param entries Optional output records from the successfully built version.
 * @return A retained published version or null if any sector is inadmissible.
 */
template <class Entry>
std::shared_ptr<Mesh>
CutCorners(Mesh& source, const Vertex* vertex, float t, bool cap, std::vector<Entry>* entries) {
    if (!(t > 0 && t < 1) || !source.FacesCount()) {
        return {};
    }
    auto candidate = source.MakeSnapshot();
    if (vertex) {
        if (!CutCorner(*candidate, *vertex, t, cap, entries)) {
            return {};
        }
    } else {
        for (auto v : source.Vertices()) {
            if (source.IsIsolated(v) || (cap && source.IsBoundary(v))) {
                continue;
            }
            if (!CutCorner(*candidate, v, t, cap, entries)) {
                return {};
            }
        }
    }

    /*
     * Local disk substitution preserves the links and original boundary fans.
     */
    source = *candidate;
    return candidate;
}

}

#endif
