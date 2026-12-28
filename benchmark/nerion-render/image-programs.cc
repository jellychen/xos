/**
 * @file image-programs.cc
 * @brief Build dependent texture reads for emission and illuminated layered surfaces.
 */

#include "image-programs.h"
#include "../../components/nerion-render/render.h"
#include "../../components/nerion-render/svm/closure-set.h"

#include <glm/gtc/packing.hpp>

#include <array>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace XOS::Nerion::Test {

/**
 * @brief Share two asymmetric RGBA fields under both point and linear filtering.
 * @param linear Select bilinear interpolation, otherwise use the nearest texel.
 * @param cool Select the blue palette, otherwise use the red palette.
 * @return Borrowed immutable texture owner valid throughout playback.
 */
const std::shared_ptr<const Texture>& SignalImage(bool linear, bool cool) {
    /*
     * Four by two texels span the eight by eight tile exactly. Every point
     * sample lies inside a cell and the linear weights are binary fractions.
     * The two palettes differ in all four channels, including straight alpha.
     */
    static const auto kSources = [] {
        std::array<std::shared_ptr<const Texture>, 4> sources;
        for (unsigned i = 0; i < sources.size(); ++i) {
            const auto filter =
                i >= 2 ? TextureSampling::Filter::LINEAR : TextureSampling::Filter::NEAREST;
            const TextureSampling sampler{
                filter,
                filter,
                TextureSampling::Mipmap::NONE,
                TextureSampling::Wrap::REPEAT,
                TextureSampling::Wrap::REPEAT};
            std::vector<std::uint16_t> words;
            words.reserve(4 * 2 * 4);
            for (unsigned y = 0; y < 2; ++y) {
                for (unsigned x = 0; x < 4; ++x) {
                    const bool blue = i % 2 != 0;
                    const auto r    = blue ? 2 + x + y : 8 + 2 * x + y;
                    const auto g    = blue ? 8 - x + 2 * y : 2 + x + 2 * y;
                    const auto b    = blue ? 13 - 2 * x + y : 2 + 3 * y;
                    const auto a    = 2 + (3 * x + 5 * y + (blue ? 7 : 0)) % 13;
                    for (const auto value : {r, g, b, a}) {
                        words.push_back(glm::packHalf1x16(float(value) / 16.f));
                    }
                }
            }
            sources[i] = Texture::FromRgba16f({4, 2}, std::move(words), sampler);
        }
        return sources;
    }();
    return kSources[2 * unsigned(linear) + unsigned(cool)];
}

/**
 * @brief Retain every authored program and view while disabling only joint evaluation.
 * @param source Published material with two image-driven branches.
 * @return New material with its own scheduling decision and unchanged object inputs.
 * @throws std::runtime_error If compilation lost the expected layered surface.
 */
MeshMaterial IndependentMaterial(const MeshMaterial& source) {
    const auto* surface = source.Standard();
    if (!surface || !surface->closures_ || surface->closures_->leaves_.size() != 2) {
        throw std::runtime_error("Missing two-leaf trace material");
    }
    const auto& original     = *surface->closures_;
    auto        copy         = std::make_shared<Detail::ClosureSet>();
    copy->leaves_            = original.leaves_;
    copy->masks_             = original.masks_;
    copy->static_mask_count_ = original.static_mask_count_;
    copy->transmissive_      = original.transmissive_;
    copy->holdout_           = original.holdout_;
    copy->KeepIndependentPaths();
    auto result                  = source.CopyRenderState();
    result.Standard()->closures_ = std::move(copy);
    return result;
}

/**
 * @brief Keep the sampled coordinate path identical in the primary frame and both replays.
 * @param seed Shared palette, sampler, wiring and blend selector.
 * @param stage Lookup or scattering stage to publish.
 * @return Independent surface graph ending at the selected stage.
 * @throws std::runtime_error If the compilation lost a dependency or baked an image.
 */
MeshMaterial LookupStage(unsigned seed, LookupOutput stage) {
    /*
     * A single precomputed texel cannot describe either lookup. Permute
     * the axes and sample outside the unit interval to exercise wrapping.
     */
    ShaderGraph graph;
    graph.SetBakeSize({1, 1});
    const bool linear = (seed & 8u) != 0;
    const bool cool   = (seed & 4u) != 0;
    const bool change = (seed & 2u) != 0;
    const auto uv     = graph.SplitXyz(graph.Uv());
    const auto axis   = seed & 1u;
    const auto path   = graph.LightPath();
    const auto cosine = graph.NormalDot(graph.Geometry().normal_);
    const auto phase  = graph.Math("MULTIPLY_ADD", cosine, 0.375f, -0.4375f);
    const auto u      = graph.Sum(uv[axis], phase);
    const auto v      = graph.Math("MULTIPLY_ADD", path, 0.28125f, uv[1 - axis]);
    const auto first  = graph.ImageTexture(SignalImage(linear, cool), graph.Xyz(u, v, 0.f));
    if (stage == LookupOutput::FIRST) {
        return graph.Emission(first);
    }

    /*
     * Half the graphs read the same storage again at new coordinates.
     * Both the channel value and sample position must survive scheduling.
     */
    const auto alpha    = graph.Output(first, "alpha");
    const auto shifted  = graph.Math("MULTIPLY_ADD", alpha, 0.6875f, uv[1 - axis]);
    const auto mirrored = graph.Math("MULTIPLY_ADD", uv[axis], -1.f, 0.21875f);
    const auto lookup =
        (seed & 16u) ? graph.Xyz(shifted, mirrored, 0.f) : graph.Xyz(mirrored, shifted, 0.f);
    const auto second = graph.ImageTexture(SignalImage(linear, cool != change), lookup);
    if (stage == LookupOutput::SECOND) {
        return graph.Emission(second);
    }

    /*
     * Only the primary frame needs both colors and the second sampled alpha.
     */
    constexpr std::array kModes{"MIX", "MULTIPLY", "SCREEN", "OVERLAY"};
    const auto           factor  = graph.Output(second, "alpha");
    const auto           tint    = graph.Mix(first, second, factor, kModes[(seed >> 4) & 3u], true);
    const bool           lit     = stage == LookupOutput::LIT;
    const auto           publish = [&] {
        if (!lit) {
            return graph.Emission(tint);
        }
        /*
         * Alpha from the first read moves the second one and drives the
         * substrate width. The second alpha feeds two different mix nodes.
         * Both lobes share the sampler table, never a prefiltered pixel.
         */
        const auto width  = graph.Math("MULTIPLY_ADD", alpha, 0.75f, 0.125f);
        const auto spread = graph.Math("MULTIPLY_ADD", factor, 0.5f, 0.3125f);
        const auto base =
            seed & 32u ? graph.PrincipledNode(tint, width, alpha) : graph.DiffuseNode(tint, width);
        const auto coat = graph.GlossyNode(second, spread);
        return graph.Compile(graph.MixShader(base, coat, factor));
    };
    auto        result = publish();
    const auto& set    = result.Standard()->closures_;
    if (!set || (lit && set->leaves_.size() != 2) || set->static_mask_count_ ||
        set->masks_.size() != (change ? 2u : 1u)) {
        throw std::runtime_error(
            "Image UV graph lost its runtime lookup for seed " + std::to_string(seed));
    }
    return result;
}

/**
 * @brief Sample a second texture using UVs that depend on a first filtered alpha.
 * @param seed Shared palette, sampler, wiring and blend selector.
 * @return Emission graph with two runtime lookups and no static texture sampling.
 * @throws std::runtime_error If the compilation lost a dependency or baked an image.
 */
MeshMaterial ImageUvProgram(unsigned seed) {
    return LookupStage(seed, LookupOutput::BLEND);
}

/**
 * @brief Illuminate two dependent image samples with diffuse, principled and glossy lobes.
 * @param seed Texture selection, sampling mode, axis permutation and lobe family.
 * @return Published material with shared runtime image bindings.
 * @throws std::runtime_error If the graph loses its layered closure or sampled images.
 */
MeshMaterial ImageLitProgram(unsigned seed) {
    return LookupStage(seed, LookupOutput::LIT);
}

/**
 * @brief Animate nonlinear corrections while sharing image samples across graph branches.
 * @param seed Stable selector for stage order, image sources, filtering and blend mode.
 * @return Emissive material independent of its authoring pool.
 * @throws std::runtime_error If the image graph cannot be published.
 */
MeshMaterial ImageSignalProgram(unsigned seed) {
    ShaderGraph graph;
    const auto  uv     = graph.Uv();
    const bool  cool   = (seed & 4u) != 0;
    const bool  linear = (seed & 8u) != 0;
    const auto  sample = [&](bool blue) {
        const auto image = graph.ImageTexture(SignalImage(linear, blue));
        graph.Connect(uv, image, "vector");
        return image;
    };
    const auto first    = sample(cool);
    const auto second   = (seed & 2u) ? sample(!cool) : first;
    const auto channels = graph.SplitRgb(second);
    const auto paint    = graph.Rgb(channels[2], channels[0], channels[1]);

    /*
     * Both the light path and the inclined normal affect the exponent.
     * The second alpha controls hue strength, independent of the RGB split.
     */
    const auto dot = graph.NormalDot(graph.Geometry().normal_);
    const auto gain =
        graph.Math("MULTIPLY_ADD", dot, 0.375f, graph.Multiply(graph.LightPath(), 0.375f));
    const auto alpha    = graph.Output(first, "alpha");
    const auto base     = graph.Math("MULTIPLY_ADD", alpha, 0.375f, 0.75f);
    const auto exponent = graph.Math("MULTIPLY_ADD", gain, 0.25f, base);
    const auto hue      = graph.Math("MULTIPLY_ADD", channels[1], 0.25f, 0.375f);
    const auto amount   = graph.Math("MULTIPLY_ADD", graph.Output(second, "alpha"), 0.25f, gain);
    const auto adjust   = [&](const ShaderLink& input) {
        return graph.HueSaturation(input, hue, 0.875f, 0.9375f, amount);
    };
    const auto color =
        (seed & 1u) ? adjust(graph.Gamma(first, exponent)) : graph.Gamma(adjust(first), exponent);

    /*
     * Place the knee on the reference curve table's central sample. Use
     * the original UV once more outside the sampler to exercise fan-out.
     */
    constexpr std::array kTonePoints{
        glm::vec2{   0, 0.03125f},
        glm::vec2{0.5f,   0.625f},
        glm::vec2{   1, 0.96875f}
    };
    constexpr std::array kModes{"MIX", "MULTIPLY", "SCREEN", "OVERLAY"};
    const auto           corrected = graph.ColorCurve(color, kTonePoints, gain);
    const auto           axis      = graph.SplitXyz(uv)[(seed >> 4) & 1u];
    const auto mix   = graph.Math("MULTIPLY_ADD", axis, 0.125f, graph.Multiply(alpha, 0.25f));
    const auto blend = graph.Mix(corrected, paint, mix, kModes[(seed >> 4) % kModes.size()], true);
    try {
        return graph.Emission(blend);
    } catch (const std::exception& error) {
        throw std::runtime_error("Image graph " + std::to_string(seed) + ": " + error.what());
    }
}

}
