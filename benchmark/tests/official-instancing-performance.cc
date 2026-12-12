/**
 * @file official-instancing-performance.cc
 * @brief Reproduce the original 1,000 Suzanne instances and the stock normal visualization.
 */

#include "official-instancing-performance.h"
#include "official-frame-sequence.h"

#include "../../common/json/codec.h"
#include "../../components/nerion/renderable/instanced-mesh.h"
#include "../../components/nerion/scene/camera/perspective.h"
#include "../../components/nerion/scene/material/normal.h"
#include "../../components/nerion/scene/scene.h"

#include <glm/gtc/quaternion.hpp>

#include <array>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <memory>
#include <numbers>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace XOS::Nerion::test {
namespace {

/**
 * @brief Borrow a required member of the pinned asset, diagnosing malformed input.
 * @param object Object that owns the member.
 * @param key Required member's name.
 * @return Required JSON value owned by the object.
 */
const Common::Value& Member(const Common::Value& object, std::string_view key) {
    if (const auto* value = object.Find(key)) {
        return *value;
    }
    throw std::runtime_error("Missing Suzanne BufferGeometry member " + std::string{key});
}

/**
 * @brief Read one position component from a JSON number.
 * @param value Integer or decimal component from the source Float32Array.
 * @return Value rounded to the precision of the original position buffer.
 */
float PositionComponent(const Common::Value& value) {
    if (const auto* integer = value.GetScalar<std::int64_t>()) {
        return static_cast<float>(*integer);
    }
    if (const auto* number = value.GetScalar<double>()) {
        return static_cast<float>(*number);
    }
    throw std::runtime_error("Suzanne BufferGeometry contains a nonnumeric position");
}

/**
 * @brief Read the fixture's indexed triangle data, with the same smooth normals as the page.
 * @param path The stock Suzanne asset. Only the pinned indexed position format is required.
 * @return Shared native geometry ready for instancing.
 */
std::shared_ptr<Geometry> LoadSuzanne(const std::filesystem::path& path) {
    std::ifstream source{path};
    if (!source) {
        throw std::runtime_error("Cannot read the official Suzanne BufferGeometry asset");
    }
    const std::string bytes{std::istreambuf_iterator<char>{source}, {}};
    const auto parsed = Common::ParseJson(bytes);
    if (!parsed) {
        throw std::runtime_error("Invalid Suzanne BufferGeometry JSON");
    }
    // The original asset has 505 vertices and 967 indexed triangles.
    constexpr std::size_t kPositionComponents = 505 * 3;
    constexpr std::size_t kTriangleIndices    = 967 * 3;
    const auto& data      = Member(parsed.GetValue(), "data");
    const auto& position  = Member(Member(data, "attributes"), "position");
    const auto* positions = Member(position, "array").GetArray();
    const auto* indices   = Member(Member(data, "index"), "array").GetArray();
    if (!positions || positions->size() != kPositionComponents ||
        !indices || indices->size() != kTriangleIndices) {
        throw std::runtime_error("Expected the original indexed Suzanne triangle layout");
    }
    std::vector<Vertex> vertices(positions->size() / 3);
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        vertices[i].position_ = {PositionComponent((*positions)[3 * i]),
                                 PositionComponent((*positions)[3 * i + 1]),
                                 PositionComponent((*positions)[3 * i + 2])};
    }
    std::vector<std::uint32_t> triangles;
    triangles.reserve(indices->size());
    for (const auto& item : *indices) {
        const auto* index = item.GetScalar<std::int64_t>();
        if (!index || *index < 0 || static_cast<std::size_t>(*index) >= vertices.size()) {
            throw std::runtime_error("Suzanne BufferGeometry index is out of bounds");
        }
        triangles.push_back(static_cast<std::uint32_t>(*index));
    }
    auto geometry = std::make_shared<Geometry>(std::move(vertices), std::move(triangles));
    geometry->ComputeVertexNormals();
    return geometry;
}

/**
 * @brief Add the original instanced workload with seeded placements and uniform rotations.
 * @param scene Scene retaining both the geometry and instance stream.
 * @param asset Pinned Suzanne JSON data.
 */
void ConfigureInstances(Scene& scene, const std::filesystem::path& asset) {
    constexpr std::size_t kCount = 1000;
    constexpr double      kTurn  = 2.0 * std::numbers::pi;
    scene.SetMsaaSamples(4);
    scene.mirrored_msaa_ = true;
    scene.background_ = Color{1, 1, 1, 1};
    const auto mesh = scene.CreateChild<InstancedMesh>(
        LoadSuzanne(asset), MeshNormalMaterial{}, kCount);

    // Match the reference's seeded input order and compose in double before its Float32 write.
    std::uint32_t state = 0x4e585231u;
    const auto    random = [&] {
        state = state * 1664525u + 1013904223u;
        return static_cast<double>(state) / 4294967296.0;
    };
    std::vector<std::array<float, 16>> matrices(kCount);
    for (auto& matrix : matrices) {
        const glm::dvec4 position{40 * random() - 20, 40 * random() - 20, 40 * random() - 20, 1};
        const double angleX = kTurn * random();
        const double angleZ = kTurn * random();
        const double mix    = random();
        const double rootX  = std::sqrt(1 - mix);
        const double rootZ  = std::sqrt(mix);
        const glm::dquat rotation{rootZ * std::cos(angleZ), rootX * std::sin(angleX),
                                 rootX * std::cos(angleX), rootZ * std::sin(angleZ)};
        const double scale = random();
        auto model = glm::mat4_cast(rotation);
        for (glm::length_t column = 0; column < 3; ++column) {
            model[column] *= scale;
        }
        model[3] = position;
        for (std::size_t index = 0; index < matrix.size(); ++index) {
            matrix[index] = static_cast<float>(model[index / 4][index % 4]);
        }
    }
    mesh->SetMatrices(matrices);
}

/**
 * @brief Apply the original OrbitControls angular step at the given one-based tick.
 * @param camera Stock 70 degree camera orbiting the origin.
 * @param frame Shared tick for captures and timing.
 */
void SetOrbit(PerspectiveCamera& camera, unsigned frame) {
    const double angle = -static_cast<double>(frame) * (4 * std::numbers::pi / 3600.0);
    camera.position_.Set(30 * std::sin(angle), 0, 30 * std::cos(angle));
    camera.LookAt(0, 0, 0);
}

}  // namespace

/**
 * @brief Export the default original example poses without color-converting normal values.
 * @param renderer Native device used for image readback.
 * @param asset Path to the pinned Suzanne geometry.
 * @return Stacked 640 by 432 frames at the common capture ticks.
 */
Image CaptureOfficialInstancingPerformance(Isolated& renderer, const std::filesystem::path& asset) {
    Scene             scene;
    PerspectiveCamera camera{70, 1, 100};
    ConfigureInstances(scene, asset);
    const SceneView view{scene, camera};
    // MeshNormalMaterial writes encoded XYZ directly to the reference canvas.
    return CaptureOfficialFrames(renderer, view, [&](unsigned frame) { SetOrbit(camera, frame); },
                                 kOfficialCaptureFrames, {}, true);
}

/**
 * @brief Measure camera updates and stock instance rendering using the same output as capture.
 * @param options Native backend and driver choices.
 * @param asset Path to the original geometry, read and staged outside the measured frames.
 */
void BenchmarkOfficialInstancingPerformance(
    const IsolatedOptions& options, const std::filesystem::path& asset) {
    Scene             scene;
    PerspectiveCamera camera{70, 1, 100};
    ConfigureInstances(scene, asset);
    const SceneView view{scene, camera};
    BenchmarkOfficialFrames(options, view, [&](unsigned frame) { SetOrbit(camera, frame); },
                            {}, {}, true);
}

}  // namespace XOS::Nerion::test
