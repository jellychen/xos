/**
 * @file planes.cc
 * @brief Joins coplanar triangles by seed plane and preserves the winding of all interior trims.
 * @details C++20 adaptation of SolidCore meshfit and faceted exchange. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "supports.h"

#include <cmath>
#include <map>

namespace XOS::TS::Solid::Detail::Fit {

namespace {
/**
 * @brief Walks each polygon boundary with its incident triangle on the left.
 * @param mesh Dense source.
 * @param rim Oriented boundary successor per vertex.
 * @param n Group plane normal.
 * @param face Output in source vertex indices.
 * @return True for one exterior ring and zero or more disjoint inner rings.
 */
bool Trace(const MeshRepair& mesh, std::map<Index, Index>& rim, Point n, PlanarFace& face) {
    while (!rim.empty()) {
        auto               start = rim.begin()->first, here = start;
        std::vector<Index> loop;
        Point              area{};
        const auto         origin = mesh.positions_[start];
        do {
            const auto edge = rim.find(here);
            if (edge == rim.end()) {
                return false;
            }
            const auto next = edge->second;
            area += glm::cross(mesh.positions_[here] - origin, mesh.positions_[next] - origin);
            loop.push_back(here);
            rim.erase(edge);
            here = next;
        } while (here != start);
        if (loop.size() < 3) {
            return false;
        }
        const auto signedArea = glm::dot(area, n);
        if (signedArea > 0. && face.outer_.empty()) {
            face.outer_ = std::move(loop);
        } else if (signedArea < 0.) {
            face.holes_.push_back(std::move(loop));
        } else {
            return false;
        }
    }
    return !face.outer_.empty();
}
}

/**
 * @brief Tests all vertices against the seed plane to prevent transitive drift.
 * @param mesh A single closed triangle shell.
 * @return Validated planar body after removing unused interior vertices.
 */
Body Faceted(const MeshRepair& mesh) {
    const auto&           p    = mesh.positions_;
    const auto&           tris = mesh.triangles_;
    std::vector<Triangle> twin(tris.size());
    {
        const auto sides = Sides(tris);
        for (std::size_t i = 0; i < sides.size(); i += 2) {
            if (i + 1 == sides.size() || sides[i].edge_ != sides[i + 1].edge_) {
                return {};
            }
            const auto a = sides[i].use_, b = sides[i + 1].use_;
            twin[a / 3][a % 3] = b / 3;
            twin[b / 3][b % 3] = a / 3;
        }
    }
    std::vector<PlanarFace> faces;
    std::vector<Index>      group(tris.size(), kNone), queue;
    for (Index seed = 0; seed < tris.size(); ++seed) {
        if (group[seed] != kNone) {
            continue;
        }
        if (WorkScope::Cancelled()) {
            return {};
        }
        const auto   n        = Unit(Cross(mesh, tris[seed]));
        const double distance = glm::dot(n, p[tris[seed].x]);
        const auto   on = [&](Index i) { return std::abs(glm::dot(n, p[i]) - distance) <= 1.e-7; };
        queue.assign(1, seed);
        group[seed] = seed;
        for (std::size_t j = 0; j < queue.size(); ++j) {
            const auto id = queue[j];
            for (int k = 0; k < 3; ++k) {
                const auto other = twin[id][k];
                if (group[other] != kNone) {
                    continue;
                }
                const auto t = tris[other];
                if (on(t.x) && on(t.y) && on(t.z) && glm::dot(Cross(mesh, t), n) > 0.) {
                    group[other] = seed;
                    queue.push_back(other);
                }
            }
        }
        std::map<Index, Index> rim;
        for (auto id : queue) {
            const auto t = tris[id];
            for (int k = 0; k < 3; ++k) {
                if (group[twin[id][k]] != seed && !rim.emplace(t[k], t[(k + 1) % 3]).second) {
                    return {};
                }
            }
        }
        if (!Trace(mesh, rim, n, faces.emplace_back())) {
            return {};
        }
    }
    std::vector<Index> map(p.size(), kNone);
    std::vector<Point> points;
    const auto         remap = [&](std::vector<Index>& loop) {
        for (auto& i : loop) {
            if (map[i] == kNone) {
                map[i] = Index(points.size());
                points.push_back(p[i]);
            }
            i = map[i];
        }
    };
    for (auto& face : faces) {
        remap(face.outer_);
        for (auto& hole : face.holes_) {
            remap(hole);
        }
    }
    return Body::FromFaces(points, faces);
}

}
