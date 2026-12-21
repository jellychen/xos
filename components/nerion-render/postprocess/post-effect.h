/**
 * @file post-effect.h
 * @brief GPU effects that can run on a View image or the composited frame.
 */

#ifndef NXR_RENDER_POSTPROCESS_POST_EFFECT_H
#define NXR_RENDER_POSTPROCESS_POST_EFFECT_H

#include "glitch-options.h"
#include "gtao-options.h"
#include "halftone-options.h"
#include "outline-options.h"
#include "post-capture.h"
#include "sao-options.h"
#include "shader-options.h"
#include "ssao-options.h"
#include "ssr-options.h"
#include "unreal-bloom-options.h"

#include <array>
#include <memory>
#include <variant>

// Win32 GDI uses the same spelling. Preserve it for the host and keep the old enum value.
#pragma push_macro("HALFTONE")
#undef HALFTONE

namespace XOS::Nerion {

class ColorLut;
class Camera;
class CubeTexture;
class PerspectiveCamera;
class Scene;
class Texture;

namespace Detail {
struct CubeTextureLayer;
struct MaskGeometry;
}

/**
 * @brief One configurable image effect in Scene, View, or frame composition order.
 */
struct PostEffect {
    /**
     * @brief Shader selectors shared by Metal and the GLSL backends.
     */
    enum Kind : unsigned {
        /**
         * @brief Blends luma edges with the reference FXAA search.
         */
        FXAA = 0,

        /**
         * @brief Applies quadratic darkening around the center.
         */
        VIGNETTE = 1,

        /**
         * @brief Applies a sepia color matrix.
         */
        SEPIA = 2,

        /**
         * @brief Offsets red and blue samples in opposite directions.
         */
        RGB_SHIFT = 3,

        /**
         * @brief Displays linear Rec.709 luminance.
         */
        LUMINOSITY = 4,

        /**
         * @brief Adjusts brightness and contrast about mid-gray.
         */
        BRIGHTNESS_CONTRAST = 5,

        /**
         * @brief Rotates hue and adjusts saturation.
         */
        HUE_SATURATION = 6,

        /**
         * @brief Modulates image tones with a rotated dot grid.
         */
        DOT_SCREEN = 7,

        /**
         * @brief Samples one value per square pixel cell.
         */
        PIXELATE = 8,

        /**
         * @brief Displays the magnitude of a Sobel luminance gradient.
         */
        SOBEL = 9,

        /**
         * @brief Multiplies luminance by a configurable RGB tint.
         */
        COLORIFY = 10,

        /**
         * @brief Applies a nine-tap blur along one configured axis.
         */
        GAUSSIAN_BLUR = 11,

        /**
         * @brief Blurs the input in both axes and adds the result back to the original image.
         */
        BLOOM = 12,

        /**
         * @brief Internal separable convolution scheduled by BLOOM.
         */
        BLOOM_CONVOLUTION = 13,

        /**
         * @brief Adds animated film grain, with optional conversion to luminance.
         */
        FILM = 14,

        /**
         * @brief Apply the renderer's tone mapping and output color space at this frame stack
         * position.
         */
        OUTPUT = 15,

        /**
         * @brief Preserve decaying traces of previous images at this stack position.
         */
        AFTERIMAGE = 16,

        /**
         * @brief Blur a 3D View according to its distance from the focal plane.
         */
        BOKEH = 17,

        /**
         * @brief Extract bright radiance and add a five-scale Gaussian halo.
         */
        UNREAL_BLOOM = 18,

        /**
         * @brief Internal half-resolution extraction used by Unreal Bloom.
         */
        UNREAL_BLOOM_EXTRACT = 19,

        /**
         * @brief Internal Gaussian pass with paired bilinear taps.
         */
        UNREAL_BLOOM_BLUR = 20,

        /**
         * @brief Apply Three.js SMAA 1x Medium. Place before OUTPUT in the final frame stack.
         */
        SMAA = 21,

        /**
         * @brief Internal color and coverage edge detector used by SMAA.
         */
        SMAA_EDGES = 22,

        /**
         * @brief Apply a three-dimensional RGB lookup provided through Lut().
         */
        LUT = 23,

        /**
         * @brief Print RGB as dots, lines or other shapes on three rotated grids.
         */
        HALFTONE_EFFECT = 24,

        /**
         * @brief Compatibility alias. Use Halftone() or HALFTONE_EFFECT with Win32 headers.
         */
        HALFTONE = HALFTONE_EFFECT,

        /**
         * @brief Copy or blend a full-size sampled texture with the current image.
         */
        TEXTURE_OVERLAY = 25,

        /**
         * @brief Apply timed digital distortion, color separation and snow.
         */
        GLITCH = 26,

        /**
         * @brief Composite a directional cubemap using a borrowed perspective camera.
         */
        CUBE_TEXTURE = 27,

        /**
         * @brief Adds silhouettes around selected meshes, including separately colored hidden
         * edges.
         */
        OUTLINE = 28,

        /**
         * @brief Limit following effects to the raster coverage of a scene.
         */
        MASK = 29,

        /**
         * @brief End masking in the current stack.
         */
        CLEAR_MASK = 30,

        /**
         * @brief Save the current image without changing the stack's input.
         */
        SAVE = 31,

        /**
         * @brief Sample a previously saved GPU image in its captured color space.
         */
        CAPTURE_OVERLAY = 32,

        /**
         * @brief Trace Three.js-style screen-space ambient occlusion against mesh guides.
         */
        SSAO = 33,

        /**
         * @brief Internal resolve of SSAO sample counts into the selected image output.
         */
        SSAO_RESOLVE = 34,

        /**
         * @brief Spiral SAO with optional depth-limited filtering of the obscurance.
         */
        SAO = 35,

        /**
         * @brief Internal composition of spiral SAO visibility with the source color.
         */
        SAO_RESOLVE = 36,

        /**
         * @brief Integrate visibility over horizon slices and filter it with Poisson taps.
         */
        GTAO = 37,

        /**
         * @brief Internal opacity-weighted reflection filter.
         */
        SSR_FILTER = 38,

        /**
         * @brief Internal premultiplied resolve for a traced reflection layer.
         */
        SSR_RESOLVE = 39,

        /**
         * @brief Trace screen-space reflections in a SceneView image stack.
         */
        SSR = 40,

        /**
         * @brief Evaluate an authored fullscreen shader as part of the image stack.
         */
        SHADER = 41
    };

    /**
     * @brief Applies the effect with defaults matching the reference shader where available.
     */
    PostEffect(Kind kind) noexcept;

    /**
     * @brief Supplies explicit controls in the order documented by the corresponding factory.
     */
    PostEffect(Kind kind, const std::array<float, 4>& parameters) noexcept
        : kind_(kind), parameters_(parameters) {
    }

    /**
     * @brief Darkens the image away from its center. Offset scales the vignette radius.
     */
    [[nodiscard]] static PostEffect Vignette(float offset = 1, float darkness = 1) noexcept;

    /**
     * @brief Applies the sepia matrix, using amount to interpolate from identity.
     */
    [[nodiscard]] static PostEffect Sepia(float amount = 1) noexcept;

    /**
     * @brief Shifts red and blue in opposite directions by a UV distance and angle in radians.
     */
    [[nodiscard]] static PostEffect RgbShift(float amount = 0.005f, float angle = 0) noexcept;

    /**
     * @brief Adjusts brightness and contrast by signed amounts in [-1, 1].
     */
    [[nodiscard]] static PostEffect BrightnessContrast(float brightness, float contrast) noexcept;

    /**
     * @brief Rotates hue by half-turns and adjusts saturation with a signed amount in [-1, 1].
     */
    [[nodiscard]] static PostEffect HueSaturation(float hue, float saturation) noexcept;

    /**
     * @brief Rotates a dot grid by a radian angle and scales it in pixel space.
     */
    [[nodiscard]] static PostEffect DotScreen(float scale = 1, float angle = 1.57f) noexcept;

    /**
     * @brief Samples the centers of square image cells of the specified pixel size.
     */
    [[nodiscard]] static PostEffect Pixelate(float pixels = 6) noexcept;

    /**
     * @brief Applies Sobel luminance edges with the given output gain.
     */
    [[nodiscard]] static PostEffect Sobel(float strength = 1) noexcept;

    /**
     * @brief Maps image luminance to a linear RGB tint.
     */
    [[nodiscard]] static PostEffect
    Colorify(float red = 1, float green = 1, float blue = 1) noexcept;

    /**
     * @brief Blurs along a pixel-space axis. Chain horizontal and vertical passes for a 2D blur.
     */
    [[nodiscard]] static PostEffect GaussianBlur(float stepX = 1, float stepY = 0) noexcept;

    /**
     * @brief Builds a BloomPass-style glow. A divisor of 1 uses the reference extent.
     * @param strength Multiplier of the blurred image added to the original.
     * @param sigma Standard deviation of the Gaussian kernel.
     * @param resolutionDivisor Use 2 or 4 to reduce intermediate resolution and sampling cost.
     */
    [[nodiscard]] static PostEffect
    Bloom(float strength = 1, float sigma = 4, unsigned resolutionDivisor = 1) noexcept;

    /**
     * @brief Adds film grain using the submission's monotonic time. Grayscale uses linear luma.
     */
    [[nodiscard]] static PostEffect Film(float intensity = 0.5f, bool grayscale = false) noexcept;

    /**
     * @brief Freezes film grain at a time in seconds for repeatable captures.
     */
    [[nodiscard]] static PostEffect
    FilmAt(float seconds, float intensity = 0.5f, bool grayscale = false) noexcept;

    /**
     * @brief Mix the current frame with decaying history, matching Three.js AfterimagePass.
     * @param damping Per-composition multiplier from 0 to 1. Zero keeps only the current image.
     * @return Effect for a View or the final composition stack.
     */
    [[nodiscard]] static PostEffect Afterimage(float damping = 0.96f) noexcept;

    /**
     * @brief Apply Three.js-style depth of field in a Scene or SceneView stack.
     * @param focus Distance from the camera to the focal plane, in scene units.
     * @param aperture Blur per unit of defocus. Zero disables the pass.
     * @param maxBlur Maximum blur in normalized screen coordinates. Zero disables the pass.
     * @return Effect to pass to Scene::SetPostEffects or SceneView::SetPostEffects.
     */
    [[nodiscard]] static PostEffect
    Bokeh(float focus = 1.0f, float aperture = 0.025f, float maxBlur = 1.0f) noexcept;

    /**
     * @brief Apply a hemisphere SSAO effect in a Scene or SceneView's image stack.
     * @param options Kernel radius, normalized depth thresholds, sample count and output mode.
     * @return Effect that uses centered mesh normals and depth from the current View.
     * @throws std::invalid_argument If a control falls outside its supported range.
     */
    [[nodiscard]] static PostEffect Ssao(const SsaoOptions& options = {});

    /**
     * @brief Borrow the compiled pass configuration.
     * @return Stored options, or null when the effect does not configure SSAO.
     */
    [[nodiscard]] const SsaoOptions* SsaoSettings() const noexcept;

    /**
     * @brief Apply spiral scalable ambient obscurance in a Scene or SceneView stack.
     * @param options Spiral radius, obscurance controls, blur parameters and diagnostic output.
     * @return Effect using the View's centered mesh normal and depth guide.
     * @throws std::invalid_argument If a control falls outside its supported range.
     */
    [[nodiscard]] static PostEffect Sao(const SaoOptions& options = {});

    /**
     * @brief Access the parameters recorded for a SAO effect.
     * @return The settings borrowed from this effect, or null for another kind.
     */
    [[nodiscard]] const SaoOptions* SaoSettings() const noexcept;

    /**
     * @brief Add ground-truth ambient occlusion to a Scene or SceneView stack.
     * @param options Horizon sampling, denoising and output settings.
     * @return An effect sampling the View's shared mesh normals and depth guide.
     * @throws std::invalid_argument If the options cannot be used by the gather or filter.
     */
    [[nodiscard]] static PostEffect Gtao(const GtaoOptions& options = {});

    /**
     * @brief Borrow the options copied when the GTAO effect was created.
     * @return Stored options for the lifetime of this effect, or null for other effect kinds.
     */
    [[nodiscard]] const GtaoOptions* GtaoSettings() const noexcept;

    /**
     * @brief Add reflection tracing, optional blur, and composition to a Scene or SceneView.
     * @param options Ray length, resolution, visibility and diagnostic settings.
     * @return A configured screen-space reflection effect.
     * @throws std::invalid_argument If the parameters are outside their supported ranges.
     */
    [[nodiscard]] static PostEffect Ssr(const SsrOptions& options = {});

    /**
     * @brief Borrow the settings copied by the SSR factory.
     * @return The stored controls, or null when this is a different effect.
     */
    [[nodiscard]] const SsrOptions* SsrSettings() const noexcept;

    /**
     * @brief Add selected meshes or groups to the ordered Scene or SceneView effect stack.
     * @param options Selection, edge colors, strength, glow and optional pattern.
     * @return Configured effect. Update the View to capture a new selection.
     * @throws std::invalid_argument If outline parameters are invalid.
     */
    [[nodiscard]] static PostEffect Outline(const OutlineOptions& options);

    /**
     * @brief Borrow the settings of an Outline effect.
     * @return Shared immutable settings, or an empty owner for another effect.
     */
    [[nodiscard]] const std::shared_ptr<const OutlineOptions>& OutlineSettings() const noexcept;

    /**
     * @brief Limit subsequent effects until ClearMask() or the end of this stack.
     * @param scene Live mask geometry. Its scene background is ignored.
     * @param camera Live camera used to project the mask using the stack's aspect ratio.
     * @param inverse True to apply effects in the uncovered region instead.
     * @param clear True to replace coverage. False updates only the bits under this geometry.
     * @return Mask marker. Keep the scene and camera alive while the stack uses it.
     */
    [[nodiscard]] static PostEffect
    Mask(const Scene& scene, const Camera& camera, bool inverse = false, bool clear = true);

    /**
     * @brief Disallow borrowing a temporary scene while recording a mask.
     */
    static PostEffect Mask(const Scene&&, const Camera&, bool = false, bool = true) = delete;

    /**
     * @brief Disallow borrowing a temporary camera while recording a mask.
     */
    static PostEffect Mask(const Scene&, const Camera&&, bool = false, bool = true) = delete;

    /**
     * @brief Restore full-frame coverage for all following effects in the current stack.
     * @return Marker for SetPostEffects. It does no GPU work by itself.
     */
    [[nodiscard]] static PostEffect ClearMask() noexcept;

    /**
     * @brief Borrow the configuration captured by Mask().
     * @return Mask scene and camera, or null for an unconfigured or unrelated effect.
     */
    [[nodiscard]] const Detail::MaskGeometry* MaskSettings() const noexcept;

    /**
     * @brief Add the Three.js Unreal Bloom effect to a View or the final frame stack.
     * @param strength Additive intensity, where zero skips the effect.
     * @param radius Shifts weight from fine to wide halos in the range [0, 1].
     * @param threshold Scene-linear luminance below which surfaces do not contribute.
     * @return Effect to place before the Output pass for scene-linear HDR bloom.
     */
    [[nodiscard]] static PostEffect
    UnrealBloom(float strength = 1, float radius = 0, float threshold = 1) noexcept;

    /**
     * @brief Configure the effect with a different linear RGB tint at each blur scale.
     * @param options Strength, radius, threshold, and the five tint multipliers.
     * @return Effect retaining an immutable copy of the tints.
     */
    [[nodiscard]] static PostEffect UnrealBloom(const UnrealBloomOptions& options);

    /**
     * @brief Return the custom tints if supplied, otherwise every level uses linear white.
     */
    [[nodiscard]] const std::array<Vec3, UnrealBloomOptions::level_count_>* UnrealBloomTints()
        const noexcept {
        const auto* tints = std::get_if<std::shared_ptr<const BloomTints>>(&payload_);
        return tints ? tints->get() : nullptr;
    }

    /**
     * @brief Grade a View or a composed frame using an immutable three-dimensional table.
     * @param lookup RGB table to retain for reuse by the effect and backend.
     * @param intensity Mix factor. Zero skips the pass. Finite factors can extrapolate.
     * @return Configured effect for the current stack's working color space.
     */
    [[nodiscard]] static PostEffect Lut(
        std::shared_ptr<const ColorLut> lookup,
        float                           intensity = 1);

    /**
     * @brief Borrow the owner of the lookup supplied to Lut(), or null for another effect.
     */
    [[nodiscard]] const std::shared_ptr<const ColorLut>* LutResource() const noexcept {
        return std::get_if<std::shared_ptr<const ColorLut>>(&payload_);
    }

    /**
     * @brief Use the reference RGB dots, radius of four pixels and full linear blend.
     * @return Effect ready for a View or final frame stack.
     */
    [[nodiscard]] static PostEffect Halftone() noexcept;

    /**
     * @brief Configure marks and compositing for a View or final frame stack.
     * @param options Screen shape, pixel spacing, per-channel rotation and blending.
     * @return Effect with an immutable copy of the supplied settings.
     * @throws std::invalid_argument If settings are outside the supported ranges or nonfinite.
     */
    [[nodiscard]] static PostEffect Halftone(const HalftoneOptions& options);

    /**
     * @brief Return the supplied settings, or the defaults for a plain HALFTONE_EFFECT.
     * @return Settings borrowed for the lifetime of the effect.
     */
    [[nodiscard]] const HalftoneOptions& HalftoneSettings() const noexcept;

    /**
     * @brief Stretch a texture over a View or the composited frame, like Three.js TexturePass.
     * @param texture Source image sampled using its own filtering and color space.
     * @param opacity Opacity in [0, 1]. Zero skips the pass and one replaces the current image.
     * @param premultiplied True when the supplied texture already contains premultiplied RGB.
     * @return Effect ready for a View or final frame stack.
     * @throws std::invalid_argument If the texture is empty or opacity falls outside [0, 1].
     */
    [[nodiscard]] static PostEffect TextureOverlay(
        const std::shared_ptr<const Texture>& texture,
        float                                 opacity       = 1,
        bool                                  premultiplied = false);

    /**
     * @brief Save the current image in its working format without changing the next effect's input.
     * @param capture Handle to the renderer-local image to update.
     * @return Effect for a Scene, View or final frame stack.
     */
    [[nodiscard]] static PostEffect Save(const PostCapture& capture) noexcept;

    /**
     * @brief Overlay saved GPU pixels using the same placement and blend as a texture overlay.
     * @param capture Handle previously written on this renderer, including earlier in the frame.
     * @param opacity Blend amount in [0, 1]. One replaces the current image.
     * @return Effect that forwards its input until the capture is available.
     * @throws std::invalid_argument If opacity is outside the supported range.
     * @note Match the capture and consumer's positions relative to output color conversion.
     */
    [[nodiscard]] static PostEffect TextureOverlay(const PostCapture& capture, float opacity = 1);

    /**
     * @brief Borrow the handle of a Save or captured overlay effect.
     * @return Pointer valid while the effect is alive, or null for another effect.
     */
    [[nodiscard]] const PostCapture* CaptureResource() const noexcept;

    /**
     * @brief Borrow the 2D overlay or cube atlas, or return an empty owner.
     */
    [[nodiscard]] const std::shared_ptr<const Texture>& OverlayTexture() const noexcept;

    /**
     * @brief Composite a cubemap at this position in a View or final frame stack.
     * @param camera Live perspective camera that must outlive every copy of this effect.
     * @param texture Uploaded cube with +X, -X, +Y, -Y, +Z, -Z image faces.
     * @param opacity Linear alpha in [0, 1]. A value of one replaces the input.
     * @return Effect that follows the camera's orientation and zoom.
     * @throws std::invalid_argument If there are no uploaded faces or opacity is outside [0, 1].
     */
    [[nodiscard]] static PostEffect CubeMap(
        const PerspectiveCamera&                  camera,
        const std::shared_ptr<const CubeTexture>& texture,
        float                                     opacity = 1);

    /**
     * @brief Disallow a temporary camera because the effect borrows it during rendering.
     */
    static PostEffect CubeMap(
        const PerspectiveCamera&&,
        const std::shared_ptr<const CubeTexture>&,
        float = 1) = delete;

    /**
     * @brief Borrow the configuration used to record a cube effect.
     * @return Settings valid while this effect owns them, or null for another kind.
     */
    [[nodiscard]] const Detail::CubeTextureLayer* CubeLayer() const noexcept;

    /**
     * @brief Schedule Three.js-style glitch bursts in a View or final frame stack.
     * @param options Playback seed, displacement map size and continuous-burst switch.
     * @return Configured effect for SetPostEffects.
     * @throws std::invalid_argument If the requested displacement dimensions are invalid.
     */
    [[nodiscard]] static PostEffect Glitch(const GlitchOptions& options = {});

    /**
     * @brief Borrow configured glitch settings, falling back to the reference defaults.
     * @return Settings valid for the lifetime of this effect.
     */
    [[nodiscard]] const GlitchOptions& GlitchSettings() const noexcept;

    /**
     * @brief Add a fullscreen shader to a Scene, View or final image stack.
     * @param options Immutable program, numeric uniforms and optional sampleable textures.
     * @return Effect which can share its program across different uniform values.
     * @throws std::invalid_argument If the program is absent or a uniform is nonfinite.
     */
    [[nodiscard]] static PostEffect Shader(const ShaderOptions& options);

    /**
     * @brief Borrow the custom shader inputs recorded by the factory.
     * @return Shared inputs, or an empty owner for a different effect kind.
     */
    [[nodiscard]] const std::shared_ptr<const ShaderOptions>& ShaderSettings() const noexcept;

    /**
     * @brief Chooses the shader branch.
     */
    Kind kind_;

    /**
     * @brief Shader controls selected by the effect kind.
     */
    std::array<float, 4> parameters_{};

private:

    /**
     * @brief Optional per-scale multipliers of Unreal Bloom.
     */
    using BloomTints = std::array<Vec3, UnrealBloomOptions::level_count_>;

    /**
     * @brief Shared tables or custom effect settings. Defaults require no allocation.
     */
    std::variant<
        std::monostate,
        std::shared_ptr<const BloomTints>,
        std::shared_ptr<const ColorLut>,
        std::shared_ptr<const HalftoneOptions>,
        std::shared_ptr<const Texture>,
        GlitchOptions,
        std::shared_ptr<const Detail::CubeTextureLayer>,
        std::shared_ptr<const OutlineOptions>,
        std::shared_ptr<const Detail::MaskGeometry>,
        PostCapture,
        SsaoOptions,
        SaoOptions,
        std::shared_ptr<const GtaoOptions>,
        std::shared_ptr<const SsrOptions>,
        std::shared_ptr<const ShaderOptions>>
        payload_{};
};

}  // namespace XOS::Nerion

#pragma pop_macro("HALFTONE")
#endif
