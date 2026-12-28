/**
 * @file color-tests.cc
 * @brief Check dynamic color corrections, curve evaluation and material edits.
 */

#include "adjustment-tests.h"
#include "../../components/nerion-render/shader/shader-graph.h"
#include "../../components/nerion-render/svm/closure-set.h"
#include "../../components/nerion-render/svm/nodes/curve-table.h"
#include "../../components/nerion-render/svm/program-key.h"

#include <glm/common.hpp>
#include <glm/exponential.hpp>
#include <glm/vector_relational.hpp>

#include <array>
#include <stdexcept>

namespace XOS::Nerion::Test {
namespace {

/**
 * @brief Require a live emission program and extract the specialization key.
 * @param material Published emissive graph.
 * @return Key containing the program layout and no device-specific state.
 * @throws std::runtime_error When the dynamic expression was lost.
 */
[[nodiscard]] Detail::ProgramKey EmissionKey(const MeshMaterial& material) {
    const auto* surface = material.Standard();
    if (!surface || !surface->view_response_ ||
        !surface->view_response_->programs_[Detail::ViewResponse::EMISSION]) {
        throw std::runtime_error("Missing dynamic color adjustment program");
    }
    return {.response_ = surface->view_response_};
}

/**
 * @brief Sample the program before display conversion or radiance clipping.
 * @param material Immutable snapshot to evaluate.
 * @param uv Coordinates including values outside the unit square.
 * @param expected Analytic scene-linear RGB result.
 * @param failure Diagnostic identifying the operation under test.
 * @param camera Select a primary or diffuse ray.
 * @throws std::runtime_error When any component is nonfinite or outside tolerance.
 */
void ExpectColor(
    const MeshMaterial& material,
    glm::vec2           uv,
    glm::vec3           expected,
    const char*         failure,
    bool                camera = true) {
    Detail::ShadingPoint point;
    point.uv_ = uv;
    Detail::LightPathState path;
    path.flags_       = camera ? Detail::LightPathState::kCamera : Detail::LightPathState::kDiffuse;
    const auto result = EmissionKey(material).response_->Evaluate(
        Detail::ViewResponse::EMISSION, {0, 0, 1}, {0, 0, 1}, true, 1.f, path, {}, point);
    if (!glm::all(glm::lessThanEqual(glm::abs(result - expected), glm::vec3{4.e-6f}))) {
        throw std::runtime_error(failure);
    }
}

/**
 * @brief Require a single dynamic curve texture and a single unweighted emitter.
 * @param material Traced material or its forward snapshot.
 * @return Retained texture bindings and emitting leaf.
 * @throws std::runtime_error If a channel was baked or redundantly bound.
 */
const Detail::ClosureSet& CurveBindings(const MeshMaterial& material) {
    const auto* surface = material.Standard();
    if (!surface || !surface->closures_ || surface->closures_->leaves_.size() != 1 ||
        surface->closures_->masks_.size() != 1 || !surface->closures_->masks_.front()) {
        throw std::runtime_error("Expected one shared texture for the curve");
    }
    return *surface->closures_;
}

/**
 * @brief Read a dynamic hit using the material's immutable, compacted image views.
 * @param material Dynamic scalar-to-emission mapping.
 * @param x Input on the original axis.
 * @param expected Analytic or reference-grid value.
 * @throws std::runtime_error On a stale, clipped or unfiltered value.
 */
void ExpectCurveSample(const MeshMaterial& material, float x, float expected) {
    const auto&          set = CurveBindings(material);
    Detail::ShadingPoint point;
    point.uv_            = {x - 0.125f, 0.f};
    point.path_sampling_ = true;
    const auto rgb       = EmissionKey(set.leaves_[0].material_)
                         .response_->Evaluate(
                             Detail::ViewResponse::EMISSION,
                             {0, 0, 1},
                             {0, 0, 1},
                             true,
                             1.f,
                             {},
                             {},
                             point,
                             {},
                             set.masks_);
    if (!glm::all(glm::lessThanEqual(glm::abs(rgb - expected), glm::vec3{2.e-5f}))) {
        throw std::runtime_error("Curve missed a sample, tail or immutable snapshot");
    }
}

/**
 * @brief Check extrema, mixed handles, horizontal tails and atomic curve edits.
 * @throws std::runtime_error For altered Blender samples, stale storage or invalid edits.
 */
void CheckCurveHandles() {
    ShaderGraph          graph;
    const auto           u = graph.SplitXyz(graph.Uv())[0];
    const auto           x = graph.Sum(u, graph.Multiply(graph.LightPath(), 0.125f));
    constexpr std::array knots{
        glm::vec2{   0.f,  0.125f},
        glm::vec2{ 0.25f,  0.875f},
        glm::vec2{0.625f, 0.3125f},
        glm::vec2{   1.f,  0.625f}
    };
    const auto curve    = graph.FloatCurve(x, knots, 1.f, CurveHandle::AUTO);
    const auto original = graph.Emission(curve);

    /*
     * Interior positions are exact grid points. Reference values were
     * evaluated independently with Blender 5.1.2 CurveMapping.evaluate.
     */
    ExpectCurveSample(original, 0.125f, 0.80452186f);
    ExpectCurveSample(original, 0.375f, 0.7764926f);
    ExpectCurveSample(original, 0.8125f, 0.36301082f);
    constexpr std::array clamped{
        CurveHandle::AUTO_CLAMPED,
        CurveHandle::AUTO_CLAMPED,
        CurveHandle::AUTO_CLAMPED,
        CurveHandle::AUTO_CLAMPED};
    graph.SetCurve(curve, 0, knots, clamped);
    const auto peak = graph.Compile();
    ExpectCurveSample(peak, 0.125f, 0.74998719f);
    ExpectCurveSample(peak, 0.375f, 0.7606104f);
    ExpectCurveSample(peak, 0.8125f, 0.40456533f);

    /*
     * Keep a single clamped handle at the peak. Removing the tangent
     * from the trough changes both adjacent segments and the last tail.
     */
    graph.SetCurveHandle(curve, 0, 0, CurveHandle::AUTO);
    graph.SetCurveHandle(curve, 0, 2, CurveHandle::VECTOR);
    graph.SetCurveHandle(curve, 0, 3, CurveHandle::AUTO);
    const auto mixed = graph.Compile();
    ExpectCurveSample(mixed, 0.375f, 0.83359396f);
    ExpectCurveSample(mixed, 0.8125f, 0.46875012f);
    graph.SetCurveExtension(curve, CurveExtension::HORIZONTAL);
    const auto flat = graph.Compile();
    ExpectCurveSample(flat, -3.f, 0.125f);
    ExpectCurveSample(flat, 2.f, 0.625f);
    if (!flat.ForwardGraph()) {
        throw std::runtime_error("Missing forward curve table");
    }
    ExpectCurveSample(*flat.ForwardGraph(), -0.75f, 0.125f);
    ExpectCurveSample(*flat.ForwardGraph(), 5.f, 0.625f);
    ExpectCurveSample(original, 0.375f, 0.7764926f);

    /*
     * Rejected edits leave the old parameters, mapping and revision intact.
     */
    const auto revision = graph.Get(curve.first).revision_;
    const auto snapshot = graph.Get(curve.first).curves_;
    graph.SetCurvePoint(curve, 0, 1, knots[1]);
    graph.SetCurveHandle(curve, 0, 1, CurveHandle::AUTO_CLAMPED);
    graph.SetCurveExtension(curve, CurveExtension::HORIZONTAL);
    try {
        graph.SetCurvePoint(curve, 0, 1, knots[2]);
        throw std::runtime_error("Curve accepted two points at the same input");
    } catch (const std::invalid_argument&) {
    }
    try {
        graph.SetCurveHandle(curve, 0, 1, static_cast<CurveHandle>(255));
        throw std::runtime_error("Curve accepted an unknown handle");
    } catch (const std::invalid_argument&) {
    }
    try {
        graph.SetCurve(curve, 0, knots, std::span{clamped}.first(3));
        throw std::runtime_error("Curve accepted an incomplete handle list");
    } catch (const std::invalid_argument&) {
    }
    try {
        graph.SetCurveHandle(curve, 0, knots.size(), CurveHandle::VECTOR);
        throw std::runtime_error("Curve accepted a missing knot");
    } catch (const std::out_of_range&) {
    }
    try {
        graph.SetCurveExtension(curve, static_cast<CurveExtension>(255));
        throw std::runtime_error("Curve accepted an unknown extension");
    } catch (const std::invalid_argument&) {
    }
    const auto& current = graph.Get(curve.first);
    if (current.revision_ != revision || current.curves_ != snapshot) {
        throw std::runtime_error("Rejected curve edit invalidated the material");
    }

    /*
     * Move both coordinates while keeping the mixed tangent policy. Evaluate
     * the old and new snapshots in reverse order to expose shared mutations.
     */
    graph.SetCurvePoint(curve, 0, 1, {0.375f, 0.75f});
    const auto moved = graph.Compile();
    ExpectCurveSample(moved, 0.375f, 0.75f);
    ExpectCurveSample(moved, -1.f, 0.125f);
    ExpectCurveSample(flat, 0.375f, 0.83359396f);
    if (current.curves_ == snapshot || current.curves_->handles_ != snapshot->handles_ ||
        current.curves_->table_ == snapshot->table_) {
        throw std::runtime_error("Moving a point lost handles or reused a stale table");
    }
    graph.SetCurveHandle(curve, 0, 0, CurveHandle::VECTOR);
    graph.SetCurveHandle(curve, 0, 1, CurveHandle::VECTOR);
    graph.SetCurveHandle(curve, 0, 3, CurveHandle::VECTOR);
    if (!current.curves_->handles_[0].empty()) {
        throw std::runtime_error("An all-vector curve retained the smooth path");
    }
}

/**
 * @brief Check the signed displacement of vertical handles inside the default editing interval.
 * @throws std::runtime_error If a live derivative leaks into a baked sample or changes sign.
 */
void CheckVerticalHandles() {
    ShaderNode::Curves controls;
    controls.points_[0] = {
        { 0.125f,  0.125f},
        {0.1875f,  0.875f},
        { 0.625f, 0.3125f},
        { 0.875f,  0.625f}
    };
    controls.points_[1] = {
        { 0.125f, 0.875f},
        {0.1875f, 0.125f},
        { 0.625f, 0.625f},
        { 0.875f, 0.375f}
    };
    controls.points_[2] = {
        { 0.125f, 0.125f},
        { 0.375f, 0.625f},
        {0.8125f, 0.875f},
        { 0.875f, 0.125f}
    };
    for (unsigned lane = 0; lane < 3; ++lane) {
        controls.handles_[lane].assign(4, CurveHandle::AUTO);
    }

    /*
     * The untouched common channel extends the trace interval to [0,1].
     * Blender evaluates the same vertical displacement at every grid point
     * before the first knot or after the last one.
     */
    const Detail::CurveTable table(controls, false, true);
    if (table.SampleTrace(0, 0.0625f) != -9999.875f || table.SampleTrace(1, 0.f) != 10000.875f ||
        table.SampleTrace(2, 0.9375f) != -9999.875f || table.Sample(0, 0.0625f) != -10000.f ||
        table.Sample(1, 0.f) != 10000.f || table.Sample(2, 0.9375f) != -10000.f) {
        throw std::runtime_error("Incorrect vertical curve handle extension");
    }
}

/**
 * @brief Exercise off-grid sampling, repeated edits and dense curves on a live graph.
 * @throws std::runtime_error For sampler, publication or instruction-layout regressions.
 */
void CheckCurvePublication() {
    ShaderGraph          graph;
    const auto           u     = graph.SplitXyz(graph.Uv())[0];
    const auto           x     = graph.Sum(u, graph.Multiply(graph.LightPath(), 0.125f));
    constexpr float      kPeak = 0.5f + 1.f / 512.f;
    constexpr std::array knots{
        glm::vec2{    0, 0},
        glm::vec2{kPeak, 1},
        glm::vec2{    1, 0}
    };
    const auto curve    = graph.FloatCurve(x, knots);
    const auto original = graph.Emission(curve);
    const auto revision = graph.Get(curve.first).revision_;
    graph.SetCurve(curve, 0, knots);
    if (graph.Get(curve.first).revision_ != revision) {
        throw std::runtime_error("Unchanged curve invalidated its snapshot");
    }

    /*
     * The peak is midway between two table entries. No table entry
     * reaches one, even when shading exactly at the authored knot.
     */
    constexpr float kFiltered = 0.5f * (256.f / 257.f + 254.f / 255.f);
    ExpectCurveSample(original, kPeak, kFiltered);
    graph.Set(curve, "factor", 0.25f);
    const auto faded = graph.Compile();
    ExpectCurveSample(faded, kPeak, 0.75f * kPeak + 0.25f * kFiltered);
    if (!original.ForwardGraph() || !faded.ForwardGraph() ||
        CurveBindings(*original.ForwardGraph()).masks_ !=
            CurveBindings(*faded.ForwardGraph()).masks_ ||
        CurveBindings(original).masks_ != CurveBindings(faded).masks_) {
        throw std::runtime_error("Weight edit rebuilt the curve textures");
    }

    /*
     * More knots than the SVM row budget must still use the same
     * program shape. Verify extrapolation and then revisit the old hit.
     */
    std::array<glm::vec2, 1025> dense{};
    for (unsigned i = 0; i < dense.size(); ++i) {
        const float position = float(i) / float(dense.size() - 1);
        dense[i]             = {position, 0.25f + position * 0.5f};
    }
    graph.SetCurve(curve, 0, dense);
    graph.Set(curve, "factor", 1.f);
    const auto edited = graph.Compile();
    ExpectCurveSample(edited, -0.5f, 0.f);
    ExpectCurveSample(edited, 2.f, 1.25f);
    ExpectCurveSample(original, kPeak, kFiltered);
    const auto key = [](const MeshMaterial& value) {
        return EmissionKey(CurveBindings(value).leaves_[0].material_);
    };
    if (!edited.ForwardGraph() || key(edited) != key(original) ||
        key(*edited.ForwardGraph()) != key(*original.ForwardGraph()) ||
        CurveBindings(edited).masks_ == CurveBindings(original).masks_ ||
        CurveBindings(*edited.ForwardGraph()).masks_ ==
            CurveBindings(*original.ForwardGraph()).masks_) {
        throw std::runtime_error("Curve replacement changed layout or kept stale storage");
    }
    ExpectCurveSample(*edited.ForwardGraph(), -1.f, -0.25f);
    ExpectCurveSample(*edited.ForwardGraph(), 2.f, 1.25f);

    /*
     * Use a decreasing transfer and a nonunit span to exercise both
     * signed slope records independently of the default domain.
     */
    constexpr std::array falling{
        glm::vec2{-1.f, 1.25f},
        glm::vec2{ 0.f, 0.75f},
        glm::vec2{ 3.f,   0.f}
    };
    graph.SetCurve(curve, 0, falling);
    const auto inverse = graph.Compile();
    if (!inverse.ForwardGraph() || key(*inverse.ForwardGraph()) != key(*edited.ForwardGraph())) {
        throw std::runtime_error("Changing the curve domain altered its pipeline layout");
    }
    ExpectCurveSample(*inverse.ForwardGraph(), -2.f, 1.75f);
    ExpectCurveSample(*inverse.ForwardGraph(), 4.f, -0.25f);
    graph.SetCurve(curve, 0, {});
    const auto identity = graph.Compile();
    if (identity.Standard()->closures_ || graph.Get(curve.first).curves_) {
        throw std::runtime_error("Identity curve retained a texture or control points");
    }
    ExpectColor(identity, {0.375f, 0.f}, glm::vec3{0.5f}, "Cleared curve mapping");

    /*
     * Only red has this large domain. Looking up green and blue on the
     * same grid would discard their low input bits even on identity axes.
     */
    constexpr std::array wide{
        glm::vec2{-65536.f,  0.f},
        glm::vec2{  0.123f, 0.3f},
        glm::vec2{ 65536.f,  1.f}
    };
    const auto tint = graph.ColorCurve(graph.Rgb(x, x, x), {});
    graph.SetCurve(tint, 0, wide);
    const auto           red = graph.Emission(tint);
    const auto&          set = CurveBindings(red);
    Detail::ShadingPoint hit;
    hit.uv_           = {-0.025f, 0.f};
    const auto actual = EmissionKey(set.leaves_[0].material_)
                            .response_->Evaluate(
                                Detail::ViewResponse::EMISSION,
                                {0, 0, 1},
                                {0, 0, 1},
                                true,
                                1.f,
                                {},
                                {},
                                hit,
                                {},
                                set.masks_);
    if (actual.g != 0.1f || actual.b != 0.1f || !(actual.r > 0.29f && actual.r < 0.31f)) {
        throw std::runtime_error("A wide color curve quantized an identity channel");
    }
}

}

/**
 * @brief Build the documented material through the public helpers and replay a live edit.
 * @throws std::runtime_error For a lost dependency, changed layout or stale exponent.
 */
static void CheckAdjustmentExample() {
    ShaderGraph graph;
    const auto  angle     = graph.NormalDot(graph.Geometry().normal_);
    const auto  uv        = graph.Mapping(graph.Uv(), glm::vec3{-0.5f, -0.5f, 0.f});
    const auto  coords    = graph.Rotate(uv, angle);
    const auto  mask      = graph.Gradient("LINEAR", coords);
    const auto  tint      = graph.Mix({0.03f, 0.08f, 0.2f}, {1.f, 0.4f, 0.1f}, mask);
    const auto  corrected = graph.Gamma(graph.HueSaturation(tint, 0.57f), 1.1f);
    const auto  first     = graph.Emission(corrected);
    graph.Set(corrected, "gamma", 1.4f);
    const auto second = graph.Compile();

    /*
     * At the rotation center the gradient is zero. A 0.07 turn advances
     * the blue endpoint into the next sector without changing its peak.
     */
    const glm::vec3 blue{0.0514f, 0.03f, 0.2f};
    ExpectColor(first, {0.5f, 0.5f}, glm::pow(blue, glm::vec3{1.1f}), "Original color example");
    ExpectColor(second, {0.5f, 0.5f}, glm::pow(blue, glm::vec3{1.4f}), "Edited color example");
    if (EmissionKey(first) != EmissionKey(second)) {
        throw std::runtime_error("Example exponent edit changed the pipeline key");
    }
}

/**
 * @brief Check per-hit adjustments against analytic RGB and retain snapshots across edits.
 * @throws std::runtime_error For a changed value, missing signal or redundant specialization.
 */
void CheckColorAdjustments() {
    CheckAdjustmentExample();
    CheckCurvePublication();
    CheckCurveHandles();
    CheckVerticalHandles();
    ShaderGraph graph;
    const auto  uv  = graph.SplitXyz(graph.Uv());
    const auto  u   = uv[0];
    const auto  v   = uv[1];
    const auto  ray = graph.LightPath();
    const auto  rgb = graph.Rgb(u, v, ray);

    /*
     * Zero exponent returns white even for black and signed inputs.
     * Changing a uniform exponent must preserve the instruction layout.
     */
    const auto gamma = graph.Emission(graph.Gamma(rgb, graph.Multiply(ray, 2.f)));
    ExpectColor(gamma, {-0.5f, 2}, {-0.5f, 4, 1}, "Gamma lost signed or HDR input");
    ExpectColor(gamma, {-0.5f, 0}, glm::vec3{1}, "Dynamic zero gamma", false);
    const auto exponent = graph.Gamma(rgb, 2.f);
    const auto squared  = graph.Emission(exponent);
    graph.Set(exponent, "gamma", 1.f);
    const auto neutral = graph.Compile();
    graph.Set(exponent, "gamma", 0.f);
    const auto white = graph.Compile();
    ExpectColor(squared, {2, 0}, {4, 0, 1}, "Edited gamma changed the old snapshot");
    ExpectColor(neutral, {2, 0}, {2, 0, 1}, "Neutral gamma");
    ExpectColor(white, {2, 0}, glm::vec3{1}, "Uniform zero gamma");
    if (EmissionKey(squared) != EmissionKey(neutral) ||
        EmissionKey(squared) != EmissionKey(white)) {
        throw std::runtime_error("Gamma edit changed the pipeline key");
    }

    /*
     * A half turn sends red to cyan. Test wrapping, saturation clipping,
     * tied maxima, achromatic colors and extrapolation before the RGB floor.
     */
    const auto rotate =
        graph.Emission(graph.HueSaturation({1, 0, 0}, u, v, graph.Sum(1.f, ray), ray));
    ExpectColor(rotate, {0, 2}, {0, 2, 2}, "HSV saturation ceiling");
    ExpectColor(rotate, {1, 1}, {0, 2, 2}, "HSV wrap");
    ExpectColor(rotate, {-0.5f, 1}, {2, 0, 0}, "Negative hue");
    ExpectColor(rotate, {0, 0}, glm::vec3{2}, "Zero saturation");
    ExpectColor(rotate, {1, 1}, {1, 0, 0}, "Zero HSV factor", false);
    const auto shift    = graph.HueSaturation(rgb, 0.f, 1.f, 1.f, 1.5f);
    const auto opposite = graph.Emission(shift);
    ExpectColor(opposite, {0, 0}, {1.5f, 1.5f, 0}, "Blue hue sector");
    ExpectColor(opposite, {0, 1}, {1.5f, 0, 1.5f}, "Green hue sector", false);
    ExpectColor(opposite, {0, 1}, {1.5f, 0, 0}, "Cyan extrapolation");
    ExpectColor(opposite, {1, 1}, {0, 0, 1.5f}, "Yellow extrapolation", false);
    ExpectColor(opposite, {1, 1}, glm::vec3{1}, "Gray hue");
    ExpectColor(opposite, {0, 0}, glm::vec3{0}, "Black hue", false);
    graph.Set(shift, "factor", 0.f);
    const auto bypass = graph.Compile();
    ExpectColor(bypass, {0, 1}, {0, 1, 1}, "Edited HSV factor");
    if (EmissionKey(opposite) != EmissionKey(bypass)) {
        throw std::runtime_error("HSV factor edit changed the pipeline key");
    }

    /*
     * Slopes of two and minus one half continue beyond the endpoint knots.
     * A camera ray blends the scalar mapping at half strength.
     */
    constexpr std::array<glm::vec2, 3> kCurve{
        {{0, 0.25f}, {0.5f, 1.25f}, {1, 1}}
    };
    constexpr std::array<glm::vec2, 2> kInvert{
        {{0, 1}, {1, 0}}
    };
    const auto scalar = graph.Emission(graph.FloatCurve(u, kCurve, graph.Multiply(ray, 0.5f)));
    ExpectColor(scalar, {-0.5f, 0}, glm::vec3{-0.625f}, "Left curve extension");
    ExpectColor(scalar, {0.25f, 0}, glm::vec3{0.5f}, "First interval");
    ExpectColor(scalar, {0.5f, 0}, glm::vec3{0.875f}, "Interior knot");
    ExpectColor(scalar, {1.5f, 0}, glm::vec3{1.125f}, "Right curve extension");
    ExpectColor(scalar, {1.5f, 0}, glm::vec3{1.5f}, "Inactive float curve", false);
    const auto vector = graph.VectorCurve(graph.Xyz(u, v, ray), kCurve);
    graph.SetCurve(vector, 1, kInvert);
    graph.SetCurve(vector, 2, {});
    const auto xyz    = graph.SplitXyz(vector);
    const auto mapped = graph.Emission(graph.Rgb(xyz[0], xyz[1], xyz[2]));
    ExpectColor(mapped, {-0.5f, 1.5f}, {-0.75f, -0.5f, 0}, "Independent XYZ curves", false);

    /*
     * Invert green after the combined mapping. A flat replacement segment
     * changes the values while keeping the number and order of knots.
     */
    const auto color = graph.ColorCurve(rgb, kCurve);
    graph.SetCurve(color, 1, kInvert);
    const auto                         original = graph.Emission(color);
    constexpr std::array<glm::vec2, 3> kFlat{
        {{0, 0.25f}, {0.5f, 0.25f}, {1, 1.25f}}
    };
    graph.SetCurve(color, 3, kFlat);
    const auto edited = graph.Compile();
    ExpectColor(original, {0.75f, 0.25f}, {1.125f, 0.25f, 1}, "RGB curve snapshot or order");
    ExpectColor(edited, {0.75f, 0.25f}, {0.75f, 0.75f, 1.25f}, "Combined curve edit");
    if (EmissionKey(original) != EmissionKey(edited)) {
        throw std::runtime_error("Curve ordinate edit changed the pipeline key");
    }
}

}
