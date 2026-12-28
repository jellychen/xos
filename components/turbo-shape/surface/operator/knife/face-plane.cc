/**
 * @file face-plane.cc
 * @brief Construct preview pixels and local cut vertices from the same world-space circle.
 */
#include "face-plane.h"
#include <glm/geometric.hpp>
#include <glm/matrix.hpp>
#include <cmath>
#include <numbers>

namespace XOS::TS::Surface::KnifeOps {

Stroke FacePlane::Contour(glm::vec2 cursor, int sides) const {
    if (sides < 3 || sides > 128 || !(viewport_.x > 0 && viewport_.y > 0)) return {};
    const auto inverse = glm::inverse(world_to_clip_);
    const auto unproject = [&](double z) {
        const auto p = inverse * glm::dvec4(2. * cursor.x / viewport_.x - 1.,
                                            1. - 2. * cursor.y / viewport_.y, z, 1.);
        return glm::dvec3(p) / p.w;
    };
    const auto start = unproject(-1);
    const auto ray = unproject(0) - start;
    const auto n = glm::normalize(normal_);
    const double cosine = glm::dot(n, ray);
    if (!(std::abs(cosine) > 1.e-9 * glm::length(ray))) return {};
    const double t = glm::dot(n, center_ - start) / cosine;
    if (!(t > 0 && std::isfinite(t))) return {};
    const auto u = start + ray * t - center_;
    const auto v = glm::cross(n, u);
    if (!(glm::dot(u, u) > 0)) return {};
    const auto local = glm::inverse(local_to_world_);
    Stroke result;
    result.viewport_ = viewport_;
    result.local_to_clip_ = world_to_clip_ * local_to_world_;
    result.projection_ = glm::normalize(glm::dvec3(local * glm::dvec4(-n, 0)));
    result.points_.reserve(sides + 1);
    result.surface_path_.reserve(sides);
    for (int i = 0; i < sides; ++i) {
        const double angle = i * (2. * std::numbers::pi / sides);
        const glm::dvec4 world(center_ + std::cos(angle) * u + std::sin(angle) * v, 1.);
        const auto clip = world_to_clip_ * world;
        if (!(clip.w > 0 && std::abs(clip.z) <= clip.w)) return {};
        const auto pixel = glm::vec2(.5 + .5 * clip.x / clip.w, .5 - .5 * clip.y / clip.w) * viewport_;
        const glm::vec3 point(local * world);
        if (!std::isfinite(glm::dot(point, point)) || !std::isfinite(glm::dot(pixel, pixel))) return {};
        result.points_.push_back(pixel);
        result.surface_path_.push_back(point);
    }
    result.points_.push_back(result.points_.front());
    return result;
}

}
