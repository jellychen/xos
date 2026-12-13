/**
 * @file progressive-light-map.cc
 * @brief UV-space accumulation and orthographic shadow visibility for static geometry.
 */
#include "progressive-light-map.h"
#include "../../core/parallel-work.h"
#include "../geometry.h"
#include "../texture.h"
#include <glm/gtc/packing.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/matrix.hpp>
#include <glm/geometric.hpp>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace XOS::Nerion {
namespace {

/**
 * @brief Visit texel centers with affine barycentric weights, clipping before integer conversion.
 */
template <class Work>
void Raster(unsigned side, glm::vec2 a, glm::vec2 b, glm::vec2 c, const Work& visit) {
    const auto cross = [](glm::vec2 p, glm::vec2 q) { return p.x * q.y - p.y * q.x; };
    const auto area  = cross(b - a, c - a);
    if (!std::isfinite(area) || area == 0) {
        return;
    }
    const auto lower = glm::clamp(glm::min(a, glm::min(b, c)), 0.f, 1.f);
    const auto upper = glm::clamp(glm::max(a, glm::max(b, c)), 0.f, 1.f);
    const auto start = glm::ivec2(glm::floor(lower * float(side)));
    const auto stop  = glm::ivec2(glm::ceil(upper * float(side)));
    for (int y = start.y; y < stop.y; ++y) {
        for (int x = start.x; x < stop.x; ++x) {
            const auto  p = (glm::vec2(x, y) + 0.5f) / float(side) - a;
            const float u = cross(p, c - a) / area;
            const float v = cross(b - a, p) / area;
            if (u >= 0 && v >= 0 && u + v <= 1) {
                visit(y * side + x, 1 - u - v, u, v);
            }
        }
    }
}

}

/**
 * @brief Bound all persistent arrays before allocating them.
 */
ProgressiveLightMap::ProgressiveLightMap(unsigned side) : side_(side) {
    if (!side || side > 2048) {
        throw std::invalid_argument("Invalid atlas extent");
    }
    positions_.resize(side * side);
    normals_.resize(side * side, glm::vec3(0));
    result_.resize(side * side, glm::vec3(0));
    frame_.resize(side * side);
}

/**
 * @brief Interpolate the world frame in atlas UVs. Caster-only geometry needs no UVs.
 */
void ProgressiveLightMap::Add(
    const Geometry&  geometry,
    const glm::mat4& world,
    bool             cast,
    bool             receive) {
    const auto vertices = geometry.Vertices();
    const auto indices  = geometry.Indices();
    const auto count    = indices.empty() ? vertices.size() : indices.size();
    const auto frame    = glm::transpose(glm::inverse(glm::mat3(world)));
    const auto vertex   = [&](std::size_t i) -> const Vertex& {
        const auto index = indices.empty() ? i : indices[i];
        if (index >= vertices.size()) {
            throw std::invalid_argument("Invalid light map index");
        }
        return vertices[index];
    };
    const auto vector = [](Vec3 v) { return glm::vec3(v.x_, v.y_, v.z_); };
    const auto uv     = [](const Vertex& v) { return glm::vec2(v.uv_.x_, v.uv_.y_); };
    const auto pos    = [&](const Vertex& v) {
        return glm::vec3(world * glm::vec4(vector(v.position_), 1));
    };
    for (std::size_t i = 0; i + 2 < count; i += 3) {
        const auto& a = vertex(i);
        const auto& b = vertex(i + 1);
        const auto& c = vertex(i + 2);
        const auto  p = pos(a), q = pos(b), r = pos(c);
        if (cast) {
            casters_.insert(casters_.end(), {p, q, r});
        }
        if (!receive) {
            continue;
        }
        Raster(side_, uv(a), uv(b), uv(c), [&](unsigned index, float x, float y, float z) {
            positions_[index] = x * p + y * q + z * r;
            auto n =
                frame * (x * vector(a.normal_) + y * vector(b.normal_) + z * vector(c.normal_));
            if (!(glm::dot(n, n) > 0)) {
                n = glm::cross(q - p, r - p);
            }
            if (glm::dot(n, n) > 0) {
                normals_[index] = glm::normalize(n);
            }
        });
    }
}

/**
 * @brief Rasterize back faces to reduce self-shadowing. Integrate independent texels in parallel.
 */
void ProgressiveLightMap::Accumulate(std::span<const DirectionalSample> lights, float weight) {
    if (!(weight >= 0 && weight <= 1)) {
        throw std::invalid_argument("Invalid atlas blend weight");
    }
    if (!weight) {
        return;
    }
    std::fill(frame_.begin(), frame_.end(), glm::vec3(0));
    for (const auto& light : lights) {
        const auto side = light.resolution_;
        if (side > 4096) {
            throw std::invalid_argument("Invalid shadow extent");
        }
        if (!(glm::dot(light.direction_, light.direction_) > 0)) {
            continue;
        }
        const auto dir     = glm::normalize(light.direction_);
        const auto project = [&](glm::vec3 p) {
            return glm::vec3(light.projection_ * glm::vec4(p, 1));
        };
        if (side) {
            depth_.assign(side * side, 1.f);
            for (std::size_t i = 0; i < casters_.size(); i += 3) {
                const auto a = project(casters_[i]), b = project(casters_[i + 1]),
                           c = project(casters_[i + 2]);
                if (glm::cross(b - a, c - a).z >= 0) {
                    continue;
                }
                Raster(
                    side,
                    glm::vec2(a),
                    glm::vec2(b),
                    glm::vec2(c),
                    [&](unsigned index, float x, float y, float z) {
                        const float d = x * a.z + y * b.z + z * c.z;
                        if (d >= 0) {
                            depth_[index] = std::min(depth_[index], d);
                        }
                    });
            }
        }
        Detail::ParallelFor(std::size_t{0}, frame_.size(), [&](std::size_t i) {
            const float cosine = glm::dot(normals_[i], dir);
            if (!(cosine > 0)) {
                return;
            }
            const auto p = project(positions_[i]);
            if (side && p.x >= 0 && p.y >= 0 && p.x < 1 && p.y < 1 && p.z <= 1 &&
                p.z > depth_[unsigned(p.y * side) * side + unsigned(p.x * side)]) {
                return;
            }
            frame_[i] += light.energy_ * (cosine * glm::one_over_pi<float>());
        });
    }
    for (std::size_t i = 0; i < result_.size(); ++i) {
        result_[i] = glm::mix(result_[i], frame_[i], weight);
    }
}

/**
 * @brief Extend neighboring texels into empty chart borders to protect bilinear filtering.
 */
std::shared_ptr<const Texture> ProgressiveLightMap::Snapshot() const {
    std::vector<std::uint16_t> pixels(4 * result_.size());
    for (std::size_t i = 0; i < result_.size(); ++i) {
        auto rgb = result_[i];
        if (normals_[i] == glm::vec3(0)) {
            unsigned count = 0;
            for (int y = -1; y <= 1; ++y) {
                for (int x = -1; x <= 1; ++x) {
                    if (unsigned(int(i % side_) + x) >= side_ ||
                        unsigned(int(i / side_) + y) >= side_) {
                        continue;
                    }
                    const auto j = i + y * int(side_) + x;
                    if (normals_[j] != glm::vec3(0)) {
                        rgb += result_[j];
                        ++count;
                    }
                }
            }
            if (count) {
                rgb /= float(count);
            }
        }
        for (int k = 0; k < 3; ++k) {
            pixels[4 * i + k] = glm::packHalf1x16(rgb[k]);
        }
        pixels[4 * i + 3] = glm::packHalf1x16(1.f);
    }
    return Texture::FromRgba16f({int(side_), int(side_)}, std::move(pixels));
}

}
