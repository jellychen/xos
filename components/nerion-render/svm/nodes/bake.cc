/**
 * @file bake.cc
 * @brief Fold UV-dependent graph branches into shared linear material textures.
 */

#include "bake.h"
#include "expression.h"
#include "../../core/parallel-work.h"

#include <glm/geometric.hpp>
#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <span>
#include <utility>
#include <vector>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Quantize a bounded material component to normalized linear bytes.
 * @param value Finite channel value.
 * @return Saturated byte.
 * @throws std::domain_error If an operator produced a nonfinite value.
 */
std::uint8_t Encode(float value) {
    if (!std::isfinite(value)) {
        throw std::domain_error("Nonfinite texture result");
    }
    return static_cast<std::uint8_t>(std::clamp(value, 0.f, 1.f) * 255 + 0.5f);
}

/**
 * @brief Encode signed UV derivatives in two filterable byte pairs.
 * @param image Linear RGBA8 output with high bytes in RG and low bytes in BA.
 * @param heights Scalar field at texel centers in increasing U and V order.
 * @return Height derivative represented by one signed code point.
 * @throws std::domain_error For nonfinite height derivatives.
 */
float Differentiate(Image& image, std::span<const float> heights) {
    const auto [width, height] = image.size_;
    /*
     * Take centered differences in the interior and one-sided differences
     * at chart boundaries. Never treat a UV seam as a steep ridge. A single
     * texel on an axis has no measurable variation in that direction.
     */
    const auto gradient = [&](int x, int y) {
        // Use bounded neighbors to obtain the measured baseline in texel units.
        const int left = std::max(0, x - 1), right = std::min(width - 1, x + 1);
        const int top = std::max(0, y - 1), bottom = std::min(height - 1, y + 1);

        // Convert finite differences to derivatives per UV unit.
        const float du = (heights[y * width + right] - heights[y * width + left]) * width /
                         std::max(1, right - left);
        const float dv = (heights[bottom * width + x] - heights[top * width + x]) * height /
                         std::max(1, bottom - top);
        return glm::vec2{du, dv};
    };

    /*
     * A common signed range makes bilinear interpolation commute with decoding.
     * Keep the original height field for the second pass to avoid a second
     * full-resolution floating-point allocation.
     */
    std::vector<float> rowPeaks(height);
    ParallelForRanges(0, height, 16, [&](int first, int end) {
        for (int y = first; y < end; ++y) {
            float peak = 0;
            for (int x = 0; x < width; ++x) {
                const auto slope = gradient(x, y);
                if (!std::isfinite(slope.x) || !std::isfinite(slope.y)) {
                    throw std::domain_error("Nonfinite height derivative");
                }
                peak = std::max({peak, std::abs(slope.x), std::abs(slope.y)});
            }
            rowPeaks[y] = peak;
        }
    });

    // The validated positive image height guarantees a nonempty reduction.
    const float peak = *std::ranges::max_element(rowPeaks);

    /*
     * Zero slope maps exactly to 0x8000. Apply the distance in world units only
     * after projection onto the actual surface, including skinning and scale.
     */
    ParallelForRanges(0, height, 16, [&](int first, int end) {
        for (int y = first; y < end; ++y) {
            for (int x = 0; x < width; ++x) {
                // Write each derivative as two unsigned bytes with a neutral bias.
                const auto slope = gradient(x, y);
                auto*      pixel = image.pixels_.data() + 4 * (y * width + x);
                for (int axis = 0; axis < 2; ++axis) {
                    const int code =
                        32768 + (peak > 0 ? int(std::round(slope[axis] / peak * 32767.f)) : 0);
                    pixel[axis]     = static_cast<std::uint8_t>(code >> 8);
                    pixel[axis + 2] = static_cast<std::uint8_t>(code & 255);
                }
            }
        }
    });
    return peak / 32767.f;
}

}

/**
 * @brief Schedule only the dependencies used by the requested material binding.
 * @param graph Dense program retained for the duration of the bake.
 * @param sink Color, height or metallic-roughness inputs.
 * @param size Texture dimensions in pixels.
 * @param forward Filter spectral inputs for the raster path.
 * @return Immutable repeating texture with the derivative scale for height fields.
 * @throws std::invalid_argument For invalid texture size.
 * @throws std::domain_error If the program cannot be evaluated for all texels.
 */
BakedMap Bake(const CompiledGraph& graph, const ShaderNode& sink, PixelSize size, bool forward) {
    if (size.width_ < 1 || size.height_ < 1 || size.width_ > 4096 || size.height_ > 4096) {
        throw std::invalid_argument("Invalid bake size");
    }
    /*
     * Reverse reachability prunes unrelated closures. Hoist uniform branches out of
     * the pixel loop, then evaluate the varying nodes once per texel in topological order.
     */
    const auto        count = graph.nodes_.size();
    std::vector<bool> live(count);

    /*
     * Only a directly requested scalar projection of Displacement is
     * bakeable. Its normal and any live gain remain in the hit program.
     * Keep the projection outside the frozen graph used for export.
     */
    const auto request = [&](const ShaderLink& link) {
        /*
         * UV and Generated can coexist on one producer. Validate only
         * requested edges before starting any parallel texel work.
         */
        if (link.second == "generated" && graph.nodes_.at(link.first).type_ == "coordinates") {
            throw std::domain_error("Generated coordinates require a mesh hit or world ray");
        }
        live.at(link.first) = true;
    };
    std::vector<std::pair<std::size_t, bool>> projections;
    for (const auto& [name, link] : sink.links_) {
        const auto& node = graph.nodes_.at(link.first);
        if (node.type_ == "displacement" &&
            (link.second == "signedHeight" || link.second == "scaledHeight")) {
            const bool scaled = link.second == "scaledHeight";
            projections.emplace_back(link.first, scaled);
            for (const auto& [port, source] : node.links_) {
                if (port == "height" || port == "midlevel" || (scaled && port == "scale")) {
                    request(source);
                }
            }
        } else {
            request(link);
        }
    }
    for (auto i = count; i-- > 0;) {
        if (live[i]) {
            for (const auto& entry : graph.nodes_[i].links_) {
                request(entry.second);
            }
        }
    }
    std::vector<Operand>     constants(count);
    std::vector<std::size_t> schedule;
    for (std::size_t i = 0; i < count; ++i) {
        if (!live[i]) {
            continue;
        }
        const auto& node = graph.nodes_[i];
        if (node.type_ == "fresnel" || node.type_ == "layerWeight" || node.type_ == "lightPath" ||
            node.type_ == "cameraData" || node.type_ == "geometry" || node.type_ == "vertexColor" ||
            node.type_ == "objectInfo" || node.type_ == "vectorTransform" ||
            node.type_ == "displacement" || node.type_ == "wireframe" || node.type_ == "tangent" ||
            node.type_ == "attribute" || node.type_ == "vectorDisplacement" ||
            node.type_ == "ambientOcclusion" || node.type_ == "raycast" || node.type_ == "bevel" ||
            (!forward && node.type_ == "lightFalloff")) {
            throw std::domain_error("A view-dependent node needs a ray or raster fragment");
        }
        const bool dynamic =
            ReadsCoordinates(node) || std::ranges::any_of(node.links_, [&](const auto& link) {
                return std::holds_alternative<std::monostate>(constants[link.second.first]);
            });
        if (dynamic) {
            constants[i] = std::monostate{};
            schedule.push_back(i);
        } else {
            constants[i] = EvaluateExpression({node, constants}, {0, 0}, forward);
        }
    }
    const bool radiance = sink.links_.contains("strength");
    const bool color    = sink.links_.contains("color");
    const bool coverage = sink.links_.contains("opacity");
    const bool factor   = sink.links_.contains("factor");
    const bool bump     = sink.links_.contains("height");
    const bool diffuse  = sink.links_.contains("diffuseRoughness");
    const bool boundary = sink.links_.contains("opticalRoughness") || sink.links_.contains("ior");
    /*
     * Spectral and multifractal fields can leave the unit interval. Preserve the
     * linear range through interpolation and subsequent exposure operations.
     */
    const bool hdr = diffuse || boundary || radiance ||
                     (color && graph.nodes_[sink.links_.at("color").first].extended_range_);
    const auto                 channels = std::size_t(size.width_) * size.height_ * 4;
    Image                      result{size, std::vector<std::uint8_t>(hdr ? 0 : channels)};
    std::vector<std::uint16_t> linear(hdr ? channels : 0);

    /*
     * Differentiation amplifies quantization by the texture resolution. Preserve
     * negative and HDR heights until both partial derivatives are encoded.
     */
    std::vector<float> heights(bump ? result.pixels_.size() / 4 : 0);
    ParallelForRanges(0, size.height_, 8, [&](int first, int end) {
        auto         values = constants;
        const Inputs outputs{sink, values};
        for (int y = first; y < end; ++y) {
            auto* target = hdr ? nullptr : result.pixels_.data() + 4 * y * size.width_;
            for (int x = 0; x < size.width_; ++x) {
                const glm::vec2 uv{(x + 0.5f) / size.width_, (y + 0.5f) / size.height_};
                for (const auto i : schedule) {
                    values[i] = EvaluateExpression({graph.nodes_[i], values}, uv, forward);
                }

                /*
                 * Project after evaluating all UV producers. This keeps
                 * the ordinary expression loop independent of the sink.
                 */
                for (const auto& [i, scaled] : projections) {
                    const Inputs inputs{graph.nodes_[i], values};
                    const float  delta =
                        inputs.Scalar("height", 0.f) - inputs.Scalar("midlevel", 0.5f);
                    values[i] = scaled ? delta * inputs.Scalar("scale", 0.01f) : delta;
                }
                if (color || coverage || radiance || boundary || diffuse) {
                    /*
                     * A diffuse width uses R independently of optical G
                     * and B. Keep signed inputs until the filtered factor
                     * and live gain have been multiplied at the hit.
                     */
                    std::shared_ptr<const Texture> unused;
                    auto                           c =
                        diffuse ? Color{outputs.Scalar("diffuseRoughness", 1.f), 1.f, 1.f}
                                                  : boundary
                                                      ? Color{1.f, outputs.Scalar("opticalRoughness", 1.f), outputs.Scalar("ior", 1.f)}
                                                      : outputs.Tint("color", unused, Color{1, 1, 1});
                    if (radiance) {
                        /*
                         * Strength is linear energy. Apply it before half-float
                         * storage and never multiply the coverage channel.
                         */
                        const float gain = outputs.Scalar("strength", 1.f);
                        c.r_ *= gain;
                        c.g_ *= gain;
                        c.b_ *= gain;
                    }
                    if (hdr) {
                        auto* pixel = linear.data() + 4 * (y * size.width_ + x);
                        for (float channel :
                             {c.r_, c.g_, c.b_, coverage ? outputs.Scalar("opacity", 1) : 1.f}) {
                            if (!std::isfinite(channel)) {
                                throw std::domain_error("Nonfinite linear texture result");
                            }
                            *pixel++ = glm::packHalf1x16(std::clamp(channel, -65504.f, 65504.f));
                        }
                        continue;
                    }
                    target[0] = Encode(c.r_);
                    target[1] = Encode(c.g_);
                    target[2] = Encode(c.b_);
                } else if (factor) {
                    target[0] = Encode(outputs.Scalar("factor", 0.5f));
                } else if (bump) {
                    heights[y * size.width_ + x] = outputs.Scalar("height", 0);
                    continue;
                } else {
                    target[0] = 255;
                    target[1] = Encode(outputs.Scalar("roughness", 1));
                    target[2] = Encode(outputs.Scalar("metalness", 1));
                }
                target[3] = coverage ? Encode(outputs.Scalar("opacity", 1)) : 255;
                target += 4;
            }
        }
    });
    const float     unit = bump ? Differentiate(result, heights) : 0.f;
    TextureSampling sampler;
    sampler.wrap_u_ = sampler.wrap_v_ = TextureSampling::Wrap::REPEAT;
    /*
     * Linear filtering a binary mask would blend closures across each checker edge.
     */
    if ((factor || diffuse || (radiance && !color)) &&
        graph.nodes_[sink.links_.at(factor    ? "factor"
                                    : diffuse ? "diffuseRoughness"
                                              : "strength")
                         .first]
                .type_ == "checker") {
        sampler.magnification_ = sampler.minification_ = TextureSampling::Filter::NEAREST;
    }
    if (hdr) {
        return {Texture::FromRgba16f(size, std::move(linear), sampler), 0.f};
    }
    return {std::make_shared<Texture>(std::move(result), TextureColorSpace::LINEAR, sampler), unit};
}

}
