/**
 * @file volume-tests.cc
 * @brief Analytic tests for homogeneous absorption, scattering and emission across trace backends.
 */

#include "volume-tests.h"
#include "../../common/json/nlohmann/json.hpp"
#include "../../components/nerion-render/render.h"
#include "../../components/nerion-render/svm/closure-set.h"
#include "../../components/nerion-render/svm/light-path-state.h"
#include "../../components/nerion-render/svm/nodes/spectrum.h"
#include "../../components/nerion-render/svm/nodes/volume-distribution.h"

#include <glm/exponential.hpp>

#include <array>
#include <cmath>
#include <fstream>
#include <limits>
#include <memory>
#include <numbers>
#include <stdexcept>
#include <string>
#include <variant>

namespace XOS::Nerion::Test {
namespace {

/**
 * @brief Reject unsupported closure combinations before publishing a material.
 * @param compile Invalid graph operation.
 * @throws std::runtime_error When compilation succeeds.
 */
void CheckRejected(const auto& compile) {
    try {
        compile();
    } catch (const std::logic_error&) {
        return;
    }
    throw std::runtime_error("Invalid volume graph was published");
}

/**
 * @brief Require distinct domains, immutable links and preserved extinction on mixed leaves.
 * @throws std::runtime_error For an invalid publication or stale coefficient.
 */
void CheckVolumes() {
    ShaderGraph graph;
    const auto  medium = graph.VolumeAbsorptionNode();
    const auto  frozen = graph.Compile(medium);
    const auto  base   = graph.DiffuseNode(Color{1, 1, 1});
    const auto  glass  = graph.RefractionNode(Color{1, 1, 1});
    CheckRejected([&] { (void)graph.Bake(medium, "volume", {1, 1}); });
    CheckRejected([&] { graph.SetSurface(medium); });
    CheckRejected([&] { graph.SetVolume(base); });
    CheckRejected([&] { (void)graph.Compile(graph.AddShader(medium, glass)); });
    const auto recovered = graph.Compile();
    if (!recovered.Standard() || !recovered.Standard()->volume_only_ ||
        recovered.Standard()->volume_absorption_ != frozen.Standard()->volume_absorption_) {
        throw std::runtime_error("A rejected mixed-domain root replaced the valid volume terminal");
    }
    graph.Set(medium, "density", 4.f);
    const auto  surface  = graph.MixShader(base, glass);
    const auto  changed  = graph.Compile(surface);
    const auto* standard = changed.Standard();
    if (!frozen.Standard() || !frozen.Standard()->volume_only_ || !frozen.Standard()->has_volume_ ||
        !standard || !standard->has_volume_ || !standard->closures_ ||
        standard->closures_->leaves_.size() != 2 ||
        glm::length(frozen.Standard()->volume_absorption_ - glm::vec3{0.2f}) > 1e-6f) {
        throw std::runtime_error("Volume edit invalidated an earlier publication");
    }
    for (const auto& leaf : standard->closures_->leaves_) {
        const auto* branch = leaf.material_.Standard();
        if (!branch || glm::length(branch->volume_absorption_ - glm::vec3{0.8f}) > 1e-6f) {
            throw std::runtime_error("Mixed surface lost the graph medium");
        }
    }
    graph.SetVolume(graph.VolumeAbsorptionNode(Color{0, 0, 0}, graph.Facing()));
    CheckRejected([&] { (void)graph.Compile(); });
    graph.ClearVolume();
    const auto restored = graph.Compile();
    if (restored.Standard()->has_volume_ ||
        restored.Standard()->volume_absorption_ != glm::vec3{0}) {
        throw std::runtime_error("Failed publication contaminated the recovered surface");
    }
}

/**
 * @brief Stress repeated references, duplicate angles and changing branch weights.
 * @throws std::runtime_error For duplicated lobes, invalid probabilities or stale snapshots.
 */
void CheckPhaseReuse() {
    ShaderGraph graph;

    /**
     * @brief More distinct phases than a typical fixed-size shader closure array.
     */
    constexpr unsigned kCount = 128;
    const Color        white{1.f, 1.f, 1.f};
    const auto         first = graph.VolumeScatterNode(white, 1.f, -0.5f);
    auto               root  = first;
    for (unsigned i = 1; i < kCount; ++i) {
        const auto term = graph.VolumeScatterNode(white, 1.f, float(i) / kCount - 0.5f);
        root            = graph.AddShader(root, term);
    }
    /*
     * Reusing the same subgraph on both wires must preserve the distribution
     * without expanding it exponentially. A final duplicate doubles one weight.
     */
    for (unsigned i = 0; i < 24; ++i) {
        root = graph.MixShader(root, root, 0.25f);
    }
    const auto before = graph.Compile(graph.AddShader(root, first));
    graph.Set(first, "density", 0.f);
    const auto  after   = graph.Compile();
    const auto& full    = before.Standard()->volume_distribution_;
    const auto& reduced = after.Standard()->volume_distribution_;
    if (!full || !reduced || full->lobes_.size() != kCount ||
        reduced->lobes_.size() != kCount - 1 ||
        full->lobes_.front().scattering_ != glm::vec3{2.f} ||
        full->lobes_.front().probability_ != 2.f / (kCount + 1) ||
        reduced->lobes_.front().probability_ != 1.f / (kCount - 1)) {
        throw std::runtime_error("Shared scatter subgraph lost weights or duplicated phases");
    }
}

/**
 * @brief Check homogeneous scatter publications, phase limits and unsupported connections.
 * @throws std::runtime_error For stale node state or an invalid volume accepted by the compiler.
 */
void CheckScatterGraph() {
    ShaderGraph graph;
    const Color tint{0.25f, 0.5f, 1.f};
    const auto  scatter = graph.VolumeScatterNode(tint, 1.f, 0.5f);
    const auto  absorb  = graph.VolumeAbsorptionNode(tint, 1.f);
    graph.SetVolume(graph.MixShader(absorb, scatter, 0.5f));
    const auto mixed = graph.Compile();

    /*
     * Halving the two densities before addition gives the same coefficients
     * as the original equal mix. Later edits must preserve both snapshots.
     */
    graph.Set(scatter, "density", 0.5f);
    graph.Set(absorb, "density", 0.5f);
    graph.SetVolume(graph.AddShader(absorb, scatter));
    const auto added = graph.Compile();
    graph.Set(scatter, "anisotropy", 1.f);
    const auto forward = graph.Compile(scatter);
    graph.Set(scatter, "anisotropy", -1.f);
    graph.Set(scatter, "density", 0.f);
    const auto empty = graph.Compile();
    graph.Remove(scatter);
    CheckRejected([&] { graph.SetVolume(scatter); });
    for (const auto* snapshot : {mixed.Standard(), added.Standard()}) {
        if (!snapshot || !snapshot->volume_only_ || !snapshot->has_volume_scatter_ ||
            snapshot->volume_absorption_ != glm::vec3{0.375f, 0.25f, 0.f} ||
            snapshot->volume_scattering_ != glm::vec3{0.125f, 0.25f, 0.5f} ||
            snapshot->volume_anisotropy_ != 0.5f) {
            throw std::runtime_error(
                "Volume Scatter changed a frozen absorption or scattering term");
        }
    }
    if (!forward.Standard() || forward.Standard()->volume_anisotropy_ != 0.999f ||
        !empty.Standard() || !empty.Standard()->has_volume_scatter_ ||
        empty.Standard()->volume_scattering_ != glm::vec3{0} ||
        empty.Standard()->volume_anisotropy_ != -0.999f) {
        throw std::runtime_error("Volume Scatter lost phase limits or zero-density state");
    }

    /*
     * Check each rejection at the graph terminal so partially evaluated
     * coefficients cannot silently replace the last valid material.
     */
    const auto publish = [&](ShaderNodeId volume) {
        graph.SetVolume(volume);
        (void)graph.Compile();
    };
    const auto first  = graph.VolumeScatterNode(tint, 1.f, 0.25f);
    const auto second = graph.VolumeScatterNode(tint, 1.f, -0.25f);
    CheckRejected([&] { graph.SetSurface(first); });
    CheckRejected([&] { graph.Set(first, "phase", std::string{"UNKNOWN"}); });
    CheckRejected([&] { (void)graph.Bake(first, "volume", {1, 1}); });
    CheckRejected([&] { publish(graph.VolumeScatterNode(tint, graph.Facing())); });
    CheckRejected([&] { publish(graph.VolumeScatterNode(tint, 1.f, graph.Facing())); });
    CheckRejected([&] {
        constexpr float kMaximum = std::numeric_limits<float>::max();
        const auto      a        = graph.VolumeAbsorptionNode(Color{0, 0, 0}, kMaximum);
        const auto      b        = graph.VolumeScatterNode(Color{1, 1, 1}, kMaximum);
        publish(graph.AddShader(a, b));
    });
    const auto doubled = graph.Compile(graph.AddShader(first, first));
    if (!doubled.Standard() ||
        doubled.Standard()->volume_scattering_ != glm::vec3{0.5f, 1.f, 2.f}) {
        throw std::runtime_error("A reused scattering node lost one branch of the sum");
    }
    const auto nested = graph.Compile(graph.MixShader(
        graph.AddShader(first, second), graph.MixShader(first, second, 0.5f), 0.25f));
    if (!nested.Standard() || !nested.Standard()->volume_only_ ||
        nested.Standard()->volume_scattering_ != glm::vec3{0.4375f, 0.875f, 1.75f}) {
        throw std::runtime_error("Nested volume combination was bound to the wrong terminal");
    }
    const auto glass = graph.RefractionNode(Color{1, 1, 1});
    CheckRejected([&] { (void)graph.Compile(glass); });
    graph.ClearVolume();
    const auto restored = graph.Compile(glass);
    if (!restored.Standard() || restored.Standard()->has_volume_scatter_) {
        throw std::runtime_error("Disconnected scattering survived on the glass surface");
    }

    /*
     * A phase event follows transmission without incrementing any surface
     * counter. The separate emitter endpoint adds one more depth unit.
     */
    Detail::LightPathState path;
    path.Scatter(false, true, true);
    path.ScatterVolume();
    if (path.flags_ != Detail::LightPathState::kVolume || path.Read(9, 0.f) != 2.f ||
        path.Read(13, 0.f) != 1.f || path.Emitter().Read(9, 0.f) != 3.f) {
        throw std::runtime_error("Volume Scatter lost the incoming event or path depth");
    }
}

/**
 * @brief Check direct coefficient sockets, signed emission and shared volume subgraphs.
 * @throws std::runtime_error If graph edits mutate a snapshot or invalid extinction is accepted.
 */
void CheckCoefficientGraph() {
    ShaderGraph graph;
    const auto  defaults = graph.VolumeCoefficients();
    const auto* medium   = defaults.Standard();
    if (!medium || !medium->volume_only_ || medium->volume_absorption_ != glm::vec3{1} ||
        medium->volume_scattering_ != glm::vec3{1} || medium->volume_emission_ != glm::vec3{0}) {
        throw std::runtime_error("Volume Coefficients lost its unit defaults");
    }

    /*
     * Both sides of the sum and the second mix input share one node.
     * Dyadic weights keep the expected coefficients exactly representable.
     */
    const auto source = graph.Xyz(0.5f, -0.25f, 0.125f);
    const auto node   = graph.VolumeCoefficientsNode(0.25f, 0.5f, source);
    const auto root   = graph.MixShader(graph.AddShader(node, node), node, 0.25f);
    const auto frozen = graph.Compile(root);
    graph.Set(source, "y", 0.75f);
    graph.Set(node, "absorption", glm::vec3{0.5f, 0.25f, 0.f});
    graph.Set(node, "scatter", glm::vec3{0.125f, 0.f, 0.25f});
    const auto linked = graph.Compile();
    graph.Disconnect(node, "emission");
    graph.Set(node, "emission", glm::vec3{-0.5f});
    const auto  literal = graph.Compile(node);
    const auto* before  = frozen.Standard();
    const auto* after   = linked.Standard();
    if (!before || !after || !literal.Standard() ||
        before->volume_absorption_ != glm::vec3{0.4375f} ||
        before->volume_scattering_ != glm::vec3{0.875f} ||
        before->volume_emission_ != 1.75f * glm::vec3{0.5f, -0.25f, 0.125f} ||
        after->volume_absorption_ != 1.75f * glm::vec3{0.5f, 0.25f, 0.f} ||
        after->volume_scattering_ != 1.75f * glm::vec3{0.125f, 0.f, 0.25f} ||
        after->volume_emission_ != 1.75f * glm::vec3{0.5f, 0.75f, 0.125f} ||
        literal.Standard()->volume_emission_ != glm::vec3{-0.5f}) {
        throw std::runtime_error("Volume coefficient edits lost a shared input or snapshot");
    }

    /*
     * Only the source is signed. Each invalid channel must fail even
     * when adding the other coefficient would make total extinction positive.
     */
    for (const auto* socket : {"absorption", "scatter"}) {
        const auto invalid = graph.VolumeCoefficientsNode();
        graph.Set(invalid, socket, glm::vec3{1.f, -0.25f, 1.f});
        try {
            (void)graph.Compile(invalid);
        } catch (const std::domain_error&) {
            continue;
        }
        throw std::runtime_error(std::string{"Accepted negative volume "} + socket);
    }
    CheckRejected([&] { (void)graph.VolumeCoefficients(0.f, 0.f, graph.Geometry().position_); });
    CheckRejected([&] {
        const auto bright =
            graph.VolumeCoefficientsNode(0.f, 0.f, std::numeric_limits<float>::max());
        (void)graph.Compile(graph.AddShader(bright, bright));
    });
    const auto recovered = graph.Compile();
    if (!recovered.Standard() || recovered.Standard()->volume_emission_ != glm::vec3{-0.5f}) {
        throw std::runtime_error("Rejected coefficients replaced the last valid source");
    }
}

/**
 * @brief Verify Principled Volume defaults, shared inputs and coefficient composition.
 * @throws std::runtime_error For a stale publication or incorrect spectral coefficient.
 */
void CheckPrincipledVolumeGraph() {
    ShaderGraph graph;
    const auto  defaults = graph.PrincipledVolume();
    const auto* medium   = defaults.Standard();
    if (!medium || !medium->volume_only_ || medium->volume_scattering_ != glm::vec3{0.5f} ||
        medium->volume_absorption_ != glm::vec3{0.5f} || medium->volume_anisotropy_ != 0.f ||
        medium->volume_emission_ != glm::vec3{0}) {
        throw std::runtime_error("Principled Volume lost its default neutral medium");
    }

    /*
     * One scalar controls density and strength through separate links.
     * Missing grid attributes leave the authored inputs unchanged. The
     * square root of the blue absorption tint exceeds one and saturates.
     */
    const auto             scale = graph.Sum(1.f, 1.f);
    const auto             tint  = graph.Rgb(0.25f, 0.5f, 0.75f);
    PrincipledVolumeInputs inputs;
    if (!inputs.color_attribute_.empty() || inputs.density_attribute_ != "density" ||
        inputs.temperature_attribute_ != "temperature") {
        throw std::runtime_error("Unexpected Principled Volume attribute defaults");
    }
    inputs.color_                 = tint;
    inputs.density_               = scale;
    inputs.anisotropy_            = -0.5f;
    inputs.absorption_color_      = Color{0.25f, 0.0625f, 4.f};
    inputs.emission_strength_     = scale;
    inputs.emission_color_        = Color{0.125f, 0.25f, 0.375f};
    inputs.color_attribute_       = "fog_color";
    inputs.density_attribute_     = "fog_density";
    inputs.temperature_attribute_ = "fog_heat";
    const auto  node              = graph.PrincipledVolumeNode(inputs);
    const auto& entry             = graph.Get(node);
    if (entry.type_ != "principledVolume" || entry.links_.at("density") != scale ||
        entry.links_.at("emissionStrength") != scale ||
        std::get<std::string>(entry.properties_.at("colorAttribute")) != "fog_color" ||
        std::get<std::string>(entry.properties_.at("densityAttribute")) != "fog_density" ||
        std::get<std::string>(entry.properties_.at("temperatureAttribute")) != "fog_heat") {
        throw std::runtime_error("Principled Volume changed a link or an attribute name");
    }
    const auto frozen = graph.Compile(node);
    graph.Set(scale, "value", -0.5f);
    graph.Set(tint, "green", 0.75f);
    graph.Set(node, "anisotropy", 2.f);
    const auto      edited = graph.Compile();
    const auto*     before = frozen.Standard();
    const auto*     after  = edited.Standard();
    const glm::vec3 source{0.0625f, 0.125f, 0.1875f};
    if (!before || !after || before->volume_anisotropy_ != -0.5f ||
        before->volume_scattering_ != glm::vec3{0.5f, 1.f, 1.5f} ||
        before->volume_absorption_ != glm::vec3{0.75f, 0.75f, 0.f} ||
        before->volume_emission_ != glm::vec3{0.25f, 0.5f, 0.75f} ||
        after->volume_anisotropy_ != 0.999f ||
        after->volume_scattering_ != glm::vec3{0.125f, 0.375f, 0.375f} ||
        after->volume_absorption_ != glm::vec3{0.1875f, 0.09375f, 0.f} ||
        after->volume_emission_ != source) {
        throw std::runtime_error("Principled Volume failed to freeze linked coefficient edits");
    }

    /*
     * Cancel only the source on one branch. Mixing it back into the
     * original node preserves extinction and restores a quarter of its light.
     */
    const auto opposite  = graph.VolumeCoefficientsNode(0.f, 0.f, -source);
    const auto sum       = graph.AddShader(node, opposite);
    const auto cancelled = graph.Compile(sum);
    const auto mixed     = graph.Compile(graph.MixShader(node, sum, 0.75f));
    if (!cancelled.Standard() || !mixed.Standard() ||
        cancelled.Standard()->volume_emission_ != glm::vec3{0} ||
        mixed.Standard()->volume_emission_ != 0.25f * source ||
        mixed.Standard()->volume_absorption_ != after->volume_absorption_ ||
        mixed.Standard()->volume_scattering_ != after->volume_scattering_) {
        throw std::runtime_error("Principled Volume lost signed Add or Mix weights");
    }

    /*
     * Negative density removes extinction while emission is independent.
     * Both strength controls ignore nonpositive values.
     */
    PrincipledVolumeInputs empty;
    empty.density_             = -2.f;
    empty.emission_strength_   = 0.375f;
    const auto glowing         = graph.PrincipledVolume(empty);
    empty.emission_strength_   = -1.f;
    empty.blackbody_intensity_ = -1.f;
    const auto dark            = graph.PrincipledVolume(empty);
    if (!glowing.Standard() || !dark.Standard() ||
        glowing.Standard()->volume_absorption_ != glm::vec3{0} ||
        glowing.Standard()->volume_scattering_ != glm::vec3{0} ||
        glowing.Standard()->volume_emission_ != glm::vec3{0.375f} ||
        dark.Standard()->volume_emission_ != glm::vec3{0}) {
        throw std::runtime_error("Principled Volume coupled emission to density");
    }
    empty.density_ = graph.Facing();
    CheckRejected([&] { (void)graph.PrincipledVolume(empty); });
}

/**
 * @brief Render the complete image and verify the requested path implementation.
 * @param renderer Integrator with the desired device, resolution and sample count.
 * @param scene Test geometry and lighting.
 * @param camera Normal-incidence orthographic camera.
 * @param uniform Require identical interior samples for deterministic attenuation.
 * @param coverage Expected film alpha, including additive light over a transparent background.
 * @return Mean scene-linear RGB over every path in the film.
 * @throws std::runtime_error For incorrect device selection, coverage or radiance.
 */
glm::vec3 SampleVolume(
    Renderer&     renderer,
    const Scene&  scene,
    const Camera& camera,
    bool          uniform  = true,
    float         coverage = 1.f) {
    const auto frame = renderer.Render(scene, camera);
    const auto size  = renderer.options_.size_;
    if (!frame || frame.backend_ != renderer.options_.backend_ ||
        frame.gpu_integration_ != (frame.backend_ != TraceBackend::CPU) ||
        frame.linear_pixels_.size() != std::size_t(size.width_) * size.height_) {
        throw std::runtime_error("Invalid volume frame " + frame.error_);
    }
    const auto      first = frame.linear_pixels_.front();
    const glm::vec3 color{first.r_, first.g_, first.b_};
    glm::dvec3      sum{};
    for (const auto pixel : frame.linear_pixels_) {
        const glm::vec3 value{pixel.r_, pixel.g_, pixel.b_};
        if (!(std::abs(pixel.a_ - coverage) < 1e-5f && std::isfinite(value.r) &&
              std::isfinite(value.g) && std::isfinite(value.b) &&
              (!uniform || glm::length(color - value) < 2e-5f))) {
            throw std::runtime_error("Volume boundary changed coverage or pixel uniformity");
        }
        sum += glm::dvec3{value};
    }
    return glm::vec3{sum / double(frame.linear_pixels_.size())};
}

/**
 * @brief Compute the exact camera contribution of one homogeneous source interval.
 * @param extinction Total extinction per world unit.
 * @param source Signed radiance per world unit.
 * @param length Interval length in world units.
 * @return Scene-linear emission before any foreground attenuation.
 */
glm::vec3 IntegratedSource(glm::vec3 extinction, glm::vec3 source, float length) {
    /*
     * Use double precision and expm1 to resolve the optically thin
     * channel independently of the series used by the device kernels.
     */
    glm::vec3 result{};
    for (unsigned i = 0; i < 3; ++i) {
        const double rate = extinction[i];
        const double span = rate == 0.0 ? length : -std::expm1(-rate * length) / rate;
        result[i]         = float(source[i] * span);
    }
    return result;
}

/**
 * @brief Check thermal slab integrals and the transition from emission to scattering.
 * @param renderer Integrator with an explicit CPU or GPU backend.
 * @throws std::runtime_error If a thermal coefficient or its attenuated integral changes.
 */
void CheckPrincipledVolumeTransport(Renderer& renderer) {
    /*
     * Reference values use a separate 5.1.2 unit-depth render and Stefan-Boltzmann
     * scaling. At the default 1000 K the volume keeps the negative blue
     * component that a standalone Blackbody color node would clip.
     */
    ShaderGraph            graph;
    PrincipledVolumeInputs inputs;
    inputs.density_             = 0.f;
    inputs.blackbody_intensity_ = 1.f;
    const auto      node        = graph.PrincipledVolumeNode(inputs);
    const auto      cool        = graph.Compile(node);
    const glm::vec3 coolSource{0.08306479f, 0.00070466f, -0.00162454f};

    /*
     * A black scattering tint isolates the analytic absorption integral.
     * Add a uniform source to a tinted blackbody at fractional intensity.
     */
    graph.Set(node, "density", 0.75f);
    graph.Set(node, "color", Color{0, 0, 0});
    graph.Set(node, "absorptionColor", Color{0, 0.25f, 1});
    graph.Set(node, "emissionStrength", 0.25f);
    graph.Set(node, "emissionColor", Color{0.75f, 0.25f, 0.5f});
    graph.Set(node, "blackbodyIntensity", 0.375f);
    graph.Set(node, "blackbodyTint", Color{0.25f, 0.5f, 0.75f});
    graph.Set(node, "temperature", 4000.f);
    graph.SetProperty(node, "temperatureAttribute", std::string{"absent_heat"});
    const auto      hot = graph.Compile();
    const glm::vec3 hotSource{0.80017005f, 0.86269575f, 0.81837175f};
    const glm::vec3 absorption{0.75f, 0.375f, 0.f};
    if (!cool.Standard() || !hot.Standard() ||
        !(glm::length(cool.Standard()->volume_emission_ - coolSource) < 5.e-7f) ||
        !(glm::length(hot.Standard()->volume_emission_ - hotSource) < 3.e-6f) ||
        hot.Standard()->volume_absorption_ != absorption ||
        hot.Standard()->volume_scattering_ != glm::vec3{0}) {
        throw std::runtime_error("Incorrect Principled Volume thermal coefficients");
    }
    Scene              scene;
    OrthographicCamera camera{-0.05f, 0.05f, 0.05f, -0.05f};
    scene.background_ = Color{0, 0, 0, 1};
    camera.position_.Set(0, 0, 4);
    renderer.SetSize(2, 2);
    renderer.SetSampling(1, 0);
    const auto slab = scene.CreateChild<Mesh>(std::make_shared<BoxGeometry>(1, 1, 2), cool);
    if (!(glm::length(SampleVolume(renderer, scene, camera) - 2.f * coolSource) < 2.e-6f)) {
        throw std::runtime_error("Principled Volume lost zero-density thermal emission");
    }
    slab->SetMaterial(hot);
    const auto expected = IntegratedSource(absorption, hotSource, 2.f);
    if (!(glm::length(SampleVolume(renderer, scene, camera) - expected) < 2.e-5f)) {
        throw std::runtime_error("Principled Volume failed the thermal slab integral");
    }

    /*
     * Keep the absorption tint and extinguish both sources. For g = -1/2
     * and a 4 pi on-axis sun the phase response is 2/9. The two units of
     * combined shadow and camera travel are independent of collision depth.
     */
    graph.Set(node, "temperature", -100.f);
    graph.Set(node, "blackbodyIntensity", 1.f);
    graph.Set(node, "emissionStrength", 0.f);
    graph.Set(node, "density", 0.5f);
    graph.Set(node, "color", Color{0.25f, 0.5f, 1.f});
    graph.Set(node, "anisotropy", -0.5f);
    const auto cold = graph.Compile();
    if (!cold.Standard() || cold.Standard()->volume_emission_ != glm::vec3{0}) {
        throw std::runtime_error("Negative temperature left a Principled Volume source active");
    }
    slab->SetMaterial(cold);
    const auto sun =
        scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 4.f * std::numbers::pi_v<float>);
    sun->position_.Set(0, 0, -1);
    renderer.SetSize(32, 32);
    renderer.SetSampling(32, 0);
    const glm::vec3 scatter{0.125f, 0.25f, 0.5f};
    const glm::vec3 extinction{0.5f, 0.375f, 0.5f};
    const auto      direct = (4.f / 9.f) * scatter * glm::exp(-2.f * extinction);
    const auto      mean   = SampleVolume(renderer, scene, camera, false);
    for (unsigned i = 0; i < 3; ++i) {
        if (!(std::abs(mean[i] - direct[i]) < 0.04f * direct[i])) {
            throw std::runtime_error(
                "Principled Volume direct channel " + std::to_string(i) + " expected " +
                std::to_string(direct[i]) + ", got " + std::to_string(mean[i]));
        }
    }
}

/**
 * @brief Integrate emission after one Rayleigh event in a wide homogeneous slab.
 * @param extinction Positive total extinction per channel.
 * @param scatter Scattering coefficient per world unit.
 * @param source Signed emitted radiance per world unit.
 * @param length Slab thickness along the camera ray.
 * @return Only the source seen along the final sampled direction.
 */
glm::vec3 RayleighSource(glm::vec3 extinction, glm::vec3 scatter, glm::vec3 source, float length) {
    /*
     * At collision depth z, the distance to an exit is either z/u or
     * (length-z)/u for absolute cosine u. Integrate the product of the
     * incoming attenuation and the outgoing source analytically over z.
     * Midpoints avoid the removable singularities at u = 0 and u = 1.
     */
    constexpr unsigned kSteps = 128;
    glm::vec3          result{};
    for (unsigned i = 0; i < 3; ++i) {
        const double rate  = extinction[i];
        const double depth = rate * length;
        const double tr    = std::exp(-depth);
        double       sum   = 0;
        for (unsigned step = 0; step < kSteps; ++step) {
            const double u         = (step + 0.5) / kSteps;
            const double oblique   = std::exp(-depth / u);
            const double frontTerm = u * (1.0 - tr * oblique) / (1.0 + u);
            const double backTerm  = u * (tr - oblique) / (1.0 - u);
            sum += (1.0 + u * u) * (2.0 * (1.0 - tr) - frontTerm - backTerm);
        }
        result[i] = float(0.375 * sum * source[i] * scatter[i] / (kSteps * rate * rate));
    }
    return result;
}

/**
 * @brief Verify signed emission, overlapping shells and direct light at zero bounces.
 * @param renderer Trace backend shared with the other volume probes.
 * @throws std::runtime_error For biased source energy or an incorrect active interval.
 */
void CheckEmissionTransport(Renderer& renderer) {
    Scene              scene;
    ShaderGraph        graph;
    OrthographicCamera camera{-0.05f, 0.05f, 0.05f, -0.05f};
    camera.position_.Set(0, 0, 4);
    renderer.SetSize(2, 2);
    renderer.SetSampling(1, 0);

    /*
     * A transparent field must preserve additive light with zero film
     * coverage. The green coefficient also checks signed radiance.
     */
    const glm::vec3 source{0.375f, -0.25f, 0.5f};
    const auto      vacuum = graph.VolumeCoefficients(0.f, 0.f, source);
    const auto      box    = std::make_shared<BoxGeometry>(1, 1, 2);
    const auto      slab   = scene.CreateChild<Mesh>(box, vacuum);
    scene.background_      = Color{0, 0, 0, 0};
    const auto clear       = SampleVolume(renderer, scene, camera, true, 0.f);
    if (!(glm::length(clear - 2.f * source) < 2.e-5f)) {
        throw std::runtime_error("Vacuum emission changed the additive film energy");
    }

    /*
     * The front face is three units from the eye. The exit lies beyond
     * the far plane, leaving exactly three quarters of an emitting unit.
     * A bright surface behind the clip must never replace the background.
     */
    OrthographicCamera clipped{-0.05f, 0.05f, 0.05f, -0.05f, 0.1f, 3.75f};
    clipped.position_.Set(0, 0, 4);
    const auto checkClip = [&] {
        const auto color = SampleVolume(renderer, scene, clipped, true, 0.f);
        if (!(glm::length(color - 0.75f * source) < 2.e-5f)) {
            throw std::runtime_error("Volume emission escaped the camera clipping interval");
        }
    };
    checkClip();
    const auto panel = scene.CreateChild<Mesh>(
        std::make_shared<PlaneGeometry>(2, 2), ShaderGraph{}.Emission(1.f, 8.f));
    checkClip();
    const auto visible = SampleVolume(renderer, scene, camera);
    if (!(glm::length(visible - source - glm::vec3{8.f}) < 2.e-5f)) {
        throw std::runtime_error("The unclipped camera missed the emissive surface");
    }

    /*
     * Replace the surface with one front-facing boundary and remove
     * the box. A missing exit cannot define a finite source interval.
     */
    slab->visible_ = false;
    panel->SetMaterial(vacuum);
    if (SampleVolume(renderer, scene, camera, true, 0.f) != glm::vec3{0}) {
        throw std::runtime_error("An open volume emitted all the way to the far plane");
    }
    panel->visible_ = false;
    slab->visible_  = true;

    /*
     * Probe the vacuum limit, a small but measurable optical depth
     * and ordinary absorption in the same ray. Move the eye into the
     * slab so the first outward crossing has no matching front face.
     */
    const glm::vec3 absorption{0.f, 2.e-4f, 0.75f};
    const glm::vec3 background{0.125f, 0.03125f, 0.375f};
    scene.background_ = Color{background.r, background.g, background.b};
    slab->SetMaterial(graph.VolumeCoefficients(absorption, 0.f, source));
    const auto check = [&](const Camera& eye, float length) {
        const auto actual   = SampleVolume(renderer, scene, eye);
        const auto expected = IntegratedSource(absorption, source, length) +
                              background * glm::exp(-length * absorption);
        if (!(glm::length(actual - expected) < 2.e-5f)) {
            throw std::runtime_error("Incorrect emitted energy over " + std::to_string(length));
        }
    };
    check(clipped, 0.75f);
    check(camera, 2.f);
    camera.position_.Set(0, 0, 0.25f);
    check(camera, 1.25f);

    /*
     * Two offset shells form three unit intervals in A, A+B, B order.
     * Their sources cancel in the overlap. The final negative source
     * still sees one unit of absorption in the middle interval.
     */
    camera.position_.Set(0, 0, 4);
    scene.background_ = Color{0, 0, 0, 1};
    slab->SetMaterial(vacuum);
    slab->position_.Set(0, 0, 0.5f);
    const glm::vec3 density{0.25f, 0.5f, 0.75f};
    const auto      second =
        scene.CreateChild<Mesh>(box, graph.VolumeCoefficients(density, 0.f, -source));
    second->position_.Set(0, 0, -0.5f);
    const auto overlap = source + glm::exp(-density) * IntegratedSource(density, -source, 1.f);
    if (!(glm::length(SampleVolume(renderer, scene, camera) - overlap) < 2.e-5f)) {
        throw std::runtime_error("Overlapping sources lost their sign or exit order");
    }

    /*
     * The on-axis Rayleigh response under a 4 pi sun is 3/2. Every
     * collision has two units of combined camera and shadow travel.
     * Widen the slab so the shortest trip to a side wall has transmittance
     * below 1.2e-7. The final direction still integrates volume emission
     * but cannot scatter again or collect another light sample.
     */
    second->visible_ = false;
    slab->position_.Set(0, 0, 0);
    slab->scale_.Set(128, 128, 1);
    const glm::vec3 scatter{0.125f, 0.25f, 0.375f};
    slab->SetMaterial(graph.VolumeCoefficients(scatter, scatter, source, ScatterPhase::Rayleigh()));
    const auto sun =
        scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 4.f * std::numbers::pi_v<float>);
    sun->position_.Set(0, 0, -1);
    renderer.SetSize(32, 32);
    renderer.SetSampling(32, 0);
    const auto mean       = SampleVolume(renderer, scene, camera, false);
    const auto extinction = 2.f * scatter;
    const auto direct     = 3.f * scatter * glm::exp(-2.f * extinction);
    const auto terminal   = RayleighSource(extinction, scatter, source, 2.f);
    const auto expected   = direct + IntegratedSource(extinction, source, 2.f) + terminal;
    for (unsigned i = 0; i < 3; ++i) {
        const auto tolerance = 0.04f * (direct[i] + std::abs(terminal[i])) + 2.e-5f;
        if (!(std::abs(mean[i] - expected[i]) <= tolerance)) {
            throw std::runtime_error(
                "Scattering source channel " + std::to_string(i) + " expected " +
                std::to_string(expected[i]) + ", got " + std::to_string(mean[i]));
        }
    }

    /*
     * Place an optically thick source behind the camera. Only a sampled
     * diffuse direction can reach it. Its radiance approaches source in
     * every direction except a grazing band of cosine mass below 0.0002.
     */
    sun->visible_ = false;
    slab->position_.Set(0, 0, 6);
    slab->scale_.Set(1024, 1024, 1);
    slab->SetMaterial(graph.VolumeCoefficients(9.f, 0.f, 9.f * source));
    ShaderGraph matte;
    scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(2, 2), matte.Diffuse(1.f));
    const auto reflected = SampleVolume(renderer, scene, camera, false);
    if (!(glm::length(reflected - source) < 0.002f)) {
        throw std::runtime_error("Final diffuse direction missed a volume behind the camera");
    }

    /*
     * An unlit white blocker is visible only on the final segment.
     * It must stop the integral without contributing its own surface color.
     */
    MeshBasicMaterial blocker;
    blocker.color_ = Color{1, 1, 1};
    scene.CreateChild<Mesh>(std::make_shared<BoxGeometry>(1024, 1024, 0.1f), blocker)
        ->position_.Set(0, 0, 4.5f);
    if (SampleVolume(renderer, scene, camera) != glm::vec3{0}) {
        throw std::runtime_error("Terminal volume ray shaded its surface endpoint");
    }
}

/**
 * @brief Compare one-event transport against a directional slab and repeated scattering
 * against the conserved energy of a uniform incident field.
 * @param renderer Explicit host or device integrator.
 * @throws std::runtime_error If the spectral weights, phase sign or path budget are incorrect.
 */
void CheckScatterTransport(Renderer& renderer) {
    Scene              scene;
    OrthographicCamera camera{-0.05f, 0.05f, 0.05f, -0.05f};
    camera.position_.Set(0, 0, 4);
    ShaderGraph graph;
    const auto  scatter = graph.VolumeScatterNode(Color{0.25f, 0.5f, 1.f}, 0.5f, 0.5f);
    const auto  absorb  = graph.VolumeAbsorptionNode(Color{1.f, 0.5f, 0.f}, 0.25f);
    graph.SetVolume(graph.AddShader(scatter, absorb));
    const auto slab =
        scene.CreateChild<Mesh>(std::make_shared<BoxGeometry>(1, 1, 2), graph.Compile());
    const auto sun =
        scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 4.f * std::numbers::pi_v<float>);
    sun->position_.Set(0, 0, -1);
    const glm::vec3 scattering{0.125f, 0.25f, 0.5f};
    const glm::vec3 extinction{0.125f, 0.375f, 0.75f};
    /*
     * With the lamp off only paths escaping without a collision see the
     * white camera field. Their RGB mixture weights recover the attenuation
     * in expectation, including at a continuation limit of zero.
     */
    renderer.SetSize(32, 32);
    renderer.SetSampling(32, 0);
    sun->visible_          = false;
    scene.background_      = Color{1, 1, 1, 1};
    const auto transmitted = SampleVolume(renderer, scene, camera, false);
    const auto survival    = glm::exp(-2.f * extinction);
    for (unsigned i = 0; i < 3; ++i) {
        if (!(std::abs(transmitted[i] - survival[i]) < 0.03f * survival[i])) {
            throw std::runtime_error("Zero-bounce scattering lost the mean transmission");
        }
    }

    /*
     * Incident and camera segments together traverse exactly L units for
     * every possible collision. The integral reduces to sigma_s L exp(-sigma_t L)
     * times the on-axis phase, with 4 pi canceled by the light intensity.
     * Average 32768 paths per case to measure the RGB distance mixture.
     */
    sun->visible_     = true;
    scene.background_ = Color{0, 0, 0, 1};
    const auto single = [&](float g, float length) {
        graph.Set(scatter, "anisotropy", g);
        slab->SetMaterial(graph.Compile());
        const auto mean     = SampleVolume(renderer, scene, camera, false);
        const auto phase    = (1.f + g) / ((1.f - g) * (1.f - g));
        const auto expected = phase * scattering * length * glm::exp(-length * extinction);
        for (unsigned i = 0; i < 3; ++i) {
            if (!(std::abs(mean[i] - expected[i]) <= 0.04f * expected[i])) {
                throw std::runtime_error(
                    "Single scattering g=" + std::to_string(g) + " channel " + std::to_string(i) +
                    " expected " + std::to_string(expected[i]) + ", got " +
                    std::to_string(mean[i]));
            }
        }
    };
    single(0.5f, 2.f);

    /*
     * A rejected alpha plane splits both transport and visibility segments.
     * Keep its opacity positive so scene capture retains the masked triangles.
     * Its disappearance restores the original slab for the inside camera.
     */
    MeshBasicMaterial cutout;
    cutout.color_.a_          = 0.25f;
    cutout.unlit_.alpha_mode_ = MeshBasicOptions::AlphaMode::MASK;
    const auto panel = scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(2, 2), cutout);
    single(-0.5f, 2.f);
    panel->visible_ = false;
    camera.position_.Set(0, 0, 0);
    single(0.f, 1.f);

    /*
     * Place the opaque panel beyond the exit so only the light connection
     * can be obstructed before contributing any radiance to the camera.
     */
    camera.position_.Set(0, 0, 4);
    MeshBasicMaterial blocker;
    blocker.color_ = Color{0, 0, 0};
    panel->SetMaterial(blocker);
    panel->position_.Set(0, 0, -1.5f);
    panel->visible_ = true;
    renderer.SetSampling(2, 0);
    if (SampleVolume(renderer, scene, camera) != glm::vec3{0}) {
        throw std::runtime_error("A blocked volume light reached the camera");
    }

    /*
     * In a lossless medium every scattered path eventually reaches the white
     * environment. The black camera field excludes the unscattered fraction.
     * Each further flight escapes with probability at least exp(-sqrt(6)/2),
     * so the energy omitted after sixteen bounces is below 0.003.
     */
    panel->visible_ = false;
    sun->visible_   = false;
    constexpr std::array<float, 3> kWhite{1.f, 1.f, 1.f};
    scene.environment_ = Environment::FromEquirectangular({1, 1}, kWhite);
    slab->SetMaterial(graph.VolumeScatter(Color{1, 1, 1}, 0.5f));
    renderer.SetSampling(32, 0);
    const auto once = SampleVolume(renderer, scene, camera, false);
    renderer.SetSampling(32, 1);
    const auto twice = SampleVolume(renderer, scene, camera, false);
    renderer.SetSampling(32, 16);
    const auto multiple = SampleVolume(renderer, scene, camera, false);
    const auto expected = 1.f - std::exp(-1.f);
    /*
     * Opposite light samples at one point span at most the box diagonal.
     * Convexity bounds mean survival from below at half that distance.
     * A missing terminal light sample or an extra MIS factor violates it.
     */
    const auto lower = expected * std::exp(-0.25f * std::sqrt(6.f));
    for (unsigned i = 0; i < 3; ++i) {
        if (!(once[i] > lower - 0.02f && twice[i] > once[i] + 0.03f &&
              multiple[i] > twice[i] + 0.01f && std::abs(multiple[i] - expected) < 0.02f)) {
            throw std::runtime_error(
                "Incorrect volume energy at zero, one and sixteen bounces " +
                std::to_string(once[i]) + ", " + std::to_string(twice[i]) + ", " +
                std::to_string(multiple[i]));
        }
    }
}

/**
 * @brief Check that unpaired exits cannot select unrelated materials.
 * @param renderer Explicit CPU or GPU path integrator.
 * @throws std::runtime_error For nonfinite radiance or a change after inserting an off-axis draw.
 */
void CheckPartialOverlap(Renderer& renderer) {
    ShaderGraph        graph;
    const Color        white{1, 1, 1};
    const auto         fog = graph.VolumeScatter(white, 0.35f, ScatterPhase::Rayleigh());
    const auto         box = std::make_shared<BoxGeometry>(4, 4, 4);
    OrthographicCamera camera{-0.05f, 0.05f, 0.05f, -0.05f};
    camera.position_.Set(0, 0, 4);
    renderer.SetSize(16, 16);
    renderer.SetSampling(32, 0);

    /*
     * The eye starts in the third box and enters the first two before
     * leaving it. That unmatched exit must never make an arbitrary draw
     * the phase source. A fourth, distant mesh perturbs only the indices.
     */
    const auto sample = [&](bool extra) {
        Scene scene;
        scene.background_ = Color{0, 0, 0, 1};
        scene.CreateChild<Mesh>(box, fog)->position_.Set(0, 0, 0.5f);
        scene.CreateChild<Mesh>(box, fog);
        if (extra) {
            scene.CreateChild<Mesh>(box, ShaderGraph{}.Diffuse(white))->position_.Set(20, 0, 0);
        }
        scene.CreateChild<Mesh>(box, fog)->position_.Set(0, 0, 3.25f);
        scene.CreateChild<DirectionalLight>(white, 4.f)->position_.Set(0, 0, 1);
        return SampleVolume(renderer, scene, camera, false);
    };
    const auto baseline = sample(false);
    if (!(baseline.x > 0.f && glm::length(sample(true) - baseline) < 1.e-5f)) {
        throw std::runtime_error("Unpaired volume exit selected an unrelated phase");
    }
}

/**
 * @brief Exercise every phase across graph edits, angular probes and repeated collisions.
 * @param renderer Integrator retaining the device and compiled pipeline of preceding checks.
 * @throws std::runtime_error If inactive sockets leak into the graph or transport is biased.
 */
void CheckPhaseTransport(Renderer& renderer) {
    ShaderGraph     graph;
    constexpr Color kWhite{1, 1, 1};
    /*
     * Hide a spatial input under Rayleigh, then reactivate it. Compilation
     * must see the original wire and reject it as a varying coefficient.
     * Keep rendering all three valid snapshots after deleting the edited node.
     */
    const auto node =
        graph.VolumeScatterNode(kWhite, 1.f, ScatterPhase::Draine(0.35f, graph.Facing()));
    graph.Set(node, "phase", std::string{"RAYLEIGH"});
    const auto rayleigh = graph.Compile(node);
    graph.Set(node, "phase", std::string{"DRAINE"});
    CheckRejected([&] { (void)graph.Compile(); });
    graph.Disconnect(node, "alpha");
    graph.Set(node, "alpha", 2.f);
    const auto draine = graph.Compile();
    graph.Set(node, "phase", std::string{"RAYLEIGH"});
    graph.Set(node, "anisotropy", -0.35f);
    graph.Set(node, "phase", std::string{"HENYEY_GREENSTEIN"});
    const auto restored = graph.Compile();
    graph.Remove(node);

    /*
     * Choose q = 10 and exponent 1/2 so the oblique sun probes the
     * removable singularity of Fournier-Forand exactly at d = 1.
     */
    const auto liquid = graph.VolumeScatter(
        kWhite,
        1.f,
        ScatterPhase::FournierForand(1.f + std::sqrt(4.f / 30.f), (std::sqrt(5.f) - 1.f) / 8.f));
    const auto mist = graph.VolumeScatter(kWhite, 1.f, ScatterPhase::Mie(20.f));
    const auto red =
        graph.VolumeScatterNode(Color{1, 0, 0}, 2.f, ScatterPhase::HenyeyGreenstein(0.35f));
    const auto green =
        graph.VolumeScatterNode(Color{0, 1, 0}, 2.f, ScatterPhase::HenyeyGreenstein(-0.35f));
    const auto blue     = graph.VolumeScatterNode(Color{0, 0, 1}, 1.f, ScatterPhase::Rayleigh());
    const auto pair     = graph.MixShader(red, green, 0.5f);
    const auto sparse   = graph.Compile(pair);
    const auto combined = graph.Compile(graph.AddShader(pair, blue));

    Scene scene;
    scene.background_ = Color{0, 0, 0, 1};
    OrthographicCamera camera{-0.05f, 0.05f, 0.05f, -0.05f};
    camera.position_.Set(0, 0, 4);
    const auto slab = scene.CreateChild<Mesh>(std::make_shared<BoxGeometry>(4, 4, 1), rayleigh);
    const auto sun  = scene.CreateChild<DirectionalLight>(kWhite, 4.f * std::numbers::pi_v<float>);
    sun->position_.Set(3, 0, -4);
    renderer.SetSize(32, 32);
    renderer.SetSampling(32, 0);
    /*
     * A collision at depth z sees a shadow length (L-z)/0.8. Integrate
     * exp(-sigma*(z+(L-z)/0.8)) for every active channel. The light
     * cancels the 1/(4 pi) normalization of every phase.
     */
    const auto direct = [&](const MeshMaterial& material,
                            glm::vec3           response,
                            const char*         name,
                            float               length        = 1.f,
                            float               sigma         = 1.f,
                            float               exteriorDepth = 0.f) {
        slab->SetMaterial(material);
        const auto actual   = SampleVolume(renderer, scene, camera, false);
        const auto depth    = sigma * length;
        const auto integral = 4.f * (std::exp(-depth) - std::exp(-1.25f * depth)) / sigma;
        const auto expected = response * (integral * std::exp(-exteriorDepth));
        for (unsigned i = 0; i < 3; ++i) {
            if (!(std::abs(actual[i] - expected[i]) <= 0.05f * expected[i])) {
                throw std::runtime_error(
                    std::string{name} + " oblique radiance channel " + std::to_string(i) +
                    " expected " + std::to_string(expected[i]) + ", got " +
                    std::to_string(actual[i]));
            }
        }
    };
    /*
     * Independent double-precision evaluations of 4 pi times the angular
     * laws at cosine 0.8. The 20 micrometer fitted mixture uses a Draine
     * weight of 0.498159484 and the complementary forward HG weight.
     */
    constexpr float kForward = 2.08f, kBackward = 0.402081893f;
    constexpr float kRayleigh = 1.23f, kDraine = 2.59147541f;
    direct(restored, glm::vec3{kBackward}, "Restored HG");
    direct(rayleigh, glm::vec3{kRayleigh}, "Rayleigh");
    direct(draine, glm::vec3{kDraine}, "Draine");
    direct(liquid, glm::vec3{1.68025821f}, "Fournier-Forand");
    direct(mist, glm::vec3{1.43379460f}, "Mie");
    /**
     * @brief Equally weighted forward and backward phase responses at the probe angle.
     * @details The Cycles angular estimator uses scalar mean RGB weights. The sparse
     * blue channel receives no energy while red and green see the same mixture.
     */
    constexpr float kPair = (kForward + kBackward) / 2.f;
    direct(sparse, {kPair, kPair, 0.f}, "Two phases");
    direct(combined, glm::vec3{(2.f * kPair + kRayleigh) / 3.f}, "Three phases");

    /*
     * Recover the correct phase from the first unmatched outward crossing.
     * An enclosing absorber then increases extinction without changing
     * the selected phase. Its exterior half-unit gaps contribute twice,
     * with the exit gap extended by the oblique shadow direction.
     */
    camera.position_.Set(0, 0, 0);
    direct(rayleigh, glm::vec3{kRayleigh}, "Interior Rayleigh", 0.5f);
    camera.position_.Set(0, 0, 4);
    const auto shell = scene.CreateChild<Mesh>(
        std::make_shared<BoxGeometry>(6, 6, 2), graph.VolumeAbsorption(Color{0, 0, 0}, 0.25f));
    direct(draine, glm::vec3{kDraine}, "Enclosed Draine", 1.f, 1.25f, 0.25f * (0.5f + 0.5f / 0.8f));
    shell->visible_ = false;

    /*
     * Shrink to a half-unit cube. Each subsequent flight has at least
     * exp(-sqrt(3)/2) probability of escape. After sixteen bounces the
     * remaining energy is below 0.0001 for a lossless unit coefficient.
     */
    slab->scale_.Set(0.125f, 0.125f, 0.5f);
    sun->visible_ = false;
    constexpr std::array<float, 3> kField{1.f, 1.f, 1.f};
    scene.environment_ = Environment::FromEquirectangular({1, 1}, kField);
    renderer.SetSampling(16, 16);
    const auto conserve = [&](const MeshMaterial& material, const char* name) {
        slab->SetMaterial(material);
        const auto  actual   = SampleVolume(renderer, scene, camera, false);
        const float expected = 1.f - std::exp(-0.5f);
        for (unsigned i = 0; i < 3; ++i) {
            if (!(std::abs(actual[i] - expected) < 0.025f)) {
                throw std::runtime_error(
                    std::string{name} + " scattered energy " + std::to_string(actual[i]));
            }
        }
    };
    conserve(rayleigh, "Rayleigh");
    conserve(draine, "Draine");
    conserve(liquid, "Fournier-Forand");
    conserve(mist, "Mie");
    const auto warm =
        graph.VolumeScatterNode(Color{0.7f, 0.3f, 0.5f}, 1.f, ScatterPhase::Draine(0.35f, 2.f));
    const auto cool = graph.VolumeScatterNode(
        Color{0.3f, 0.7f, 0.5f}, 1.f, ScatterPhase::HenyeyGreenstein(-0.35f));
    conserve(graph.Compile(graph.AddShader(warm, cool)), "Weighted phases");
}

}

/**
 * @brief Capture signed volume emission and ordinary Blackbody at matching temperatures.
 * @param folder Destination for the calibration and independent test samples.
 * @throws std::exception If graph compilation or writing the capture fails.
 */
void WriteVolumeSpectrum(const std::filesystem::path& folder) {
    /*
     * The final row probes interval boundaries and temperatures outside the
     * fit range. Keep it independent of the 32 midpoints in each band.
     */
    constexpr std::array<float, 8>  kBounds{800, 965, 1167, 1449, 1902, 3315, 6365, 12000};
    constexpr std::array<float, 32> kProbes{500,  799,  800,  860,  900,  964,   965,   980,
                                            1000, 1100, 1166, 1167, 1400, 1448,  1449,  1500,
                                            1750, 1901, 1902, 2000, 2250, 2750,  3314,  3315,
                                            4000, 6364, 6365, 6500, 9700, 11999, 12000, 20000};

    /*
     * Reuse one unit-strength, zero-extinction terminal. The output and
     * the ordinary Blackbody measurement share the same kelvin grid.
     */
    ShaderGraph            graph;
    PrincipledVolumeInputs inputs;
    inputs.density_             = 0.f;
    inputs.blackbody_intensity_ = 1.f;
    inputs.temperature_attribute_.clear();
    const auto node = graph.PrincipledVolumeNode(inputs);
    graph.SetVolume(node);

    /*
     * Each row stores one band or the independent probes. Recompile after
     * each edit to test invalidation of the material's thermal response.
     */
    nlohmann::json capture;
    for (std::size_t row = 0; row < kBounds.size(); ++row) {
        for (std::size_t column = 0; column < kProbes.size(); ++column) {
            const float t =
                row + 1 == kBounds.size()
                    ? kProbes[column]
                    : std::lerp(
                          kBounds[row],
                          kBounds[row + 1],
                          (static_cast<float>(column) + 0.5f) / static_cast<float>(kProbes.size()));
            graph.Set(node, "temperature", t);
            const auto material = graph.Compile();
            if (!material.Standard() || !material.Standard()->volume_only_) {
                throw std::runtime_error("Missing thermal volume terminal");
            }

            /*
             * Keep the signed, intensity-scaled volume and the clipped
             * standalone spectrum separate until the reference comparison.
             */
            const auto volume = material.Standard()->volume_emission_;
            const auto color  = Detail::BlackbodyColor(t, false);
            capture["temperatures"][row].push_back(t);
            capture["emission"][row].push_back({volume.x, volume.y, volume.z});
            capture["blackbody"][row].push_back({color.x, color.y, color.z});
        }
    }

    /*
     * Publish the completed grid and surface write or close failures.
     */
    std::filesystem::create_directories(folder);
    std::ofstream output;
    output.exceptions(std::ios::failbit | std::ios::badbit);
    output.open(folder / "native.json");
    output << capture;
    output.close();
}

/**
 * @brief Verify immutable medium edits, invisible boundaries, shadow rays and optical tint.
 * @param backend Explicit host or device integrator without a fallback.
 * @throws std::runtime_error If a graph, ray interval or device invariant fails.
 */
void CheckVolumeTransport(TraceBackend backend) {
    CheckVolumes();
    CheckScatterGraph();
    CheckCoefficientGraph();
    CheckPrincipledVolumeGraph();
    CheckPhaseReuse();
    Renderer renderer;
    renderer.options_.backend_ = backend;
    renderer.SetSize(2, 2);
    renderer.SetSampling(1, 0);
    Scene scene;
    scene.background_ = Color{1, 1, 1, 1};
    OrthographicCamera camera{-0.05f, 0.05f, 0.05f, -0.05f};
    camera.position_.Set(0, 0, 4);
    ShaderGraph     graph;
    const auto      medium = graph.VolumeAbsorption(Color{0.25f, 0.5f, 1.f}, 2.f);
    const glm::vec3 sigma{1.5f, 1.f, 0.f};
    const auto      box   = scene.CreateChild<Mesh>(std::make_shared<BoxGeometry>(1, 1, 2), medium);
    const auto      check = [&](float distance) {
        const auto result = SampleVolume(renderer, scene, camera);
        if (!(glm::length(result - glm::exp(-sigma * distance)) < 2e-5f)) {
            throw std::runtime_error("Incorrect volume path length " + std::to_string(distance));
        }
    };
    check(2.f);
    box->scale_.Set(1, 1, 0.5f);
    check(1.f);
    /*
     * The same exit face now lies ahead of the camera with no entry.
     * No surface bounce or environment illumination is available.
     */
    camera.position_.Set(0, 0, 0);
    check(0.5f);
    camera.position_.Set(0, 0, 4);
    const auto nested = scene.CreateChild<Mesh>(std::make_shared<BoxGeometry>(2, 2, 2), medium);
    check(3.f);
    nested->visible_ = false;
    box->visible_    = false;
    check(0.f);
    /*
     * The slab is completely outside the camera frustum. A directional
     * visibility ray crosses one unit along X at a 45 degree angle.
     */
    ShaderGraph matte;
    scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(2, 2), matte.Diffuse(Color{1, 1, 1}));
    const auto sun = scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 2.f);
    sun->position_.Set(1, 0, 1);
    const auto clear = SampleVolume(renderer, scene, camera);
    box->position_.Set(1, 0, 1);
    box->scale_.Set(1, 1, 1);
    box->visible_     = true;
    const auto shadow = SampleVolume(renderer, scene, camera);
    if (!(clear.x > 0.1f &&
          glm::length(shadow - clear * glm::exp(-sigma * std::sqrt(2.f))) < 2e-5f)) {
        throw std::runtime_error("Volume shadow lost wavelength-dependent transmittance");
    }
    box->SetMaterial(graph.VolumeScatter(Color{0.75f, 0.5f, 0.f}, 2.f));
    if (!(glm::length(SampleVolume(renderer, scene, camera) - shadow) < 2.e-5f)) {
        throw std::runtime_error("Scatter and absorption shadows disagree at equal extinction");
    }
    box->SetMaterial(graph.VolumeCoefficients(sigma, 0.f, glm::vec3{0.5f, 0.75f, 1.f}));
    /*
     * Subtract the source visible to the diffuse continuation. Matched
     * samples isolate the deterministic shadow term from that random path.
     */
    const auto lit  = SampleVolume(renderer, scene, camera, false);
    sun->visible_   = false;
    const auto dark = SampleVolume(renderer, scene, camera, false);
    if (!(glm::length(lit - dark - shadow) < 2.e-5f)) {
        throw std::runtime_error("A shadow ray collected volume emission");
    }
    CheckPrincipledVolumeTransport(renderer);
    CheckEmissionTransport(renderer);
    CheckScatterTransport(renderer);
    CheckPhaseTransport(renderer);
    CheckPartialOverlap(renderer);
}

}
