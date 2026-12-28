/**
 * @file selection.cc
 * @brief Traverse polygon adjacency without a second copy of the render mesh.
 */
#include "topology.h"
#include "surface/operator/chamfer/v/vertex-travel.h"
#include <algorithm>
#include <glm/geometric.hpp>
#include <limits>
#include <unordered_map>
#include <unordered_set>

namespace XOS::Sr3d::Detail {

PartIds ConvertSelection(const Cage& cage, int from, int to, const PartIds& ids) {
    if (ids.empty() || from == to) {
        return ids;
    }
    PartIds result;
    if (from > to) {
        for (auto id : ids) {
            if (from == 1) {
                result.push_back(id >> 32);
                result.push_back(static_cast<std::uint32_t>(id));
            } else if (id < cage.offsets_.size() - 1) {
                const auto face = cage.Face(id);
                for (std::size_t j = 0; j < face.size(); ++j) {
                    result.push_back(
                        to == 0 ? face[j] : EdgeId(face[j], face[(j + 1) % face.size()]));
                }
            }
        }
    } else {
        if (ids.size() < (to == 1 ? 2u : 3u)) {
            return {};
        }
        std::vector<std::uint8_t> vertices;
        if (from == 0) {
            vertices.resize(cage.points_.size());
            for (auto id : ids) {
                if (id < vertices.size()) {
                    vertices[id] = 1;
                }
            }
        }
        for (std::size_t i = 0; i + 1 < cage.offsets_.size(); ++i) {
            const auto face     = cage.Face(i);
            bool       complete = true;
            for (std::size_t j = 0; j < face.size(); ++j) {
                const auto a = face[j], b = face[(j + 1) % face.size()];
                if (to == 1) {
                    if (vertices[a] && vertices[b]) {
                        result.push_back(EdgeId(a, b));
                    }
                } else if (
                    from == 0 ? !vertices[a]
                              : !std::binary_search(ids.begin(), ids.end(), EdgeId(a, b))) {
                    complete = false;
                    break;
                }
            }
            if (to == 2 && complete) {
                result.push_back(i);
            }
        }
        if (to == 2) {
            return result;
        }
    }
    std::sort(result.begin(), result.end());
    result.erase(std::unique(result.begin(), result.end()), result.end());
    return result;
}

/**
 * @brief Resolve a handle at the local selection bounds center, oriented by unit normals.
 * @param cage Retained polygon cage.
 * @param domain Vertex, edge or face mode.
 * @param parts Sorted selection identifiers.
 * @param center Local bounds center.
 * @param normal Unit direction with stable fallback for cancelling sides.
 * @return Whether every selected element has a valid position.
 */
bool SelectionAxis(
    const Cage&    cage,
    int            domain,
    const PartIds& parts,
    glm::vec3&     center,
    glm::vec3&     normal,
    float*         vertexLimit) {
    TS::Surface::Chamfer::V::VertexTravel travel;
    if (parts.empty() || domain < 0 || domain > 2) {
        return false;
    }
    glm::vec3 low(std::numeric_limits<float>::max()), high(-std::numeric_limits<float>::max());
    auto      include = [&](std::uint32_t v) {
        low  = glm::min(low, cage.points_[v]);
        high = glm::max(high, cage.points_[v]);
    };
    glm::vec3 fallback{}, sum{};
    auto      accumulate = [&](glm::vec3 n) {
        const auto length = glm::length(n);
        if (length > 1.e-9f) {
            if (fallback == glm::vec3{}) {
                fallback = n / length;
            }
            sum += n / length;
        }
    };
    const auto faceNormal = [&](std::span<const std::uint32_t> ring) {
        glm::vec3  n{};
        const auto p = cage.points_[ring.front()];
        for (std::size_t i = 1; i + 1 < ring.size(); ++i) {
            n += glm::cross(cage.points_[ring[i]] - p, cage.points_[ring[i + 1]] - p);
        }
        return n;
    };
    if (domain == 2) {
        for (auto id : parts) {
            if (id >= cage.offsets_.size() - 1) {
                return false;
            }
            const auto ring = cage.Face(id);
            for (auto v : ring) {
                include(v);
            }
            accumulate(faceNormal(ring));
        }
    } else {
        std::unordered_map<std::uint32_t, glm::vec3> vertices;
        for (auto id : parts) {
            const auto a = static_cast<std::uint32_t>(id), b = static_cast<std::uint32_t>(id >> 32);
            if (a >= cage.points_.size() || (domain == 1 && b >= cage.points_.size())) {
                return false;
            }
            include(a);
            if (domain == 1) {
                include(b);
            } else {
                vertices.emplace(a, glm::vec3{});
            }
        }
        for (std::size_t i = 0; i + 1 < cage.offsets_.size(); ++i) {
            const auto ring = cage.Face(i);
            for (std::size_t j = 0; j < ring.size(); ++j) {
                const auto v = ring[j];
                if (domain == 0) {
                    const auto found = vertices.find(v);
                    if (found != vertices.end()) {
                        const auto next =
                            cage.points_[ring[(j + 1) % ring.size()]] - cage.points_[v];
                        const auto prev = cage.points_[ring[(j + ring.size() - 1) % ring.size()]] -
                                          cage.points_[v];
                        if (vertexLimit) {
                            const auto a = ring[(j + ring.size() - 1) % ring.size()];
                            const auto b = ring[(j + 1) % ring.size()];
                            travel.Corner(v, {a, prev, vertices.contains(a)},
                                             {b, next, vertices.contains(b)});
                        }
                        found->second += glm::cross(next, prev);
                    }
                } else if (std::binary_search(
                               parts.begin(),
                               parts.end(),
                               EdgeId(v, ring[(j + 1) % ring.size()]))) {
                    accumulate(faceNormal(ring));
                }
            }
        }
        if (domain == 0) {
            for (auto id : parts) {
                accumulate(vertices.at(id));
            }
        }
    }
    if (vertexLimit) {
        *vertexLimit = travel.CageMaximum();
    }
    center = (low + high) * .5f;
    normal = glm::length(sum) > 1.e-6f ? glm::normalize(sum) : fallback;
    return normal != glm::vec3{};
}

/**
 * @brief Use shared edges for face adjacency and shared vertices for edge adjacency.
 * @param cage Input control polygons.
 * @param request Current domain, operation and selection seeds.
 * @return Sorted unique ids suitable for binary membership queries.
 */
PartIds SelectParts(const Cage& cage, const MeshRequest& request) {
    using Action      = MeshAction;
    using Id          = std::uint64_t;
    const int  domain = request.domain_;
    const auto action = request.action_;
    const bool graph  = action == Action::PATH || action == Action::LINKED ||
                       action == Action::GROW || action == Action::SHRINK;
    std::unordered_map<Id, PartIds> neighbors, owners, incident;
    std::unordered_set<Id>          all;
    for (std::size_t i = 0; i + 1 < cage.offsets_.size(); ++i) {
        auto f = cage.Face(i);
        for (std::size_t j = 0; j < f.size(); ++j) {
            const auto a = f[j], b = f[(j + 1) % f.size()];
            const Id   edge = EdgeId(a, b);
            const Id   key  = domain == 0 ? a : domain == 1 ? edge : i;
            if (action == Action::ALL || action == Action::INVERT) {
                all.insert(key);
            }
            if (action == Action::BOUNDARY || (graph && domain == 2)) {
                owners[edge].push_back(i);
            }
            if (graph && domain == 0) {
                neighbors[a].push_back(b);
                neighbors[b].push_back(a);
            }
            if ((graph && domain == 1) || action == Action::LOOP) {
                incident[a].push_back(edge);
                incident[b].push_back(edge);
            }
            if (action == Action::RING && f.size() == 4) {
                neighbors[edge].push_back(EdgeId(f[(j + 2) % 4], f[(j + 3) % 4]));
            }
            if (action == Action::LOOP) {
                for (auto v : {a, b}) {
                    neighbors[edge].push_back(EdgeId(
                        v, v == a ? f[(j + f.size() - 1) % f.size()] : f[(j + 2) % f.size()]));
                }
            }
        }
    }
    const auto connect = [&](const auto& map) {
        for (const auto& [key, items] : map) {
            for (auto a : items) {
                for (auto b : items) {
                    if (a != b) {
                        neighbors[a].push_back(b);
                    }
                }
            }
        }
    };
    if (graph && domain == 2) {
        connect(owners);
    }
    if (graph && domain == 1) {
        connect(incident);
    }
    if (action == Action::LOOP) {
        const auto adjacent = std::move(neighbors);
        neighbors.clear();
        for (auto& [key, edges] : incident) {
            std::sort(edges.begin(), edges.end());
            edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
            if (edges.size() != 4) {
                continue;
            }
            for (auto a : edges) {
                for (auto b : edges) {
                    if (a != b && std::find(adjacent.at(a).begin(), adjacent.at(a).end(), b) ==
                                      adjacent.at(a).end()) {
                        neighbors[a].push_back(b);
                    }
                }
            }
        }
    }
    std::unordered_set<Id> selection(request.selected_.begin(), request.selected_.end());
    if (action == Action::PATH) {
        if (request.selected_.size() != 2) {
            return request.selected_;
        }
        const auto start = request.selected_.front(), end = request.selected_.back();
        std::unordered_map<Id, Id> parent{
            {start, start}
        };
        PartIds queue{start};
        for (std::size_t i = 0; i < queue.size() && !parent.contains(end); ++i) {
            const auto from = queue[i];
            for (auto to : neighbors[from]) {
                if (parent.emplace(to, from).second) {
                    queue.push_back(to);
                }
            }
        }
        if (parent.contains(end)) {
            for (auto id = end; id != start; id = parent.at(id)) {
                selection.insert(id);
            }
        }
    } else if (action == Action::ALL || action == Action::INVERT) {
        if (action == Action::INVERT) {
            for (auto id : selection) {
                all.erase(id);
            }
        }
        selection = std::move(all);
    } else if (action == Action::BOUNDARY) {
        selection.clear();
        for (auto& [id, faces] : owners) {
            if (faces.size() == 1) {
                if (domain == 0) {
                    selection.insert(id >> 32);
                    selection.insert(static_cast<std::uint32_t>(id));
                } else {
                    selection.insert(domain == 1 ? id : faces[0]);
                }
            }
        }
    } else if (action == Action::SHRINK) {
        const auto original = selection;
        for (auto id : original) {
            for (auto n : neighbors[id]) {
                if (!original.contains(n)) {
                    selection.erase(id);
                }
            }
        }
    } else {
        PartIds queue = request.selected_;
        for (std::size_t i = 0; i < queue.size(); ++i) {
            for (auto n : neighbors[queue[i]]) {
                if (selection.insert(n).second && action != Action::GROW) {
                    queue.push_back(n);
                }
            }
        }
    }
    PartIds result(selection.begin(), selection.end());
    std::sort(result.begin(), result.end());
    return result;
}

}
