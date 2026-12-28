/**
 * @file expression.cc
 * @brief Evaluate value nodes for constant folding and UV-space material compilation.
 */

#include "expression.h"
#include "checker.h"
#include "curve-table.h"
#include "gabor.h"
#include "math.h"
#include "spectrum.h"
#include "noise.h"
#include "pattern.h"
#include "preetham-sky.h"
#include "../../scene/ies-profile.h"
#include "../../scene/image-sampler.h"

#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <numbers>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Project a direction into the source image, keeping the sphere seam and poles distinct.
 * @param image Texture storing scene radiance.
 * @param direction Unnormalized direction in the projection's frame.
 * @param mirror Use a reflective ball instead of longitude and latitude.
 * @param filter Interpolation setting from the validated environment node.
 * @param forward Apply the forward projection and pole extension rules.
 * @return Filtered RGB independent of coverage.
 * @throws std::domain_error When an upstream calculation produced an invalid direction.
 */
Color SamplePanorama(
    const Texture&   image,
    glm::vec3        direction,
    bool             mirror,
    std::string_view filter,
    bool             forward) {
    if (!std::isfinite(direction.x) || !std::isfinite(direction.y) || !std::isfinite(direction.z)) {
        throw std::domain_error("Nonfinite environment direction");
    }
    /*
     * Remove the vector magnitude before normalization to avoid overflow in
     * squared length. A zero direction has a well-defined fallback per projection.
     */
    const auto  peak   = glm::abs(direction);
    const float extent = std::max({peak.x, peak.y, peak.z});
    const auto  n      = extent > 0 ? glm::normalize(direction / extent) : glm::vec3{0};
    glm::vec2   uv{};
    if (mirror) {
        const float divisor = std::sqrt(std::max(0.f, 2.f * (1.f - n.y)));
        uv                  = glm::vec2{0.5f};
        if (divisor > 0.f) {
            uv += glm::vec2{n.x, n.z} * (0.5f / divisor);
        }
    } else if (extent > 0 && (!forward || (n.x != 0.f && n.y != 0.f))) {
        constexpr float kPi = std::numbers::pi_v<float>;
        uv.x                = 0.5f - std::atan2(n.y, n.x) / (2 * kPi);
        uv.y                = 0.5f + std::atan2(n.z, std::sqrt(n.x * n.x + n.y * n.y)) / kPi;
    }
    /*
     * The forward sampler extends latitude at the poles. A mirror ball
     * also extends longitude. The path sampler repeats both image axes.
     */
    TextureSampling sampling;
    sampling.wrap_u_ =
        forward && mirror ? TextureSampling::Wrap::CLAMP : TextureSampling::Wrap::REPEAT;
    sampling.wrap_v_ = forward ? TextureSampling::Wrap::CLAMP : TextureSampling::Wrap::REPEAT;
    if (filter == "CLOSEST") {
        sampling.magnification_ = TextureSampling::Filter::NEAREST;
    }
    const auto pixel =
        SampleProjectedImage(image, uv, sampling, forward, filter == "CUBIC" || filter == "SMART");
    return Color{pixel.r, pixel.g, pixel.b};
}

/**
 * @brief Build a right-handed XYZ basis in column vector convention.
 * @param angles Rotations around X, Y and Z in radians.
 * @return Rotation applied to vectors after local scaling.
 */
glm::mat3 EulerBasis(glm::vec3 angles) noexcept {
    /*
     * GLM appends rotations on the right, so the first axis is added last.
     */
    auto basis = glm::rotate(glm::mat4{1}, angles.z, glm::vec3{0, 0, 1});
    basis      = glm::rotate(basis, angles.y, glm::vec3{0, 1, 0});
    return glm::mat3{glm::rotate(basis, angles.x, glm::vec3{1, 0, 0})};
}

/**
 * @brief Express scene-linear RGB in cylindrical hue coordinates.
 * @param c RGB channels. Equal channels give zero saturation.
 * @return Hue in turns, relative saturation and peak intensity.
 */
glm::vec3 ToHsv(glm::vec3 c) noexcept {
    const float high  = std::max({c.r, c.g, c.b});
    const float range = high - std::min({c.r, c.g, c.b});
    float       hue   = 0;
    if (range > 0) {
        hue = high == c.r   ? (c.g - c.b) / range
              : high == c.g ? 2 + (c.b - c.r) / range
                            : 4 + (c.r - c.g) / range;
    }
    return {glm::fract(hue / 6), high != 0 ? range / high : 0, high};
}

/**
 * @brief Recover RGB from HSV with periodic hue.
 * @param hsv Hue in turns, saturation and peak intensity.
 * @return Linear RGB without display clipping.
 */
glm::vec3 FromHsv(glm::vec3 hsv) noexcept {
    const auto phase = hsv.x + glm::vec3{0, 2.f / 3, 1.f / 3};
    const auto rgb   = glm::clamp(glm::abs(glm::fract(phase) * 6.f - 3.f) - 1.f, 0.f, 1.f);
    return hsv.z * glm::mix(glm::vec3{1}, rgb, hsv.y);
}

/**
 * @brief Combine two RGB inputs using an HSV channel mode.
 * @param a Base color.
 * @param b Source color.
 * @param mode Hue, saturation, value or color.
 * @param factor Contribution of the source, between zero and one.
 * @return RGB result before optional saturation.
 */
glm::vec3 MixHsv(glm::vec3 a, glm::vec3 b, std::string_view mode, float factor) noexcept {
    auto       base   = ToHsv(a);
    const auto source = ToHsv(b);
    if (mode == "VALUE") {
        base.z = std::lerp(base.z, source.z, factor);
    } else if (mode == "SATURATION") {
        if (base.y != 0) {
            base.y = std::lerp(base.y, source.y, factor);
        }
    } else if (source.y != 0) {
        base.x = source.x;
        if (mode == "COLOR") {
            base.y = source.y;
        }
        return glm::mix(a, FromHsv(base), factor);
    }
    return FromHsv(base);
}

/**
 * @brief Blend two linear RGB inputs, including the optional result clamp.
 * @param inputs Linked colors or scalar defaults.
 * @return Linear RGB with unit coverage.
 * @throws std::domain_error For procedural blends or varying colors.
 */
Color MixColor(const Inputs& inputs) {
    inputs.Require({"factor", "colorA", "colorB"}, {"mode", "saturate"});
    const auto                     mode = inputs.Property<std::string>("mode", "MIX");
    std::shared_ptr<const Texture> image;
    constexpr Color                kGray{0.5f, 0.5f, 0.5f, 1};
    const auto                     a = inputs.Tint("colorA", image, kGray);
    const auto                     b = inputs.Tint("colorB", image, kGray);
    if (image) {
        throw std::domain_error("texture blend");
    }
    const float factor = std::clamp(inputs.Scalar("factor", 0.5f), 0.f, 1.f);
    const bool  clamp  = inputs.Property("saturate", false);
    if (mode == "HUE" || mode == "SATURATION" || mode == "VALUE" || mode == "COLOR") {
        auto result = MixHsv({a.r_, a.g_, a.b_}, {b.r_, b.g_, b.b_}, mode, factor);
        if (clamp) {
            result = glm::clamp(result, 0.f, 1.f);
        }
        return {result.r, result.g, result.b, 1};
    }
    const auto blend = [factor, clamp, &mode](float left, float right) {
        float target = right;
        if (mode == "MULTIPLY") {
            target = left * right;
        } else if (mode == "ADD") {
            target = left + right;
        } else if (mode == "SUBTRACT") {
            target = left - right;
        } else if (mode == "SCREEN") {
            target = 1 - (1 - left) * (1 - right);
        } else if (mode == "DIVIDE") {
            target = right == 0 ? left : left / right;
        } else if (mode == "DIFFERENCE") {
            target = std::abs(left - right);
        } else if (mode == "DARKEN") {
            target = std::min(left, right);
        } else if (mode == "LIGHTEN") {
            target = std::max(left, right);
        } else if (mode == "OVERLAY") {
            target = left < 0.5f ? 2 * left * right : 1 - 2 * (1 - left) * (1 - right);
        } else if (mode == "DODGE") {
            const auto denominator = 1 - factor * right;
            const auto value       = left == 0          ? 0
                                     : denominator <= 0 ? 1
                                                        : std::min(left / denominator, 1.f);
            return clamp ? std::clamp(value, 0.f, 1.f) : value;
        } else if (mode == "BURN") {
            const auto denominator = std::lerp(1.f, right, factor);
            return denominator <= 0 ? 0.f : std::clamp(1 - (1 - left) / denominator, 0.f, 1.f);
        } else if (mode == "SOFT_LIGHT") {
            target = left + left * (1 - left) * (2 * right - 1);
        } else if (mode == "LINEAR_LIGHT") {
            target = left + 2 * right - 1;
        } else if (mode == "EXCLUSION") {
            target = std::max(0.f, left + right - 2 * left * right);
        }
        const float value = std::lerp(left, target, factor);
        return clamp ? std::clamp(value, 0.f, 1.f) : value;
    };
    return {blend(a.r_, b.r_), blend(a.g_, b.g_), blend(a.b_, b.b_), 1};
}

/**
 * @brief Convert a numeric input to unassociated linear RGB.
 * @param inputs Current evaluated dependencies.
 * @param name Color input on the current operator.
 * @param fallback Unconnected default.
 * @return Value in the linear working space.
 * @throws std::domain_error When an image was not sampled before evaluation.
 */
glm::vec3 Rgb(const Inputs& inputs, std::string_view name, Color fallback = {0.5f, 0.5f, 0.5f}) {
    std::shared_ptr<const Texture> image;
    const auto                     value = inputs.Tint(name, image, fallback);
    if (image) {
        throw std::domain_error("unsampled image");
    }
    return {value.r_, value.g_, value.b_};
}

/**
 * @brief Convert a vector to a color available to downstream nodes.
 * @param rgb Linear color components.
 * @return Opaque color.
 */
Color AsColor(glm::vec3 rgb) noexcept {
    return {rgb.r, rgb.g, rgb.b, 1};
}

/**
 * @brief Interpolate an ordered sequence with endpoint extension.
 * @param inputs Ramp with a scalar factor.
 * @return Linear interpolated color.
 */
Color Ramp(const Inputs& inputs) {
    const float x = inputs.Scalar("factor", 0.5f);
    if (!std::isfinite(x)) {
        throw std::domain_error("invalid ramp position");
    }
    if (!inputs.node_.ramp_) {
        return AsColor(glm::vec3{std::clamp(x, 0.f, 1.f)});
    }
    const auto& stops = *inputs.node_.ramp_;
    const auto  end   = std::ranges::upper_bound(stops, x, {}, &RampStop::position_);
    if (end == stops.begin() || end == stops.end()) {
        return end == stops.begin() ? stops.front().color_ : stops.back().color_;
    }
    const auto& a    = *(end - 1);
    const auto& b    = *end;
    const auto  mode = inputs.Property<std::string>("interpolation", "LINEAR");
    float       t    = (x - a.position_) / (b.position_ - a.position_);
    if (mode == "CONSTANT") {
        t = 0;
    } else if (mode == "SMOOTH") {
        t = t * t * (3 - 2 * t);
    }
    return {
        std::lerp(a.color_.r_, b.color_.r_, t),
        std::lerp(a.color_.g_, b.color_.g_, t),
        std::lerp(a.color_.b_, b.color_.b_, t),
        std::lerp(a.color_.a_, b.color_.a_, t)};
}

/**
 * @brief Evaluate a folded control or a varying map in its material domain.
 * @param node Frozen curve mapping and its prepared forward view.
 * @param channel Component index including the combined RGB channel.
 * @param x Coordinate in the original input domain.
 * @param forward Apply the sampled transfer when baking varying forward inputs.
 * @return Adjusted channel or the original value for an identity curve.
 */
float Curve(const ShaderNode& node, unsigned channel, float x, bool forward) noexcept {
    if (!node.curves_) {
        return x;
    }
    const auto& mapping = *node.curves_;
    if (forward && node.spatial_ && mapping.table_) {
        return mapping.Maps(channel) ? mapping.table_->Sample(channel, x) : x;
    }
    if (mapping.table_ && mapping.table_->trace_image_) {
        return CurveTable::MapsTraceLane(mapping, channel) ? mapping.table_->SampleTrace(channel, x)
                                                           : x;
    }
    return EvaluateCurve((*node.curves_)[channel], x);
}

/**
 * @brief Adjust hue and saturation in HSV, with a half-turn control representing no change.
 * @param inputs Color, tuning parameters and blend fraction.
 * @return Corrected linear color.
 */
Color AdjustHue(const Inputs& inputs) {
    const auto c   = Rgb(inputs, "color");
    auto       hsv = ToHsv(c);
    hsv.x += inputs.Scalar("hue", 0.5f) - 0.5f;
    hsv.y = std::clamp(hsv.y * inputs.Scalar("saturation", 1), 0.f, 1.f);
    hsv.z *= inputs.Scalar("value", 1);
    const auto adjusted = glm::mix(c, FromHsv(hsv), inputs.Scalar("factor", 1));
    return AsColor(glm::max(adjusted, glm::vec3{0.f}));
}
}

/**
 * @brief Detect implicit spatial inputs before uniform folding.
 * @param node Frozen operator with optional coordinate overrides.
 * @return True when the operator depends on the mesh UV domain.
 */
bool ReadsCoordinates(const ShaderNode& node) noexcept {
    const auto& type = node.type_;
    if (type == "whiteNoise" || type == "voronoi" || type == "noise") {
        const auto dimension = node.properties_.find("dimensions");
        if (dimension != node.properties_.end() &&
            std::get<std::string>(dimension->second) == "1D") {
            return false;
        }
    }
    return type == "coordinates" || type == "uvMap" || type == "image" ||
           ((type == "checker" || type == "noise" || type == "wave" || type == "gradient" ||
             type == "voronoi" || type == "gabor" || type == "brick" || type == "magic" ||
             type == "skyTexture" || (type == "environmentTexture" && node.image_) ||
             (type == "iesTexture" && node.ies_) || type == "whiteNoise") &&
            !node.inputs_.contains("vector") && !node.links_.contains("vector"));
}

/**
 * @brief Evaluate one operator for a constant expression or a texture sample.
 * @param inputs Current node and dependency values.
 * @param uv Coordinate in the unit square when no vector was supplied.
 * @param forward Filter spectral inputs for the raster path.
 * @param direction Optional world-space direction. Null when sampling a surface.
 * @return One numeric operand in scene-linear space.
 * @throws std::domain_error For invalid images or operators.
 */
Operand
EvaluateExpression(const Inputs& inputs, glm::vec2 uv, bool forward, const glm::vec3* direction) {
    const auto& node = inputs.node_;
    if (node.type_ == "color") {
        return node.outputs_.empty() ? Color{0.5f, 0.5f, 0.5f, 1}
                                     : std::get<Color>(node.outputs_.at("color"));
    }
    if (node.type_ == "number") {
        return node.outputs_.empty() ? 0.0f : std::get<float>(node.outputs_.at("value"));
    }
    if (node.type_ == "math" || node.type_ == "vectorMath") {
        return EvaluateMath(inputs);
    }
    if (node.type_ == "combine") {
        return glm::vec3{inputs.Scalar("x", 0), inputs.Scalar("y", 0), inputs.Scalar("z", 0)};
    }
    if (node.type_ == "separate") {
        return inputs.Vector("vector", glm::vec3{0});
    }
    if (node.type_ == "clamp") {
        const float a     = inputs.Scalar("min", 0);
        const float b     = inputs.Scalar("max", 1);
        const float value = inputs.Scalar("value", 1);
        return a > b && inputs.Property<std::string>("limits", "MINMAX") == "RANGE"
                   ? std::clamp(value, b, a)
                   : std::min(std::max(value, a), b);
    }
    if (node.type_ == "mixColor") {
        return MixColor(inputs);
    }
    const auto& type = node.type_;
    if (type == "blackbody") {
        return AsColor(
            BlackbodyColor(inputs.Scalar("temperature", 6500), forward && node.spatial_));
    }
    if (type == "wavelength") {
        return AsColor(WavelengthColor(inputs.Scalar("wavelength", 500), forward));
    }
    if (type == "colorRamp") {
        return Ramp(inputs);
    }
    if (type == "mapRange") {
        const float a    = inputs.Scalar("fromMin", 0);
        const float b    = inputs.Scalar("fromMax", 1);
        float       t    = a == b ? 0 : (inputs.Scalar("value", 0) - a) / (b - a);
        const auto  mode = inputs.Property<std::string>("interpolation", "LINEAR");
        if (inputs.Property("saturate", true) || mode != "LINEAR") {
            t = std::clamp(t, 0.f, 1.f);
        }
        if (mode == "SMOOTH") {
            t = t * t * (3 - 2 * t);
        } else if (mode == "SMOOTHER") {
            t = t * t * t * (t * (6 * t - 15) + 10);
        }
        return std::lerp(inputs.Scalar("toMin", 0), inputs.Scalar("toMax", 1), t);
    }
    if (type == "invert") {
        const auto c = Rgb(inputs, "color");
        return AsColor(glm::mix(c, 1.f - c, std::clamp(inputs.Scalar("factor", 1), 0.f, 1.f)));
    }
    if (type == "gamma") {
        const auto c     = Rgb(inputs, "color");
        const auto gamma = inputs.Scalar("gamma", 1);
        if (gamma == 0.f) {
            return Color{1, 1, 1};
        }
        const auto evaluate = [gamma](float x) { return x > 0 ? std::pow(x, gamma) : x; };
        return Color{evaluate(c.r), evaluate(c.g), evaluate(c.b)};
    }
    if (type == "brightnessContrast") {
        const auto contrast = inputs.Scalar("contrast", 0);
        return AsColor(glm::max(
            (1 + contrast) * Rgb(inputs, "color") + inputs.Scalar("brightness", 0) -
                0.5f * contrast,
            0.f));
    }
    if (type == "hueSaturation") {
        return AdjustHue(inputs);
    }
    if (type == "luminance") {
        return glm::dot(Rgb(inputs, "color"), glm::vec3{0.2126f, 0.7152f, 0.0722f});
    }
    if (type == "separateColor") {
        return Rgb(inputs, "color");
    }
    if (type == "combineColor") {
        return Color{inputs.Scalar("red", 0), inputs.Scalar("green", 0), inputs.Scalar("blue", 0)};
    }
    if (type == "floatCurve") {
        const float x = inputs.Scalar("value", 0);
        return glm::mix(x, Curve(node, 0, x, forward), inputs.Scalar("factor", 1));
    }
    if (type == "colorCurve" || type == "vectorCurve") {
        const bool rgb      = type == "colorCurve";
        const auto v        = rgb ? Rgb(inputs, "color") : inputs.Vector("vector", glm::vec3{0});
        auto       adjusted = v;
        for (int i = 0; i < 3; ++i) {
            adjusted[i] = Curve(node, i, rgb ? Curve(node, 3, v[i], forward) : v[i], forward);
        }
        adjusted = glm::mix(v, adjusted, inputs.Scalar("factor", 1));
        if (rgb) {
            return AsColor(adjusted);
        }
        return adjusted;
    }
    if (type == "squeeze") {
        const float d = inputs.Scalar("value", 0) - inputs.Scalar("center", 0);
        return 1.f / (1.f + std::exp(-d * inputs.Scalar("width", 1)));
    }
    if (type == "mix") {
        return MixValues(inputs);
    }
    if (type == "normal") {
        auto n = inputs.Property("direction", glm::vec3{0, 0, 1});
        if (glm::dot(n, n) > 0) {
            n = glm::normalize(n);
        }
        auto incoming = inputs.Vector("normal", {0, 0, 1});
        if (glm::dot(incoming, incoming) > 0) {
            incoming = glm::normalize(incoming);
        }
        return glm::vec4{n, glm::dot(n, incoming)};
    }
    if (type == "coordinates" && direction) {
        return WorldCoordinates{uv, WorldCoordinates::Generated(*direction)};
    }
    if (type == "coordinates" || type == "uvMap") {
        return glm::vec3{uv, 0};
    }
    if (type == "lightFalloff") {
        /*
         * Forward shading and distant backgrounds have no finite path segment.
         * All three sockets carry the unmodified input in those contexts.
         */
        return inputs.Scalar("strength", 100.f);
    }
    if (type == "iesTexture") {
        const float gain = inputs.Scalar("strength", 1.f);
        if (!node.ies_) {
            return 100.f * gain;
        }
        if (!direction && !node.links_.contains("vector") && !node.inputs_.contains("vector")) {
            throw std::domain_error("A mesh IES Texture needs an explicit direction");
        }
        return gain *
               node.ies_->Sample(inputs.Vector("vector", direction ? *direction : glm::vec3{0}));
    }
    if (type == "skyTexture") {
        if (!direction && !node.links_.contains("vector") && !node.inputs_.contains("vector")) {
            throw std::domain_error("Generated sky directions need a surface hit or world ray");
        }
        const auto fallback = direction ? WorldCoordinates::Generated(*direction) : glm::vec3{0.f};
        return AsColor(node.sky_->Evaluate(inputs.Vector("vector", fallback), forward));
    }
    if (type == "environmentTexture") {
        if (!node.image_) {
            return Color{1, 0, 1};
        }
        if (!direction && !node.links_.contains("vector") && !node.inputs_.contains("vector")) {
            throw std::domain_error("A mesh Environment Texture needs an explicit direction");
        }
        const auto vector = inputs.Vector("vector", direction ? *direction : glm::vec3{0});
        const auto option = [&](std::string_view key, std::string_view fallback) {
            const auto it = node.properties_.find(key);
            return it == node.properties_.end()
                       ? fallback
                       : std::string_view{std::get<std::string>(it->second)};
        };
        const bool mirror = option("projection", "EQUIRECTANGULAR") == "MIRROR_BALL";
        const auto filter = option("interpolation", "LINEAR");
        return SamplePanorama(*node.image_, vector, mirror, filter, forward);
    }
    auto p = inputs.Vector(
        "vector",
        type == "radialTiling" || type == "mapping" || type == "vectorRotate" ? glm::vec3{0}
        : direction                                                           ? *direction
                                                                              : glm::vec3{uv, 0});
    if (type == "magic") {
        return MagicPattern(inputs, p);
    }
    if (type == "radialTiling") {
        return RadialPattern(inputs, glm::vec2{p});
    }
    if (type == "vectorRotate") {
        /*
         * Inverting XYZ rotations also reverses their order. The transpose
         * is exact for this orthonormal basis, even for off-center pivots.
         */
        const auto mode    = inputs.Property<std::string>("rotationType", "AXIS_ANGLE");
        const auto center  = inputs.Vector("center", glm::vec3{0});
        const bool inverse = inputs.Property("invert", false);
        if (mode == "EULER_XYZ") {
            const auto basis = EulerBasis(inputs.Vector("rotation", glm::vec3{0}));
            return center + (inverse ? glm::transpose(basis) : basis) * (p - center);
        }

        /*
         * Principal axes ignore a previously authored free axis.
         */
        const auto axis = mode == "X_AXIS"   ? glm::vec3{1, 0, 0}
                          : mode == "Y_AXIS" ? glm::vec3{0, 1, 0}
                          : mode == "Z_AXIS" ? glm::vec3{0, 0, 1}
                                             : inputs.Vector("axis", {0, 0, 1});
        if (glm::dot(axis, axis) == 0) {
            return p;
        }
        const float angle = inputs.Scalar("angle", 0.f);
        return center +
               glm::mat3{glm::rotate(glm::mat4{1}, inverse ? -angle : angle, axis)} * (p - center);
    }
    if (type == "mapping") {
        /*
         * Transform normals by the inverse transpose. A zero scale removes
         * its component instead of introducing an infinity.
         */
        const auto mode     = inputs.Property<std::string>("transform", "POINT");
        const auto rotation = EulerBasis(inputs.Vector("rotation", glm::vec3{0}));
        const auto scale    = inputs.Vector("scale", glm::vec3{1});
        const auto unscale  = [&](glm::vec3 v) {
            for (int i = 0; i < 3; ++i) {
                v[i] = scale[i] == 0.f ? 0.f : v[i] / scale[i];
            }
            return v;
        };
        if (mode == "TEXTURE") {
            return unscale(glm::transpose(rotation) * (p - inputs.Vector("offset", glm::vec3{0})));
        }
        if (mode == "NORMAL") {
            const auto n = rotation * unscale(p);
            return glm::dot(n, n) > 0 ? glm::normalize(n) : glm::vec3{0};
        }
        const auto transformed = rotation * (p * scale);
        return mode == "VECTOR" ? transformed : transformed + inputs.Vector("offset", glm::vec3{0});
    }
    if (type == "image" && node.image_) {
        /*
         * An explicit Vector replaces the texture view's transform, just as
         * it does for native bindings. Its coordinates are already in image space.
         */
        const bool  hasVector = node.links_.contains("vector") || node.inputs_.contains("vector");
        const auto& image     = hasVector ? Texture::ImageSource(node.image_) : node.image_;
        const auto  texel     = SampleMaterialTexture(*image, glm::vec2{p});
        return Color{texel.r, texel.g, texel.b, texel.a};
    }
    if (type == "whiteNoise") {
        return WhitePattern({p, inputs.Scalar("w", 0.f)}, inputs.Dimensions(), node.needs_color_);
    }
    if (type == "gradient") {
        const auto shape = inputs.Property<std::string>("shape", "LINEAR");
        if (shape == "RADIAL") {
            return std::atan2(p.y, p.x) / (2 * std::numbers::pi_v<float>)+0.5f;
        }
        if (shape == "SPHERICAL" || shape == "QUADRATIC_SPHERE") {
            const float radius = std::max(0.999999f - glm::length(p), 0.f);
            return shape == "SPHERICAL" ? radius : radius * radius;
        }
        const float u = std::clamp(shape == "DIAGONAL" ? (p.x + p.y) * 0.5f : p.x, 0.f, 1.f);
        return shape == "EASING" ? u * u * (3 - 2 * u) : shape == "QUADRATIC" ? u * u : u;
    }
    if (type == "voronoi") {
        return CellPattern(inputs, p);
    }
    const float scale = inputs.Scalar("scale", 5);
    p *= scale;
    if (type == "gabor") {
        return GaborPattern(inputs, p);
    }
    if (type == "brick") {
        return BrickPattern(inputs, p);
    }
    if (type == "checker") {
        const auto cells = glm::floor((p + kCheckerBias) * kCheckerShrink);
        const bool odd   = std::fmod(std::abs(cells.x + cells.y + cells.z), 2.f) > 0;
        const auto rgb   = !odd ? Rgb(inputs, "colorB", {0.2f, 0.2f, 0.2f})
                                : Rgb(inputs, "colorA", {0.8f, 0.8f, 0.8f});
        return glm::vec4{rgb, odd ? 1.f : 0.f};
    }
    if (type == "noise") {
        return GradientPattern(
            inputs,
            {p, inputs.Scalar("w", 0) * scale},
            inputs.Scalar("distortion", 0),
            node.needs_color_);
    }
    if (type == "wave") {
        const bool rings   = inputs.Property<std::string>("shape", "BANDS") == "RINGS";
        const auto axis    = inputs.Property<std::string>("axis", rings ? "SPHERICAL" : "X");
        const auto profile = inputs.Property<std::string>("profile", "SIN");
        const auto index   = axis == "X" ? 0 : axis == "Y" ? 1 : 2;
        p                  = (p + 1e-6f) * 0.999999f;
        float phase        = inputs.Scalar("phase", 0);
        if (rings) {
            if (axis != "SPHERICAL") {
                p[index] = 0;
            }
            phase += 20 * glm::length(p);
        } else {
            phase += axis == "DIAGONAL" ? 10 * (p.x + p.y + p.z) : 20 * p[index];
        }
        const float distortion = inputs.Scalar("distortion", 0);
        if (distortion != 0) {
            phase +=
                distortion *
                (2 * GradientPattern(inputs, {p * inputs.Scalar("detailScale", 1), 0}, 0, false).w -
                 1);
        }
        const float cycles = phase / (2 * std::numbers::pi_v<float>);
        if (profile == "SAW") {
            return glm::fract(cycles);
        }
        if (profile == "TRI") {
            return 2 * std::abs(cycles - std::floor(cycles + 0.5f));
        }
        return 0.5f - 0.5f * std::cos(phase);
    }
    throw std::domain_error("missing numeric expression or texture for " + type);
}

}
