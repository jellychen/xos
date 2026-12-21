/**
 * @file post-effect.cc
 * @brief Initializes image effects and their user-facing controls.
 */

#include "post-effect.h"
#include "effect-validation.h"
#include "pass/cube-texture-layer.h"
#include "pass/mask-geometry.h"
#include "../scene/cube-texture.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace XOS::Nerion {

/**
 * @brief Validate and retain inputs for a custom image stage.
 * @param options Program and application values stored in the submitted effect.
 * @return A shader effect with immutable input snapshots.
 */
PostEffect PostEffect::Shader(const ShaderOptions& options) {
    if (!options.program_ || !std::ranges::all_of(options.uniforms_, [](const auto& vector) {
            return std::ranges::all_of(vector, [](float value) { return std::isfinite(value); });
        })) {
        throw std::invalid_argument("NXR Shader needs a program and finite uniforms");
    }
    PostEffect effect{SHADER};
    effect.payload_ = std::make_shared<const ShaderOptions>(options);
    return effect;
}

/**
 * @brief Return the shader options without copying their texture or source ownership.
 * @return Borrowed settings or an empty owner.
 */
const std::shared_ptr<const ShaderOptions>& PostEffect::ShaderSettings() const noexcept {
    static const std::shared_ptr<const ShaderOptions> empty;
    const auto* options = std::get_if<std::shared_ptr<const ShaderOptions>>(&payload_);
    return options ? *options : empty;
}

/**
 * @brief Record validated parameters for a SceneView's SSAO stage.
 * @param options Output type, kernel size and scene-depth controls.
 * @return Effect that requires retained mesh geometry inputs.
 */
PostEffect PostEffect::Ssao(const SsaoOptions& options) {
    Detail::ValidateSsao(options);
    PostEffect effect{SSAO};
    effect.payload_ = options;
    return effect;
}

/**
 * @brief Borrow the settings saved in an SSAO effect.
 * @return The configuration, or null if this effect has another payload.
 */
const SsaoOptions* PostEffect::SsaoSettings() const noexcept {
    return std::get_if<SsaoOptions>(&payload_);
}

/**
 * @brief Build an effect for spiral SAO with depth-limited filtering.
 * @param options Application-selected obscurance and blur controls.
 * @return Validated Scene or SceneView post-effect.
 */
PostEffect PostEffect::Sao(const SaoOptions& options) {
    Detail::ValidateSao(options);
    PostEffect effect{SAO};
    effect.payload_ = options;
    return effect;
}

/**
 * @brief Borrow the spiral SAO configuration recorded by the factory.
 * @return Settings valid while this effect is alive, or null for other effect kinds.
 */
const SaoOptions* PostEffect::SaoSettings() const noexcept {
    return std::get_if<SaoOptions>(&payload_);
}

/**
 * @brief Validate and copy the horizon and filter settings for a SceneView effect.
 * @param options User-selected GTAO controls and output.
 * @return Effect that can be inserted into an ordered SceneView stack.
 */
PostEffect PostEffect::Gtao(const GtaoOptions& options) {
    Detail::ValidateGtao(options);
    PostEffect effect{GTAO};
    effect.payload_ = std::make_shared<const GtaoOptions>(options);
    return effect;
}

/**
 * @brief Access the settings retained by the GTAO factory.
 * @return The options for a GTAO effect, or null for another effect.
 */
const GtaoOptions* PostEffect::GtaoSettings() const noexcept {
    const auto* value = std::get_if<std::shared_ptr<const GtaoOptions>>(&payload_);
    return value ? value->get() : nullptr;
}

/**
 * @brief Validate and capture the screen-space reflection configuration.
 * @param options Reflection tracing, filtering and output controls.
 * @return Effect using the SceneView's retained mesh guide.
 */
PostEffect PostEffect::Ssr(const SsrOptions& options) {
    Detail::ValidateSsr(options);
    PostEffect effect{SSR};
    effect.payload_ = std::make_shared<const SsrOptions>(options);
    return effect;
}

/**
 * @brief Access the configuration of a screen-space reflection effect.
 * @return Stored options valid while this effect lives, or null for a different effect.
 */
const SsrOptions* PostEffect::SsrSettings() const noexcept {
    const auto* value = std::get_if<std::shared_ptr<const SsrOptions>>(&payload_);
    return value ? value->get() : nullptr;
}

/**
 * @brief Validate and retain a configurable OutlinePass in a SceneView stack.
 * @param options Selection and appearance of the outline.
 * @return Effect with shared immutable settings.
 */
PostEffect PostEffect::Outline(const OutlineOptions& options) {
    Detail::ValidateOutline(options);
    PostEffect effect{OUTLINE};
    effect.payload_ = std::make_shared<const OutlineOptions>(options);
    return effect;
}

/**
 * @brief Access the selection and style captured by the Outline factory.
 * @return Shared immutable options, or empty when the factory was not used.
 */
const std::shared_ptr<const OutlineOptions>& PostEffect::OutlineSettings() const noexcept {
    static const std::shared_ptr<const OutlineOptions> empty;
    const auto* settings = std::get_if<std::shared_ptr<const OutlineOptions>>(&payload_);
    return settings ? *settings : empty;
}

/**
 * @brief Record a live mask scene and camera for subsequent effects in the same stack.
 * @param scene Borrowed scene supplying geometry coverage.
 * @param camera Borrowed projection and layer selection.
 * @param inverse Select the region outside the geometry.
 * @param clear Reset all coverage before drawing when true.
 * @return Effect marker that rasterizes the mask during composition.
 */
PostEffect PostEffect::Mask(const Scene& scene, const Camera& camera, bool inverse, bool clear) {
    PostEffect effect{MASK};
    effect.payload_ = std::make_shared<const Detail::MaskGeometry>(scene, camera, inverse, clear);
    return effect;
}

/**
 * @brief End the current effect mask without changing the color image.
 * @return Marker that disables masking for the remainder of the stack or until the next mask.
 */
PostEffect PostEffect::ClearMask() noexcept {
    return CLEAR_MASK;
}

/**
 * @brief Read the borrowed scene and camera for a mask marker.
 * @return Configuration valid for the lifetime of this effect, or null for other effects.
 */
const Detail::MaskGeometry* PostEffect::MaskSettings() const noexcept {
    const auto* settings = std::get_if<std::shared_ptr<const Detail::MaskGeometry>>(&payload_);
    return settings ? settings->get() : nullptr;
}

/**
 * @brief Record glitch options by value, deferring map construction until the effect is used.
 * @param options Seed, map size and mode for the new effect.
 * @return Effect suitable for an ordered post-processing stack.
 */
PostEffect PostEffect::Glitch(const GlitchOptions& options) {
    if (options.displacement_size_ < 1 || options.displacement_size_ > 512) {
        throw std::invalid_argument("Glitch displacement dimensions must be in [1, 512]");
    }
    PostEffect effect{GLITCH};
    effect.payload_ = options;
    return effect;
}

/**
 * @brief Read the configured seed and mode without copying the effect.
 * @return Immutable settings borrowed from this effect or the static defaults.
 */
const GlitchOptions& PostEffect::GlitchSettings() const noexcept {
    static constexpr GlitchOptions kDefaults{};
    const auto*                    options = std::get_if<GlitchOptions>(&payload_);
    return options ? *options : kDefaults;
}

/**
 * @brief Applies the effect with defaults matching the reference shader where available.
 * @param kind Shader effect variant to configure.
 */
PostEffect::PostEffect(Kind kind) noexcept : kind_(kind) {
    switch (kind) {
    case VIGNETTE:      *this = Vignette(); break;
    case SEPIA:         *this = Sepia(); break;
    case RGB_SHIFT:     *this = RgbShift(); break;
    case DOT_SCREEN:    *this = DotScreen(); break;
    case PIXELATE:      *this = Pixelate(); break;
    case SOBEL:         *this = Sobel(); break;
    case COLORIFY:      *this = Colorify(); break;
    case GAUSSIAN_BLUR: *this = GaussianBlur(); break;
    case BLOOM:         *this = Bloom(); break;
    case FILM:          *this = Film(); break;
    case AFTERIMAGE:    *this = Afterimage(); break;
    case BOKEH:         *this = Bokeh(); break;
    case UNREAL_BLOOM:  *this = UnrealBloom(); break;
    default:            break;
    }
}

/**
 * @brief Darkens the image away from its center. Offset scales the vignette radius.
 * @param offset Scale used when computing the distance from the image center.
 * @param darkness Strength of edge darkening.
 * @return Configured effect ready to append to a post-processing stack.
 */
PostEffect PostEffect::Vignette(float offset, float darkness) noexcept {
    return {
        VIGNETTE, {offset, darkness}
    };
}

/**
 * @brief Applies the sepia matrix, using amount to interpolate from identity.
 * @param amount Strength of the configured effect.
 * @return Configured effect ready to append to a post-processing stack.
 */
PostEffect PostEffect::Sepia(float amount) noexcept {
    return {SEPIA, {amount}};
}

/**
 * @brief Shifts red and blue in opposite directions by a UV distance and angle in radians.
 * @param amount Strength of the configured effect.
 * @param angle Angle in radians.
 * @return Configured effect ready to append to a post-processing stack.
 */
PostEffect PostEffect::RgbShift(float amount, float angle) noexcept {
    return {
        RGB_SHIFT, {amount, angle}
    };
}

/**
 * @brief Adjusts brightness and contrast by signed amounts in [-1, 1].
 * @param brightness Signed brightness adjustment in the range [-1, 1].
 * @param contrast Signed contrast adjustment in the range [-1, 1].
 * @return Configured effect ready to append to a post-processing stack.
 */
PostEffect PostEffect::BrightnessContrast(float brightness, float contrast) noexcept {
    return {
        BRIGHTNESS_CONTRAST, {brightness, contrast}
    };
}

/**
 * @brief Rotates hue by half-turns and adjusts saturation with a signed amount in [-1, 1].
 * @param hue Hue rotation expressed in half-turns.
 * @param saturation Signed saturation adjustment in the range [-1, 1].
 * @return Configured effect ready to append to a post-processing stack.
 */
PostEffect PostEffect::HueSaturation(float hue, float saturation) noexcept {
    return {
        HUE_SATURATION, {hue, saturation}
    };
}

/**
 * @brief Rotates a dot grid by a radian angle and scales it in pixel space.
 * @param scale Scale factors for the operation.
 * @param angle Angle in radians.
 * @return Configured effect ready to append to a post-processing stack.
 */
PostEffect PostEffect::DotScreen(float scale, float angle) noexcept {
    return {
        DOT_SCREEN, {scale, angle}
    };
}

/**
 * @brief Samples the centers of square image cells of the specified pixel size.
 * @param pixels Width and height of a square image cell in pixels.
 * @return Configured effect ready to append to a post-processing stack.
 */
PostEffect PostEffect::Pixelate(float pixels) noexcept {
    return {PIXELATE, {pixels}};
}

/**
 * @brief Applies Sobel luminance edges with the given output gain.
 * @param strength Gain applied to the detected edge magnitude.
 * @return Configured effect ready to append to a post-processing stack.
 */
PostEffect PostEffect::Sobel(float strength) noexcept {
    return {SOBEL, {strength}};
}

/**
 * @brief Maps image luminance to a linear RGB tint.
 * @param red Red channel of the linear tint.
 * @param green Green channel of the linear tint.
 * @param blue Blue channel of the linear tint.
 * @return Configured effect ready to append to a post-processing stack.
 */
PostEffect PostEffect::Colorify(float red, float green, float blue) noexcept {
    return {
        COLORIFY, {red, green, blue}
    };
}

/**
 * @brief Blurs along a pixel-space axis. Chain horizontal and vertical passes for a 2D blur.
 * @param stepX Horizontal offset between samples in pixels.
 * @param stepY Vertical offset between samples in pixels.
 * @return Configured effect ready to append to a post-processing stack.
 */
PostEffect PostEffect::GaussianBlur(float stepX, float stepY) noexcept {
    return {
        GAUSSIAN_BLUR, {stepX, stepY}
    };
}

/**
 * @brief Builds a BloomPass-style glow. A divisor of 1 uses the reference extent.
 * @param strength Multiplier of the blurred image added to the original.
 * @param sigma Standard deviation of the Gaussian kernel.
 * @param resolutionDivisor Use 2 or 4 to reduce intermediate resolution and sampling cost.
 * @return Configured effect ready to append to a post-processing stack.
 */
PostEffect PostEffect::Bloom(float strength, float sigma, unsigned resolutionDivisor) noexcept {
    return {
        BLOOM, {strength, sigma, static_cast<float>(resolutionDivisor)}
    };
}

/**
 * @brief Adds film grain using the submission's monotonic time. Grayscale uses linear luma.
 * @param intensity Amplitude of the film-grain effect.
 * @param grayscale Whether to convert the result to linear luminance.
 * @return Configured effect ready to append to a post-processing stack.
 */
PostEffect PostEffect::Film(float intensity, bool grayscale) noexcept {
    return {
        FILM, {intensity, grayscale ? 1.0f : 0.0f, 0, 1}
    };
}

/**
 * @brief Freezes film grain at a time in seconds for repeatable captures.
 * @param seconds Fixed time in seconds used to seed the grain pattern.
 * @param intensity Amplitude of the film-grain effect.
 * @param grayscale Whether to convert the result to linear luminance.
 * @return Configured effect ready to append to a post-processing stack.
 */
PostEffect PostEffect::FilmAt(float seconds, float intensity, bool grayscale) noexcept {
    return {
        FILM, {intensity, grayscale ? 1.0f : 0.0f, seconds, 0}
    };
}

/**
 * @brief Retain decaying traces at this position of the post-process stack.
 * @param damping Multiplier for one successful composition, between 0 and 1.
 * @return Configured temporal effect.
 */
PostEffect PostEffect::Afterimage(float damping) noexcept {
    return {AFTERIMAGE, {damping}};
}

/**
 * @brief Configure a depth-of-field pass for a single camera.
 * @param focus Distance to the sharp plane in scene units.
 * @param aperture Blur per unit of defocus.
 * @param maxBlur Upper bound on the blur radius in screen space.
 * @return Configured depth-of-field effect.
 */
PostEffect PostEffect::Bokeh(float focus, float aperture, float maxBlur) noexcept {
    return {
        BOKEH, {focus, aperture, maxBlur}
    };
}

/**
 * @brief Configure multi-scale bloom using the reference's white tint at every scale.
 * @param strength Additive intensity.
 * @param radius Balance between the finer and wider halos.
 * @param threshold Minimum scene-linear luminance.
 * @return Configured effect with no allocation for tint storage.
 */
PostEffect PostEffect::UnrealBloom(float strength, float radius, float threshold) noexcept {
    return {
        UNREAL_BLOOM, {strength, radius, threshold}
    };
}

/**
 * @brief Copy the artist's per-level tints once when constructing the effect.
 * @param options Settings for the bright pass and the five contributing blur levels.
 * @return Configured effect independent of the caller's option lifetime.
 */
PostEffect PostEffect::UnrealBloom(const UnrealBloomOptions& options) {
    auto effect     = UnrealBloom(options.strength_, options.radius_, options.threshold_);
    effect.payload_ = std::make_shared<const BloomTints>(options.tints_);
    return effect;
}

/**
 * @brief Store a color lookup for repeated grading on any native backend.
 * @param lookup Immutable shared table to sample.
 * @param intensity Original-to-graded blend factor.
 * @return Configured grading effect.
 */
PostEffect PostEffect::Lut(std::shared_ptr<const ColorLut> lookup, float intensity) {
    if (!lookup || !std::isfinite(intensity)) {
        throw std::invalid_argument("Color LUT pass requires a lookup and a finite intensity");
    }
    PostEffect effect{LUT, {intensity}};
    effect.payload_ = std::move(lookup);
    return effect;
}

/**
 * @brief Use the HalftonePass defaults without allocating an option payload.
 * @return Effect for the caller's selected stack position.
 */
PostEffect PostEffect::Halftone() noexcept {
    return {HALFTONE_EFFECT};
}

/**
 * @brief Retain custom settings for repeated rendering.
 * @param options Controls in pixel units, radians and blend fractions.
 * @return Configured halftone effect.
 * @throws std::invalid_argument If spacing, scatter, blend or enum values are invalid.
 */
PostEffect PostEffect::Halftone(const HalftoneOptions& options) {
    using Shape = HalftoneOptions::Shape;
    using Blend = HalftoneOptions::Blend;
    // Bound the screen pitch to keep subpixel division and the sample ring well-conditioned.
    if (!std::isfinite(options.radius_) || options.radius_ < 0.001f || options.radius_ > 16384 ||
        !std::ranges::all_of(
            options.rotations_, [](float angle) { return std::isfinite(angle); }) ||
        !std::isfinite(options.scatter_) || options.scatter_ < 0 || options.scatter_ > 1 ||
        !std::isfinite(options.blending_) || options.blending_ < 0 || options.blending_ > 1 ||
        options.shape_ < Shape::DOT || options.shape_ > Shape::DIAMOND ||
        options.blend_ < Blend::LINEAR || options.blend_ > Blend::DARKER) {
        throw std::invalid_argument("Invalid NXR Halftone controls");
    }
    auto effect     = Halftone();
    effect.payload_ = std::make_shared<const HalftoneOptions>(options);
    return effect;
}

/**
 * @brief Select either immutable custom Halftone settings or the built-in defaults.
 * @return Borrowed settings for planning and validation.
 */
const HalftoneOptions& PostEffect::HalftoneSettings() const noexcept {
    static constexpr HalftoneOptions kDefaults{};
    const auto* custom = std::get_if<std::shared_ptr<const HalftoneOptions>>(&payload_);
    return custom && *custom ? **custom : kDefaults;
}

/**
 * @brief Stretch a texture over the current View or the fully composited frame.
 * @param texture Immutable source to retain in the effect stack.
 * @param opacity Zero skips the pass, fractional values blend and one replaces the image.
 * @param premultiplied Whether the source RGB already includes its alpha.
 * @return Configured texture overlay.
 */
PostEffect PostEffect::TextureOverlay(
    const std::shared_ptr<const Texture>& texture,
    float                                 opacity,
    bool                                  premultiplied) {
    if (!texture || !std::isfinite(opacity) || opacity < 0 || opacity > 1) {
        throw std::invalid_argument("Invalid NXR TextureOverlay texture or opacity");
    }
    PostEffect effect{
        TEXTURE_OVERLAY, {opacity, premultiplied ? 1.0f : 0.0f}
    };
    effect.payload_ = texture;
    return effect;
}

/**
 * @brief Capture the current GPU image at this position in the effect stack.
 * @param capture Shared logical destination owned by this effect until removed.
 * @return Marker recording a color transfer, leaving the stack input unchanged.
 */
PostEffect PostEffect::Save(const PostCapture& capture) noexcept {
    PostEffect effect{SAVE};
    effect.payload_ = capture;
    return effect;
}

/**
 * @brief Use the latest saved image as a premultiplied GPU overlay.
 * @param capture Shared capture identity on the rendering device.
 * @param opacity Blend amount in [0, 1], with one replacing the stack input.
 * @return Overlay that skips missing captures.
 */
PostEffect PostEffect::TextureOverlay(const PostCapture& capture, float opacity) {
    if (!std::isfinite(opacity) || opacity < 0 || opacity > 1) {
        throw std::invalid_argument("Invalid NXR captured texture opacity");
    }
    PostEffect effect{
        CAPTURE_OVERLAY, {opacity, 1}
    };
    effect.payload_ = capture;
    return effect;
}

/**
 * @brief Borrow the renderer-neutral identity of a saved image.
 * @return Shared identity, or null if this effect has no capture binding.
 */
const PostCapture* PostEffect::CaptureResource() const noexcept {
    return std::get_if<PostCapture>(&payload_);
}

/**
 * @brief Borrow the texture without copying its owner on the submission path.
 * @return The configured resource, or an empty owner for another effect.
 */
const std::shared_ptr<const Texture>& PostEffect::OverlayTexture() const noexcept {
    static const std::shared_ptr<const Texture> kEmpty;
    if (const auto* cube = CubeLayer()) {
        return cube->cube_->Atlas();
    }
    const auto* texture = std::get_if<std::shared_ptr<const Texture>>(&payload_);
    return kind_ == TEXTURE_OVERLAY && texture ? *texture : kEmpty;
}

/**
 * @brief Store the camera binding and immutable cube for future frames.
 * @param camera Borrowed perspective camera.
 * @param texture Six-face cube texture.
 * @param opacity Requested scene layer coverage.
 * @return Configured effect for the View or frame.
 */
PostEffect PostEffect::CubeMap(
    const PerspectiveCamera&                  camera,
    const std::shared_ptr<const CubeTexture>& texture,
    float                                     opacity) {
    if (!texture || !texture->Atlas() || !std::isfinite(opacity) || opacity < 0 || opacity > 1) {
        throw std::invalid_argument("Invalid NXR CubeMap texture or opacity");
    }
    PostEffect effect{
        CUBE_TEXTURE, {opacity, 0, 0, 0}
    };
    effect.payload_ = std::make_shared<const Detail::CubeTextureLayer>(texture, &camera);
    return effect;
}

/**
 * @brief Locate the cube layer settings along with their retained texture.
 * @return Borrowed cube configuration or null.
 */
const Detail::CubeTextureLayer* PostEffect::CubeLayer() const noexcept {
    const auto* cube = std::get_if<std::shared_ptr<const Detail::CubeTextureLayer>>(&payload_);
    return kind_ == CUBE_TEXTURE && cube ? cube->get() : nullptr;
}

}  // namespace XOS::Nerion
