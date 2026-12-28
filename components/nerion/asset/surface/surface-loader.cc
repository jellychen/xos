/** @file surface-loader.cc
 * @brief Retain native CAD topology alongside the render scene. Never flatten instances.
 */
#include "surface-loader.h"
#include "../../renderable/line.h"
#include "../../scene/mesh.h"
#include "../../scene/material/standard.h"
#include "solid/io/geometry.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <stdexcept>
#include <glm/gtc/type_ptr.hpp>

namespace XOS::Nerion {
namespace CAD = TS::Solid;

namespace {
constexpr size_t kFileLimit     = 64u << 20;
constexpr size_t kVertexLimit   = 20000000;
constexpr size_t kTriangleLimit = 33000000;

Vec3 Position(glm::dvec3 v) {
    auto point = glm::vec3(v);
    if (!std::isfinite(glm::length(point))) {
        throw std::invalid_argument("Non-finite CAD position");
    }
    return {point.x, point.y, point.z};
}

std::shared_ptr<Geometry>
Triangles(const CAD::RenderMesh& mesh, size_t& verticesLeft, size_t& trianglesLeft) {
    if (!mesh || mesh.positions_.size() != mesh.normals_.size() ||
        mesh.positions_.size() > verticesLeft || mesh.triangles_.empty() ||
        mesh.triangles_.size() > trianglesLeft) {
        throw std::invalid_argument("Invalid or oversized CAD tessellation");
    }
    verticesLeft -= mesh.positions_.size();
    trianglesLeft -= mesh.triangles_.size();
    std::vector<Vertex> vertices(mesh.positions_.size());
    for (size_t i = 0; i < vertices.size(); ++i) {
        vertices[i].position_ = Position(glm::dvec3(mesh.positions_[i]) + mesh.origin_);
        vertices[i].normal_   = Position(mesh.normals_[i]);
        if (mesh.uvs_.size() == vertices.size()) {
            vertices[i].uv_ = {mesh.uvs_[i].x, mesh.uvs_[i].y};
        }
    }
    std::vector<uint32_t> indices;
    indices.reserve(mesh.triangles_.size() * 3);
    for (auto t : mesh.triangles_) {
        if (std::max({t.x, t.y, t.z}) >= vertices.size()) {
            throw std::invalid_argument("Invalid CAD index");
        }
        indices.insert(indices.end(), {t.x, t.y, t.z});
    }
    return std::make_shared<Geometry>(std::move(vertices), std::move(indices));
}

// Split at every native knot and refine in parameter space only for display.
std::shared_ptr<Geometry> Profile(const CAD::Curve& curve, double tolerance, size_t& budget) {
    std::vector<Vertex> points;
    auto                append = [&](glm::dvec3 p) {
        if (!budget) {
            throw std::length_error("CAD curve budget exceeded");
        }
        --budget;
        points.emplace_back().position_ = Position(p);
    };
    auto sample =
        [&](auto&& self, double a, double b, glm::dvec3 p, glm::dvec3 q, int depth) -> void {
        auto mid = std::lerp(a, b, .5);
        auto m   = curve.Point(mid).value();
        if (depth < 16 &&
            (glm::length(m - (p + q) * .5) > tolerance ||
             glm::length(curve.Point(std::lerp(a, b, .25)).value() - glm::mix(p, q, .25)) >
                 tolerance ||
             glm::length(curve.Point(std::lerp(a, b, .75)).value() - glm::mix(p, q, .75)) >
                 tolerance)) {
            self(self, a, mid, p, m, depth + 1);
            self(self, mid, b, m, q, depth + 1);
        } else {
            append(q);
        }
    };
    auto   range = curve.Space().Range();
    double a     = range.x;
    append(curve.Point(a).value());
    for (double b : curve.Space().Knots()) {
        if (b <= a || b > range.y) {
            continue;
        }
        sample(sample, a, b, curve.Point(a).value(), curve.Point(b).value(), 0);
        a = b;
    }
    return std::make_shared<Geometry>(PrimitiveTopology::LINE_STRIP, std::move(points));
}
}

ModelAsset SurfaceLoader::Load(const std::filesystem::path& path, double tolerance) const {
    if (!std::isfinite(tolerance) || tolerance <= 0) {
        throw std::invalid_argument("Invalid CAD tolerance");
    }
    const auto size = std::filesystem::file_size(path);
    if (!size || size > kFileLimit) {
        throw std::length_error("CAD file must be between 1 byte and 64 MiB");
    }
    std::string bytes(size, 0);
    if (!std::ifstream(path, std::ios::binary).read(bytes.data(), size)) {
        throw std::runtime_error("Unable to read CAD file");
    }
    ModelAsset asset;
    asset.cad_ = Decode(bytes);
    if (!asset.cad_) {
        throw std::invalid_argument("Unsupported or invalid CAD model");
    }
    const auto& source            = *asset.cad_;
    auto        root              = std::make_shared<Group>();
    root->name_                   = path.stem().string();
    size_t               vertices = kVertexLimit, triangles = kTriangleLimit;
    MeshStandardMaterial material;
    material.color_ = {.68f, .72f, .78f, 1.f};
    std::vector<std::shared_ptr<Geometry>> cache(source.bodies_.size());
    for (const auto& instance : source.Instances()) {
        auto& geometry = cache.at(instance.body_);
        if (!geometry) {
            geometry = Triangles(
                source.bodies_[instance.body_].Triangulate(tolerance), vertices, triangles);
        }
        auto node            = root->CreateChild<Mesh>(geometry, MeshMaterial(material));
        node->name_          = "Body " + std::to_string(instance.body_ + 1);
        const auto placement = glm::mat4(instance.transform_);
        auto&      matrix    = node->matrix_.emplace();
        std::copy_n(glm::value_ptr(placement), 16, matrix.begin());
        for (float x : matrix) {
            if (!std::isfinite(x)) {
                throw std::invalid_argument("Invalid CAD placement");
            }
        }
    }
    material.side_ = MaterialSide::DOUBLE;
    size_t index   = 0;
    auto   sheet   = [&](const auto& patch) {
        auto geometry = Triangles(patch.Triangulate(tolerance), vertices, triangles);
        auto node     = root->CreateChild<Mesh>(geometry, MeshMaterial(material));
        node->name_   = "Surface " + std::to_string(++index);
    };
    for (auto& patch : source.surfaces_) {
        sheet(patch);
    }
    for (auto& disk : source.circular_sheets_) {
        sheet(disk);
    }
    index = 0;
    for (auto& curve : source.curves_) {
        auto line   = root->CreateChild<Line>(Profile(curve, tolerance, vertices));
        line->name_ = "Curve " + std::to_string(++index);
    }
    if (root->Children().empty()) {
        throw std::invalid_argument("No renderable CAD geometry");
    }
    asset.scene_ = std::move(root);
    return asset;
}
}
