/**
 * @file adjustment-tests.cc
 * @brief Probe spatial graph operations through compiled material responses without a GPU.
 */

#include "adjustment-tests.h"
#include "../../components/nerion-render/scene/image-sampler.h"
#include "../../components/nerion-render/shader/shader-graph.h"
#include "../../components/nerion-render/svm/view-response.h"

#include <glm/gtc/quaternion.hpp>

#include <array>
#include <stdexcept>
#include <string>

namespace XOS::Nerion::Test {
namespace {

/*
 * Asymmetric coordinates expose swapped axes and reversed transform orders.
 */
constexpr glm::vec3 kPoint{0.25f, 0.75f, 0};
constexpr glm::vec3 kPivot{-0.125f, 0.5f, 0.375f};
constexpr glm::vec3 kAngles{0.35f, -0.75f, 1.1f};
using Response = Detail::ViewResponse;

/**
 * @brief Read a signed response before the closure clamps material parameters.
 * @param material Published glass shader.
 * @param slot Response channel to probe.
 * @param uv Surface coordinates.
 * @param camera Select the camera or a secondary diffuse path.
 * @return Three components of the register program.
 * @throws std::runtime_error If an analytic branch was baked or discarded.
 */
glm::vec3 Probe(
    const MeshMaterial& material,
    Response::Slot      slot   = Response::BASE,
    glm::vec2           uv     = glm::vec2{kPoint},
    bool                camera = true) {
    const auto& response = material.Standard()->view_response_;
    if (!response || !response->HasPrograms()) {
        throw std::runtime_error("Spatial graph lost its hit program");
    }
    Detail::ShadingPoint point;
    point.uv_ = uv;
    Detail::LightPathState path;
    path.flags_ = camera ? Detail::LightPathState::kCamera : Detail::LightPathState::kDiffuse;
    return response->Evaluate(slot, {0, 0, 1}, {0, 0, 1}, true, 1.f, path, {}, point);
}

/**
 * @brief Reject nonfinite results and errors above single-precision transform tolerance.
 * @param actual Result of the live shader.
 * @param expected Independent GLM reference.
 * @param label Operation under test.
 * @throws std::runtime_error On a component mismatch.
 */
void Expect(glm::vec3 actual, glm::vec3 expected, const char* label) {
    if (!(glm::length(actual - expected) < 3.e-6f)) {
        throw std::runtime_error(std::string{"Incorrect spatial result for "} + label);
    }
}

/**
 * @brief Exercise two reductions sharing more UV terms than there are device registers.
 * @throws std::runtime_error On a lost term, duplicated producer or unstable pipeline layout.
 */
void CheckSharedReductions() {
    /*
     * Finishing either sum first leaves every x live for the other sum.
     * A square also reads the same register twice before its last use.
     */
    constexpr unsigned kCount = 24;
    constexpr float    kStep  = 1.f / 128.f;
    ShaderGraph        graph;
    const auto         u       = graph.SplitXyz(graph.Uv())[0];
    const auto         first   = graph.Multiply(u, kStep);
    auto               sum     = first;
    auto               squares = graph.Multiply(first, first);
    for (unsigned i = 2; i <= kCount; ++i) {
        const auto x = graph.Multiply(u, float(i) * kStep);
        sum          = graph.Sum(sum, x);
        squares      = graph.Sum(squares, graph.Multiply(x, x));
    }
    const auto glass   = graph.GlassNode(graph.Sum(sum, squares));
    const auto initial = graph.Compile(glass);
    graph.Set(first, "b", -kStep);
    const auto edited = graph.Compile();

    /*
     * The sign edit changes the sum by twice its first term, preserving
     * every square. Binary fractions make both closed-form references exact.
     */
    constexpr float kUnit    = kPoint.x * kStep;
    constexpr float kSum     = kUnit * (kCount * (kCount + 1) / 2);
    constexpr float kSquares = kUnit * kUnit * (kCount * (kCount + 1) * (2 * kCount + 1) / 6);
    Expect(Probe(initial), glm::vec3{kSum + kSquares}, "shared reductions");
    Expect(Probe(edited), glm::vec3{kSum + kSquares - 2.f * kUnit}, "edited reductions");
    const auto& a = initial.Standard()->view_response_->programs_[Response::BASE];
    const auto& b = edited.Standard()->view_response_->programs_[Response::BASE];
    if (!a || !b || a->Rows().size() > 4 * kCount || a->Layout() != b->Layout()) {
        throw std::runtime_error("Shared reductions duplicated inputs or changed shader layout");
    }
}

}

/**
 * @brief Validate editable rotations, mappings and both Normal outputs at a shading point.
 * @throws std::runtime_error For lost branches, wrong transforms or duplicate texture storage.
 */
void CheckSpatialNodes() {
    CheckSharedReductions();
    ShaderGraph graph;
    graph.SetBakeSize({4, 4});
    const auto uv    = graph.Uv();
    const auto angle = graph.Sum(graph.SplitXyz(uv)[0], graph.Multiply(graph.LightPath(), 0.25f));
    const auto turn  = graph.Rotate(uv, angle);
    const auto glass = graph.GlassNode(turn);

    /*
     * The same publication must respond to both the ray flag and UV input.
     * A missing axis defaults to positive Z and the pivot defaults to zero.
     */
    const auto          initial = graph.Compile(glass);
    constexpr glm::vec3 kZ{0, 0, 1};
    Expect(Probe(initial), glm::angleAxis(0.5f, kZ) * kPoint, "default axis");
    Expect(
        Probe(initial, Response::BASE, {0.75f, 0.25f}, false),
        glm::angleAxis(0.75f, kZ) * glm::vec3{0.75f, 0.25f, 0},
        "secondary ray");

    /*
     * An unbound image on an inactive input must never enter the program.
     * Reuse the same node and leave its free axis set across mode switches.
     */
    const auto unbound = graph.Add(NodeKind::IMAGE);
    graph.Connect(unbound, "color", turn.first, "rotation");
    graph.Set(turn, "center", kPivot);
    constexpr std::array               kModes{"AXIS_ANGLE", "X_AXIS", "Y_AXIS", "Z_AXIS"};
    constexpr std::array<glm::vec3, 4> kAxes{
        {{1, -2, 3}, {1, 0, 0}, {0, 1, 0}, kZ}
    };
    graph.Set(turn, "axis", kAxes.front());
    for (unsigned i = 0; i < kModes.size(); ++i) {
        graph.Set(turn, "rotationType", std::string{kModes[i]});
        for (bool inverse : {false, true}) {
            graph.Set(turn, "invert", inverse);
            const auto q = glm::angleAxis(inverse ? -0.5f : 0.5f, glm::normalize(kAxes[i]));
            Expect(Probe(graph.Compile(glass)), kPivot + q * (kPoint - kPivot), kModes[i]);
        }
    }
    const auto zero = graph.Glass(graph.Rotate(kPoint, 1.f, uv, kPivot));
    Expect(Probe(zero, Response::BASE, {0, 0}), kPoint, "zero axis");

    /*
     * A quaternion gives an independent reference for the XYZ basis and
     * its inverse. The inverse must reverse the order of all three axes.
     */
    const glm::quat basis{kAngles};
    for (bool inverse : {false, true}) {
        const auto euler = graph.RotateEuler(uv, kAngles, kPivot, inverse);
        graph.Connect(unbound, "alpha", euler.first, "angle");
        graph.Connect(unbound, "color", euler.first, "axis");
        const auto q = inverse ? glm::conjugate(basis) : basis;
        Expect(Probe(graph.Glass(euler)), kPivot + q * (kPoint - kPivot), "Euler XYZ");
    }

    /*
     * Compare forward, inverse and inverse-transpose transforms. Collapsing
     * one axis must remove that component before normalizing the direction.
     */
    constexpr glm::vec3 kScale{2, -3, 0.5f};
    const auto          mapping = graph.Mapping(uv, kPivot, kAngles, kScale);
    const auto          mapped  = graph.GlassNode(mapping);
    Expect(Probe(graph.Compile(mapped)), basis * (kPoint * kScale) + kPivot, "point");
    graph.Set(mapping, "transform", std::string{"TEXTURE"});
    Expect(
        Probe(graph.Compile(mapped)),
        (glm::conjugate(basis) * (kPoint - kPivot)) / kScale,
        "texture");
    graph.Set(mapping, "transform", std::string{"VECTOR"});
    graph.Connect(unbound, "color", mapping.first, "offset");
    Expect(Probe(graph.Compile(mapped)), basis * (kPoint * kScale), "direction");
    graph.Set(mapping, "transform", std::string{"NORMAL"});
    graph.Set(mapping, "scale", glm::vec3{0, -3, 1});
    Expect(Probe(graph.Compile(mapped)), basis * glm::vec3{0, -1, 0}, "normal mapping");

    const auto dot    = graph.NormalDot(uv, {-2, 0, 0});
    const auto normal = graph.Glass(graph.Output(dot, "normal"), dot);
    Expect(Probe(normal), {-1, 0, 0}, "reference normal");
    Expect(Probe(normal, Response::ROUGHNESS), glm::vec3{-glm::normalize(kPoint).x}, "normal dot");
    Expect(Probe(normal, Response::ROUGHNESS, {0, 0}), glm::vec3{0}, "zero normal");

    /*
     * Share a planar mapping between a native image and a continuous field.
     */
    const auto shifted = graph.Mapping(uv, glm::vec3{0.5f, 0, 0});
    const auto source  = Texture::Checkerboard(2, 1);
    const auto image   = graph.ImageTexture(source);
    graph.Connect(shifted, image, "vector");
    const auto shared = graph.Glass(image, graph.SplitXyz(shifted)[0]);
    if (Texture::ImageSource(shared.map_) != source ||
        Detail::SampleMaterialTexture(*shared.map_, glm::vec2{kPoint}).r != 1.f) {
        throw std::runtime_error("Shared mapping lost its native image view");
    }
    Expect(Probe(shared, Response::ROUGHNESS), glm::vec3{0.75f}, "shared mapping");
}

}  // namespace XOS::Nerion::Test
