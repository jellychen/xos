/**
 * @file surface.h
 * @brief Holds the selected shading model and the mesh's common color and map.
 */

#ifndef NXR_SCENE_MATERIAL_SURFACE_H
#define NXR_SCENE_MATERIAL_SURFACE_H

#include "publication.h"
#include "depth.h"
#include "inspect.h"
#include "lambert.h"
#include "matcap.h"
#include "normal.h"
#include "phong.h"
#include "shadow.h"
#include "standard.h"
#include "toon.h"
#include "../../renderable/sprite-material.h"

#include <algorithm>
#include <utility>
#include <variant>

namespace XOS::Nerion {

/**
 * @brief Hold the selected shading model, tint, and common draw controls for a mesh.
 */
class MeshMaterial final : public MeshBasicMaterial {
public:

    /**
     * @brief Construct the default white unlit surface.
     */
    MeshMaterial() = default;

    /**
     * @brief Copy the active shading and raster values for a render recording.
     * @return Render state without user data or a previous publication.
     */
    [[nodiscard]] MeshMaterial CopyRenderState() const;

    /**
     * @brief Capture the sprite's raster and shading values for a render recording.
     * @param sprite Authored sprite material.
     * @return Render state without user data.
     */
    [[nodiscard]] static MeshMaterial CopyRenderState(const SpriteMaterial& sprite);

    /**
     * @brief Commit authored field edits to a new immutable render version.
     * @details Call after editing a batch of values. Following the first call, drawing uses the
     * latest committed state until this method is called again. Edit between scene recordings.
     */
    void MarkNeedsUpdate();

    /**
     * @brief Read the current publication revision.
     * @return Zero before the first explicit publication, otherwise the last committed version.
     */
    [[nodiscard]] std::uint64_t Version() const noexcept {
        return publication_.version_;
    }

    /**
     * @brief Read the material's effective state for rendering.
     * @return The committed state, or the authored material when it has never been published.
     */
    [[nodiscard]] const MeshMaterial& Published() const noexcept {
        return publication_.snapshot_ ? *publication_.snapshot_ : *this;
    }

    /**
     * @brief Borrow the optional owner of the immutable published material.
     * @return Empty handle for ordinary unversioned materials.
     */
    [[nodiscard]] const std::shared_ptr<const MeshMaterial>& PublishedSnapshot() const noexcept {
        return publication_.snapshot_;
    }

    /**
     * @brief Select unlit shading and retain the supplied base color and texture.
     */
    MeshMaterial(MeshBasicMaterial value) : MeshBasicMaterial(std::move(value)) {
    }

    /**
     * @brief Select unlit shading from a tint and optional texture.
     */
    MeshMaterial(Color tint, std::shared_ptr<const Texture> texture = {})
        : MeshBasicMaterial{tint, std::move(texture)} {
    }

    /**
     * @brief Select metallic-roughness shading and retain the supplied material settings.
     */
    MeshMaterial(MeshStandardMaterial&& value)
        : MeshBasicMaterial(std::move(value)), shading_(std::move(value)) {
    }

    /**
     * @brief Copy a caller-owned metallic-roughness material.
     */
    MeshMaterial(const MeshStandardMaterial& value) : MeshMaterial(MeshStandardMaterial{value}) {
    }

    /**
     * @brief Select Blinn-Phong shading and retain the supplied material settings.
     */
    MeshMaterial(MeshPhongMaterial&& value)
        : MeshBasicMaterial(std::move(value)), shading_(std::move(value)) {
    }

    /**
     * @brief Copy a caller-owned Blinn-Phong material.
     */
    MeshMaterial(const MeshPhongMaterial& value) : MeshMaterial(MeshPhongMaterial{value}) {
    }

    /**
     * @brief Select diffuse-only shading and transfer the supplied surface settings.
     * @param value Lambert material whose texture bindings are transferred.
     */
    MeshMaterial(MeshLambertMaterial&& value)
        : MeshBasicMaterial(std::move(value)), shading_(std::move(value)) {
    }

    /**
     * @brief Copy a caller-owned Lambert material.
     * @param value Source color, texture bindings and diffuse surface settings.
     */
    MeshMaterial(const MeshLambertMaterial& value) : MeshMaterial(MeshLambertMaterial{value}) {
    }

    /**
     * @brief Select view-space normal shading and retain the supplied surface settings.
     * @param value Material whose height and normal maps are transferred to the mesh.
     */
    MeshMaterial(MeshNormalMaterial&& value)
        : MeshBasicMaterial(std::move(value)), shading_(std::move(value)) {
    }

    /**
     * @brief Copy caller-owned normal material settings into this mesh material.
     * @param value Source normal material.
     */
    MeshMaterial(const MeshNormalMaterial& value) : MeshMaterial(MeshNormalMaterial{value}) {
    }

    /**
     * @brief Move a solid viewport material into a mesh or scene override.
     * @param value Studio settings and texture bindings to transfer.
     */
    MeshMaterial(MeshInspectMaterial&& value)
        : MeshBasicMaterial(std::move(value)), shading_(std::move(value)) {
    }

    /**
     * @brief Copy an editor material while preserving the caller's texture handles.
     * @param value Source studio surface.
     */
    MeshMaterial(const MeshInspectMaterial& value) : MeshMaterial(MeshInspectMaterial{value}) {
    }

    /**
     * @brief Select baked view-space shading and transfer the material bindings.
     * @param value Matcap material whose maps are transferred to the draw material.
     */
    MeshMaterial(MeshMatcapMaterial&& value)
        : MeshBasicMaterial(std::move(value)), shading_(std::move(value)) {
    }

    /**
     * @brief Select baked view-space shading while preserving the caller's bindings.
     * @param value Source Matcap material.
     */
    MeshMaterial(const MeshMatcapMaterial& value) : MeshMaterial(MeshMatcapMaterial{value}) {
    }

    /**
     * @brief Select banded diffuse shading and transfer its maps.
     * @param value Toon material whose bindings are transferred.
     */
    MeshMaterial(MeshToonMaterial&& value)
        : MeshBasicMaterial(std::move(value)), shading_(std::move(value)) {
    }

    /**
     * @brief Copy caller-owned Toon material settings into this mesh material.
     * @param value Source Toon material.
     */
    MeshMaterial(const MeshToonMaterial& value) : MeshMaterial(MeshToonMaterial{value}) {
    }

    /**
     * @brief Select a surface that displays only received shadows.
     * @param value Receiver material whose common settings are transferred into the mesh.
     */
    MeshMaterial(ShadowMaterial&& value)
        : MeshBasicMaterial(std::move(value)), shading_(std::move(value)) {
    }

    /**
     * @brief Copy a caller-owned shadow material into this mesh material.
     * @param value Source shadow receiver.
     */
    MeshMaterial(const ShadowMaterial& value) : MeshMaterial(ShadowMaterial{value}) {
    }

    /**
     * @brief Select depth color and transfer the caller's geometry texture bindings.
     * @param value Depth material used for the mesh.
     */
    MeshMaterial(MeshDepthMaterial&& value)
        : MeshBasicMaterial(std::move(value)), shading_(std::move(value)) {
    }

    /**
     * @brief Copy the selected depth mode and geometry settings.
     * @param value Caller-owned depth material.
     */
    MeshMaterial(const MeshDepthMaterial& value) : MeshMaterial(MeshDepthMaterial{value}) {
    }

    /**
     * @brief Transfer a sprite's texture and raster settings into a draw material.
     * @param value Camera-facing sprite material.
     */
    MeshMaterial(SpriteMaterial&& value)
        : MeshBasicMaterial(std::move(value)), shading_(std::move(value)) {
    }

    /**
     * @brief Snapshot a scene sprite material for the current frame.
     * @param value Material owned by the scene's Sprite.
     */
    MeshMaterial(const SpriteMaterial& value) : MeshMaterial(SpriteMaterial{value}) {
    }

    /**
     * @brief Edit standard settings between frames. Returns null for other shading models.
     */
    [[nodiscard]] MeshStandardParameters* Standard() noexcept {
        return std::get_if<MeshStandardParameters>(&shading_);
    }

    /**
     * @brief Read standard settings. Returns null for other shading models.
     */
    [[nodiscard]] const MeshStandardParameters* Standard() const noexcept {
        return std::get_if<MeshStandardParameters>(&shading_);
    }

    /**
     * @brief Edit Phong settings between frames. Returns null for other shading models.
     */
    [[nodiscard]] MeshPhongParameters* Phong() noexcept {
        return std::get_if<MeshPhongParameters>(&shading_);
    }

    /**
     * @brief Read Phong settings. Returns null for other shading models.
     */
    [[nodiscard]] const MeshPhongParameters* Phong() const noexcept {
        return std::get_if<MeshPhongParameters>(&shading_);
    }

    /**
     * @brief Edit Lambert settings between frames.
     * @return Borrowed diffuse settings, or null for another shading model.
     */
    [[nodiscard]] MeshLambertParameters* Lambert() noexcept {
        return std::get_if<MeshLambertParameters>(&shading_);
    }

    /**
     * @brief Read Lambert settings without copying its texture bindings.
     * @return Borrowed diffuse settings, or null for another shading model.
     */
    [[nodiscard]] const MeshLambertParameters* Lambert() const noexcept {
        return std::get_if<MeshLambertParameters>(&shading_);
    }

    /**
     * @brief Read a mesh's banded diffuse settings.
     * @return Borrowed Toon settings, or null for another shading model.
     */
    [[nodiscard]] const MeshToonParameters* Toon() const noexcept {
        return std::get_if<MeshToonParameters>(&shading_);
    }

    /**
     * @brief Edit Toon settings between frames.
     * @return Borrowed Toon settings, or null for another shading model.
     */
    [[nodiscard]] MeshToonParameters* Toon() noexcept {
        return std::get_if<MeshToonParameters>(&shading_);
    }

    /**
     * @brief Borrow the surface inputs common to both diffuse-only models.
     * @return Shared Lambert or Toon parameters, or null for another model.
     */
    [[nodiscard]] const MeshLambertParameters* Diffuse() const noexcept {
        const auto* toon = Toon();
        return toon ? &toon->Diffuse() : Lambert();
    }

    /**
     * @brief Read the optional cube blend controls for Basic, Lambert and Phong.
     * @return Borrowed settings, or null when the shading model has no cube option.
     */
    [[nodiscard]] const MeshEnvironmentParameters* EnvironmentParameters() const noexcept {
        if (const auto* lambert = Lambert()) {
            return lambert;
        }
        if (std::holds_alternative<std::monostate>(shading_) && unlit_.environment_.env_map_) {
            return &unlit_.environment_;
        }
        return Phong();
    }

    /**
     * @brief Borrow the retained cube atlas for a material with an active environment blend.
     * @return Stable texture identity for the ordinary material texture cache.
     */
    [[nodiscard]] const std::shared_ptr<const Texture>& EnvironmentAtlas() const noexcept {
        static const std::shared_ptr<const Texture> empty;
        const auto* settings = EnvironmentParameters();
        return settings && settings->env_map_ && settings->reflectivity_ != 0
            ? settings->env_map_->Atlas() : empty;
    }

    /**
     * @brief Borrow the independent opacity texture for the selected shading model.
     * @return The material's alpha map or an empty texture handle.
     */
    [[nodiscard]] const std::shared_ptr<const Texture>& AlphaMap() const noexcept {
        static const std::shared_ptr<const Texture> empty;
        if (const auto* standard = Standard()) {
            return standard->alpha_map_;
        }
        if (const auto* diffuse = Diffuse()) {
            return diffuse->alpha_map_;
        }
        if (const auto* phong = Phong()) {
            return phong->alpha_map_;
        }
        if (const auto* matcap = Matcap()) {
            return matcap->alpha_map_;
        }
        if (const auto* inspect = Inspect()) {
            return inspect->alpha_map_;
        }
        if (const auto* depth = Depth()) {
            return depth->alpha_map_;
        }
        if (const auto* sprite = SpriteSettings()) {
            return sprite->alpha_map_;
        }
        if (unlit_.alpha_mode_ != MeshBasicOptions::AlphaMode::OPAQUE_ALPHA &&
            std::holds_alternative<std::monostate>(shading_)) {
            return unlit_.alpha_map_;
        }
        return empty;
    }

    /**
     * @brief Read the normal material settings, or null for another shading model.
     * @return Borrowed settings valid until the material changes shading model.
     */
    [[nodiscard]] const MeshNormalParameters* Normal() const noexcept {
        return std::get_if<MeshNormalParameters>(&shading_);
    }

    /**
     * @brief Edit this mesh's normal material settings between frames.
     * @return Borrowed settings, or null for another shading model.
     */
    [[nodiscard]] MeshNormalParameters* Normal() noexcept {
        return std::get_if<MeshNormalParameters>(&shading_);
    }

    /**
     * @brief Read the baked shading and surface texture settings.
     * @return Borrowed settings, or null when the material selects another model.
     */
    [[nodiscard]] const MeshMatcapParameters* Matcap() const noexcept {
        return std::get_if<MeshMatcapParameters>(&shading_);
    }

    /**
     * @brief Edit the mesh's Matcap settings between frames.
     * @return Borrowed settings, or null when the material selects another model.
     */
    [[nodiscard]] MeshMatcapParameters* Matcap() noexcept {
        return std::get_if<MeshMatcapParameters>(&shading_);
    }

    /**
     * @brief Read the shadow receiver's depth and face settings.
     * @return Borrowed settings, or null for another shading model.
     */
    [[nodiscard]] const ShadowParameters* Shadow() const noexcept {
        return std::get_if<ShadowParameters>(&shading_);
    }

    /**
     * @brief Edit the shadow receiver's raster controls between frames.
     * @return Borrowed settings, or null for another shading model.
     */
    [[nodiscard]] ShadowParameters* Shadow() noexcept {
        return std::get_if<ShadowParameters>(&shading_);
    }

    /**
     * @brief Read depth encoding and the geometry's coverage settings.
     * @return Borrowed settings, or null for another shading model.
     */
    [[nodiscard]] const MeshDepthParameters* Depth() const noexcept {
        return std::get_if<MeshDepthParameters>(&shading_);
    }

    /**
     * @brief Edit depth encoding or geometry controls between frames.
     * @return Borrowed settings, or null for another shading model.
     */
    [[nodiscard]] MeshDepthParameters* Depth() noexcept {
        return std::get_if<MeshDepthParameters>(&shading_);
    }

    /**
     * @brief Borrow the camera-facing surface settings of a draw packet.
     * @return Sprite controls or null when the packet uses another model.
     */
    [[nodiscard]] const SpriteParameters* SpriteSettings() const noexcept {
        return std::get_if<SpriteParameters>(&shading_);
    }

    /**
     * @brief Check whether this material writes a depth payload instead of blend color.
     * @return True for packed depth. Packed alpha stores depth data rather than opacity.
     */
    [[nodiscard]] bool PacksDepth() const noexcept {
        const auto* depth = Depth();
        return depth && depth->depth_packing_ != DepthPacking::BASIC;
    }

    /**
     * @brief Read the current solid viewport settings.
     * @return Borrowed parameters or null for another shading model.
     */
    [[nodiscard]] const MeshInspectParameters* Inspect() const noexcept {
        return std::get_if<MeshInspectParameters>(&shading_);
    }

    /**
     * @brief Edit studio response between frames without changing the pipeline.
     * @return Writable parameters or null for another shading model.
     */
    [[nodiscard]] MeshInspectParameters* Inspect() noexcept {
        return std::get_if<MeshInspectParameters>(&shading_);
    }

    /**
     * @brief Check for forward shading driven by the camera instead of scene lighting.
     * @return True for Matcap and Inspect, which share the same raster and coverage state.
     */
    [[nodiscard]] bool ViewShaded() const noexcept {
        return Matcap() || Inspect();
    }

    /**
     * @brief Borrow normal and displacement settings independent of the selected surface model.
     * @return Borrowed settings, or null for a basic material.
     */
    [[nodiscard]] const MeshLitParameters* Surface() const noexcept {
        if (const auto* standard = Standard()) {
            return standard;
        }
        if (const auto* diffuse = Diffuse()) {
            return diffuse;
        }
        if (const auto* normal = Normal()) {
            return &normal->Surface();
        }
        if (const auto* matcap = Matcap()) {
            return &matcap->Surface();
        }
        if (const auto* inspect = Inspect()) {
            return &inspect->Surface();
        }
        if (const auto* shadow = Shadow()) {
            return &shadow->Surface();
        }
        if (const auto* depth = Depth()) {
            return &depth->Surface();
        }
        if (const auto* sprite = SpriteSettings()) {
            return &sprite->Surface();
        }
        return Phong();
    }

    /**
     * @brief Borrow forward map defaults even when this draw uses mapped unlit shading.
     * @return Authored lighting inputs or the shared neutral defaults.
     */
    [[nodiscard]] const MeshLitParameters& ForwardSurface() const noexcept {
        static const MeshLitParameters neutral{};
        const auto* surface = Surface();
        return surface ? *surface : neutral;
    }

    /**
     * @brief Return whether the surface receives scene lighting.
     */
    [[nodiscard]] bool Lit() const noexcept {
        return Standard() || Phong() || Diffuse();
    }

    /**
     * @brief Check whether this shading model can sample the scene shadow atlas.
     * @return True for lit surfaces and shadow receivers.
     */
    [[nodiscard]] bool ReceivesShadows() const noexcept {
        return Lit() || Shadow();
    }

    /**
     * @brief Select depth writing for the shading model independent of its blend stage.
     * @return Whether fragments that pass the depth test should write depth.
     */
    [[nodiscard]] bool DepthWrite() const noexcept {
        // Match the implicit write suppression of a disabled depth test.
        if (!depth_test_) {
            return false;
        }
        if (const auto explicitWrite = depth_write_override_) {
            return *explicitWrite;
        }
        if (const auto* depth = Depth()) {
            return depth->depth_write_;
        }
        if (const auto* sprite = SpriteSettings()) {
            return sprite->depth_write_;
        }
        const auto* shadow = Shadow();
        return shadow ? shadow->depth_write_ : !Transparent();
    }

    /**
     * @brief Check whether Basic needs dedicated coverage, baked lighting or cube bindings.
     * @param cubeAvailable Whether this renderer has an image for the assigned cube.
     * @return True only when at least one map contributes to the camera output.
     */
    [[nodiscard]] bool MappedUnlit(bool cubeAvailable = true) const noexcept {
        return std::holds_alternative<std::monostate>(shading_) &&
               ((cubeAvailable && unlit_.environment_.env_map_ &&
                 unlit_.environment_.reflectivity_ != 0.0f) ||
                unlit_.light_map_ || (unlit_.ao_map_ && unlit_.ao_map_intensity_ != 0.0f) ||
                (unlit_.alpha_map_ &&
                 unlit_.alpha_mode_ != MeshBasicOptions::AlphaMode::OPAQUE_ALPHA &&
                 (Transparent() || alpha_hash_ || alpha_to_coverage_ ||
                  UnlitAlphaThreshold() > 0)));
    }

    /**
     * @brief Return whether the draw needs the forward surface shader.
     */
    [[nodiscard]] bool UsesSurfaceShader() const noexcept {
        return !std::holds_alternative<std::monostate>(shading_) || MappedUnlit();
    }

    /**
     * @brief Return whether the material reads the scene color for specular transmission.
     */
    [[nodiscard]] bool Transmissive() const noexcept {
        const auto* standard = Standard();
        return standard && standard->transmission_ > 0;
    }

    /**
     * @brief Resolve the public opacity to the range supported by fixed-function blending.
     * @return The clamped opacity. A NaN uses the default opacity of one.
     */
    [[nodiscard]] float Opacity() const noexcept {
        return opacity_ < 1.0f && !PacksDepth() ? (std::max)(0.0f, opacity_) : 1.0f;
    }

    /**
     * @brief Pack the linear tint and alpha contribution of an unlit material.
     * @return RGB tint and uniform opacity, including tint alpha for hashed or blended textures.
     */
    [[nodiscard]] Color UnlitTint() const noexcept {
        const bool  usesTextureAlpha =
            alpha_hash_ || unlit_.alpha_mode_ == MeshBasicOptions::AlphaMode::TEXTURE_ALPHA;
        const float baseAlpha = usesTextureAlpha ? color_.a_ : 1.0f;
        return {color_.r_, color_.g_, color_.b_, baseAlpha * Opacity()};
    }

    /**
     * @brief Resolve the unlit cutoff in the coverage domain used by this pass.
     * @param shadow Whether the pass uses only the original texture mask for shadows.
     * @return -2 for texture alpha, -1 for opaque, or a positive mask cutoff.
     */
    [[nodiscard]] float UnlitAlphaThreshold(bool shadow = false) const noexcept {
        using AlphaMode = MeshBasicOptions::AlphaMode;
        if (unlit_.alpha_mode_ == AlphaMode::TEXTURE_ALPHA) {
            return -2.0f;
        }
        if (unlit_.alpha_mode_ == AlphaMode::OPAQUE_ALPHA || !(unlit_.alpha_cutoff_ > 0.0f)) {
            return -1.0f;
        }
        if (alpha_hash_ && !shadow) {
            // The camera hashes the combined texture, tint and opacity.
            return unlit_.alpha_cutoff_;
        }
        // A nonpositive base alpha cannot pass a positive mask cutoff.
        return color_.a_ > 0.0f ? unlit_.alpha_cutoff_ / color_.a_ : 2.0f;
    }

    /**
     * @brief Resolve the visible faces using the explicit selection or the material's defaults.
     * @return The geometry side to rasterize in camera space.
     */
    [[nodiscard]] MaterialSide Side() const noexcept {
        if (side_) {
            return *side_;
        }
        const auto* surface = Surface();
        const bool both     = surface ? surface->double_sided_ : unlit_.double_sided_;
        return both ? MaterialSide::DOUBLE : MaterialSide::FRONT;
    }

    /**
     * @brief Check whether both faces are visible in the camera pass.
     * @return True when the resolved face policy allows either winding.
     */
    [[nodiscard]] bool DoubleSided() const noexcept {
        return Side() == MaterialSide::DOUBLE;
    }

    /**
     * @brief Resolve which sides contribute to the light-space depth map.
     * @return The explicit shadow side, or the opposite face for a single-sided color pass.
     */
    [[nodiscard]] MaterialSide ShadowSide() const noexcept {
        if (shadow_side_) {
            return *shadow_side_;
        }
        const auto side = Side();
        if (side == MaterialSide::DOUBLE) {
            return side;
        }
        return side == MaterialSide::FRONT ? MaterialSide::BACK : MaterialSide::FRONT;
    }

    /**
     * @brief Decide whether the draw needs the depth-sorted transparent queue.
     * @return True for explicit transparency, a non-normal blend or ordinary partial opacity.
     */
    [[nodiscard]] bool Transparent() const noexcept {
        return (transparent_ || (!alpha_hash_ && opacity_ < 1.0f) ||
                (blending_ > MaterialBlendMode::NORMAL && blending_ <= MaterialBlendMode::CUSTOM)) &&
               !PacksDepth();
    }

    /**
     * @brief Resolve hardware blending independently of the material's depth and queue policy.
     * @return NONE for masked color, packed depth, opaque normal coverage or explicit replacement.
     */
    [[nodiscard]] MaterialBlendMode RasterBlendMode() const noexcept {
        if (!color_write_ || !Transparent() || blending_ == MaterialBlendMode::NONE) {
            return MaterialBlendMode::NONE;
        }
        switch (blending_) {
        case MaterialBlendMode::ADDITIVE:
        case MaterialBlendMode::SUBTRACTIVE:
        case MaterialBlendMode::MULTIPLY:
        case MaterialBlendMode::CUSTOM:
            return blending_;
        default:
            return MaterialBlendMode::NORMAL;
        }
    }

    /**
     * @brief Borrow custom factors only when this draw actually blends scene color.
     * @return Material-owned settings, or nullptr for a preset or a color-masked draw.
     */
    [[nodiscard]] const MaterialCustomBlend* RasterCustomBlend() const noexcept {
        return blending_ == MaterialBlendMode::CUSTOM && color_write_ && !PacksDepth()
                   ? &custom_blend_ : nullptr;
    }

private:

    /**
     * @brief Separate editable fields from their last version accepted by the renderer.
     */
    Detail::MaterialPublication publication_;

    /**
     * @brief Model-specific parameters. The empty choice uses basic shading.
     */
    std::variant<
        std::monostate,
        MeshStandardParameters,
        MeshPhongParameters,
        MeshNormalParameters,
        MeshLambertParameters,
        MeshMatcapParameters,
        MeshToonParameters,
        ShadowParameters,
        MeshDepthParameters,
        SpriteParameters,
        MeshInspectParameters> shading_;
};

}  // namespace XOS::Nerion
#endif
