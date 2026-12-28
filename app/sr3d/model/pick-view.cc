/**
 * @file pick-view.cc
 * @brief Map logical pointer samples to editable polygon ids with optional occlusion.
 */
#include "pick-view.h"
#include "common/threading/parallel.h"
#include <algorithm>
#include <glm/geometric.hpp>
#include <glm/matrix.hpp>
#include <tuple>

namespace XOS::Sr3d::Detail {
namespace {
/** @brief Keep depth in the forward OpenGL interval and include both clipping planes. */
bool InDepth(glm::vec4 p) {
    return p.w > 0 && p.z >= -p.w && p.z <= p.w;
}

/** @brief Clip a crossing edge before projecting it. Return its original parameter interval. */
bool ClipEdge(glm::vec4 a, glm::vec4 b, float& low, float& high) {
    for (const float side : {-1.f, 1.f}) {
        const float u = a.w + side * a.z, v = b.w + side * b.z;
        if (u < 0 && v < 0) {
            return false;
        }
        if (u < 0) {
            low = std::max(low, u / (u - v));
        } else if (v < 0) {
            high = std::min(high, u / (u - v));
        }
    }
    return low <= high;
}
}

PickView::PickView(
    std::shared_ptr<PickMesh> mesh,
    glm::mat4                 world,
    glm::mat4                 clip,
    glm::vec2                 size,
    bool                      through)
    : mesh_(std::move(mesh)),
      world_(world),
      clip_(clip),
      local_clip_(clip * world),
      size_(size),
      through_(through) {
    Block(mesh_, world);
}

void PickView::Block(std::shared_ptr<PickMesh> mesh, const glm::mat4& world) {
    if (!through_) {
        layers_.emplace_back(mesh->Surface(), TS::OcclusionView(world, clip_));
    }
}

bool PickView::Visible(glm::vec3 point) const {
    if (through_) {
        return InDepth(local_clip_ * glm::vec4(point, 1));
    }
    const glm::vec3 target(world_ * glm::vec4(point, 1));
    for (const auto& [surface, view] : layers_) {
        if (!surface->IsVisible(view, target)) {
            return false;
        }
    }
    return true;
}

std::optional<TS::OcclusionHit> PickView::SurfaceHit(glm::vec2 cursor) const {
    // A ray through two finite depths also works with orthographic and shifted lenses.
    const auto inverse   = glm::inverse(glm::dmat4(clip_));
    const auto ndc       = (cursor / size_ * 2.f - 1.f) * glm::vec2(1, -1);
    const auto unproject = [&](double depth) {
        const auto p = inverse * glm::dvec4(ndc, depth, 1);
        return glm::dvec3(p) / p.w;
    };
    const auto       start     = unproject(-1);
    const auto       direction = unproject(0) - start;
    TS::OcclusionHit hit;
    if (!mesh_->Surface()->Intersect(TS::OcclusionView(world_), start, direction, hit)) {
        return {};
    }
    const glm::vec3 target(hit.position_);
    if (!InDepth(clip_ * glm::vec4(target, 1))) {
        return {};
    }
    // The closest triangle on the active mesh already won the depth test.
    for (std::size_t i = 1; i < layers_.size(); ++i) {
        const auto& [surface, view] = layers_[i];
        if (!surface->IsVisible(view, target)) {
            return {};
        }
    }
    return hit;
}

PartIds PickView::FaceAt(glm::vec2 cursor) const {
    const auto hit = SurfaceHit(cursor);
    return hit ? PartIds{mesh_->Face(hit->triangle_)} : PartIds{};
}

PartIds PickView::Select(int domain, glm::vec2 cursor, std::optional<glm::vec4> box) const {
    if (!box && domain == 2 && !through_) {
        return FaceAt(cursor);
    }
    const auto& cage    = mesh_->Source();
    const auto& points  = cage.points_;
    const auto  edges   = domain == 1 ? std::span<const std::uint64_t>(mesh_->Edges())
                                      : std::span<const std::uint64_t>{};
    const auto  count   = domain == 0   ? points.size()
                          : domain == 1 ? edges.size()
                                        : cage.offsets_.size() - 1;
    const auto  project = [&](glm::vec3 p) { return local_clip_ * glm::vec4(p, 1); };
    const auto  screen  = [&](glm::vec4 p) {
        return (glm::vec2(p) * glm::vec2(.5f, -.5f) / p.w + .5f) * size_;
    };
    const auto inside = [&](glm::vec4 p) {
        if (!InDepth(p)) {
            return false;
        }
        const auto xy = screen(p);
        return xy.x >= box->x && xy.y >= box->y && xy.x <= box->z && xy.y <= box->w;
    };

    // Each job owns its result. Only screen-space candidates pay for BVH traversal.
    constexpr std::size_t kBlock = 512;
    const auto            jobs   = (count + kBlock - 1) / kBlock;
    using Score                  = std::tuple<float, float, std::uint64_t>;
    const Score          miss{std::numeric_limits<float>::infinity(), 0, 0};
    std::vector<Score>   nearest(box ? 0 : jobs, miss);
    std::vector<PartIds> runs(box ? jobs : 0);
    Common::Threading::ParallelFor(std::size_t{0}, jobs, [&](std::size_t slot) {
        Score      best = miss;
        PartIds    hits;
        const auto first = slot * kBlock, last = std::min(first + kBlock, count);
        for (auto i = first; i < last; ++i) {
            if (domain == 2) {
                const auto face      = cage.Face(i);
                const auto center    = cage.FaceCenter(i);
                const auto projected = project(center);
                if (!box) {
                    // In X-ray a rear face dot is reachable even under a larger front polygon.
                    if (InDepth(projected)) {
                        const auto  delta    = cursor - screen(projected);
                        const float distance = glm::dot(delta, delta);
                        if (distance <= 49.f) {
                            best = std::min(best, Score{distance, projected.z / projected.w, i});
                        }
                    }
                    continue;
                }
                if (inside(projected) && Visible(center)) {
                    hits.push_back(i);
                    continue;
                }
                // A sample must satisfy BOTH tests. A visible vertex outside the
                // box cannot validate a hidden corner inside it.
                const auto sample = [&](glm::vec3 p) {
                    if (!inside(project(p))) {
                        return false;
                    }
                    // A silhouette vertex belongs to both sides. Probe just inside this
                    // particular face so its hidden neighbour cannot claim the same sample.
                    return through_ || (Visible(p) && Visible(glm::mix(p, center, .002f)));
                };
                for (std::size_t j = 0; j < face.size(); ++j) {
                    const auto a = points[face[j]], b = points[face[(j + 1) % face.size()]];
                    if (sample(a) || sample((a + b) * .5f)) {
                        hits.push_back(i);
                        break;
                    }
                }
                continue;
            }

            const auto id = domain == 1 ? edges[i] : i;
            glm::vec3  target;
            if (domain == 0) {
                target = points[i];
            } else {
                const auto a = points[id >> 32], b = points[static_cast<std::uint32_t>(id)];
                if (box) {
                    target = (a + b) * .5f;
                } else {
                    // Screen interpolation is not linear in model space for a tilted edge.
                    const auto p = project(a), q = project(b);
                    float      low = 0, high = 1;
                    if (!ClipEdge(p, q, low, high)) {
                        continue;
                    }
                    const auto  u = glm::mix(p, q, low), v = glm::mix(p, q, high);
                    const auto  start = screen(u), line = screen(v) - start;
                    const float length = glm::dot(line, line);
                    const float t =
                        length < 1.e-8f
                            ? float(u.z / u.w > v.z / v.w)
                            : std::clamp(glm::dot(cursor - start, line) / length, 0.f, 1.f);
                    const auto delta = cursor - start - line * t;
                    if (glm::dot(delta, delta) > 49.f) {
                        continue;
                    }
                    const float fraction = t * u.w / std::lerp(v.w, u.w, t);
                    target               = glm::mix(a, b, std::lerp(low, high, fraction));
                }
            }
            const auto p = project(target);
            if (box) {
                if (inside(p) && Visible(target)) {
                    hits.push_back(id);
                }
                continue;
            }
            if (!InDepth(p)) {
                continue;
            }
            const auto  delta    = cursor - screen(p);
            const float distance = glm::dot(delta, delta);
            const Score score{distance, p.z / p.w, id};
            if (distance <= (domain == 0 ? 81.f : 49.f) && score < best && Visible(target)) {
                best = score;
            }
        }
        if (box) {
            runs[slot] = std::move(hits);
        } else {
            nearest[slot] = best;
        }
    });

    if (!box) {
        const auto best = std::min_element(nearest.begin(), nearest.end());
        if (best != nearest.end() && *best != miss) {
            return {std::get<2>(*best)};
        }
        return domain == 2 ? FaceAt(cursor) : PartIds{};
    }
    // Prefix sums preserve the sorted input order regardless of worker completion order.
    std::vector<std::size_t> offsets(jobs + 1);
    for (std::size_t i = 0; i < jobs; ++i) {
        offsets[i + 1] = offsets[i] + runs[i].size();
    }
    PartIds result(offsets.back());
    Common::Threading::ParallelFor(
        std::size_t{0},
        jobs,
        [&](std::size_t i) {
            std::copy(runs[i].begin(), runs[i].end(), result.begin() + offsets[i]);
        },
        {.grain_size_ = 16});
    return result;
}
}
