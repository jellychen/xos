/**
 * @file stroke.cc
 * @brief Convert a camera-space path to parallel or convergent knife rays.
 */
#include "stroke.h"
#include "../face/knife-plan.h"
#include <glm/geometric.hpp>
#include <glm/matrix.hpp>
#include <algorithm>
#include <cmath>
#include <optional>
#include <numbers>

namespace XOS::TS::Surface::KnifeOps {
namespace {

/** @brief Reject singular projections before converting back to local floats. */
std::optional<glm::vec3> Cartesian(glm::dvec4 v) {
    if (v.w == 0) {
        return {};
    }
    glm::vec3 point(glm::dvec3(v) / v.w);
    if (!std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z)) {
        return {};
    }
    return point;
}

/** @brief Map logical coordinates to the OpenGL clip convention. */
glm::dvec4 Clip(glm::vec2 pixel, glm::vec2 size, double depth) {
    return {2. * pixel.x / size.x - 1., 1. - 2. * pixel.y / size.y, depth, 1.};
}

}

std::vector<glm::vec2> Stroke::Outline(glm::vec2 center, glm::vec2 rim, int sides) {
    const auto v = rim - center;
    const double length = glm::dot(v, v);
    if (sides < 3 || sides > 128 || !std::isfinite(length) || length < 9) return {};
    std::vector<glm::vec2> loop;
    loop.reserve(sides + 1);
    for (int i = 0; i < sides; ++i) {
        const double angle = i * (2 * std::numbers::pi / sides);
        loop.emplace_back(center + v * float(std::cos(angle)) +
                          glm::vec2(-v.y, v.x) * float(std::sin(angle)));
    }
    loop.front() = rim;
    loop.push_back(rim);
    return loop;
}

glm::vec2 Stroke::Snap(glm::vec2 cursor, glm::vec3 a, glm::vec3 b, float radius) const {
    const auto u = local_to_clip_ * glm::dvec4(a, 1);
    const auto v = local_to_clip_ * glm::dvec4(b, 1);
    if (u.w <= 0 || v.w <= 0) {
        return cursor;
    }
    const auto pixel = [&](glm::dvec4 p) {
        return glm::vec2(.5 + .5 * p.x / p.w, .5 - .5 * p.y / p.w) * viewport_;
    };
    const auto start = pixel(u);
    const auto delta = pixel(v) - start;
    const auto span = glm::dot(delta, delta);
    const auto t = span > 0 ? std::clamp(glm::dot(cursor - start, delta) / span, 0.f, 1.f) : 0.f;
    const auto near = start + delta * t;
    return glm::distance(cursor, near) <= radius ? near : cursor;
}

std::shared_ptr<Mesh> Stroke::Apply(const Mesh& source, std::size_t expected_faces, Edges* edges) const {
    if (edges) edges->clear();
    if (source.FacesCount() != expected_faces || points_.size() < 2 || !(viewport_.x > 0 && viewport_.y > 0)) {
        return {};
    }
    if (!source.IsManifoldSurface()) return {};
    const bool planar = !surface_path_.empty();
    if (planar && (surface_path_.size() < 3 || points_.size() != surface_path_.size() + 1 ||
                   points_.front() != points_.back())) return {};
    const auto inverse = glm::inverse(local_to_clip_);
    const auto eye = inverse * glm::dvec4(0, 0, 1, 0);
    if (!planar && perspective_ && (!std::isfinite(eye.w) || eye.w == 0)) {
        return {};
    }
    const bool closed = points_.size() > 3 && points_.front() == points_.back();
    std::vector<glm::vec3> path;
    if (!planar) path.reserve(points_.size());
    for (std::size_t i = 0; !planar && i < points_.size() - closed; ++i) {
        const auto point = inverse * Clip(points_[i], viewport_, 0);
        if (!std::isfinite(point.w) || point.w <= 0) {
            return {};
        }
        // Extend the ray before converting to float to avoid cancellation near a distant eye.
        const auto sample = Cartesian(perspective_
            ? point / point.w * 1024. - 1023. * eye / eye.w : point);
        if (!sample || (!path.empty() && *sample == path.back())) {
            return {};
        }
        path.push_back(*sample);
    }
    const FaceOps::KnifeOptions options{closed, through_};
    Surface::Detail::ContactIndex index;
    if (!FaceOps::Detail::PrepareCut(source, index)) return {};
    glm::dvec3 origin{}, ray{};
    if (planar) {
        if (through_) ray = projection_;
    } else if (perspective_) {
        origin = glm::dvec3(eye) / eye.w;
    } else {
        const auto length = glm::length(glm::dvec3(eye));
        if (!(length > 0 && std::isfinite(length))) return {};
        ray = glm::dvec3(eye) / length;
    }
    Edges staged;
    auto result = FaceOps::Detail::Stroke(index, planar ? surface_path_ : path, ray,
                                          !planar && perspective_ ? &origin : nullptr,
                                          options, edges ? &staged : nullptr);
    if (!result || !result->IsManifoldSurface()) {
        return {};
    }
    if (edges) *edges = std::move(staged);
    return result;
}

}
