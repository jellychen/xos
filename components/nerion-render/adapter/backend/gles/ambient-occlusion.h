/**
 * @file ambient-occlusion.h
 * @brief Context-local framebuffer and program reuse for GLES contact obscurance.
 */

#ifndef NXR_RENDER_ADAPTER_GLES_AMBIENT_OCCLUSION_H
#define NXR_RENDER_ADAPTER_GLES_AMBIENT_OCCLUSION_H

#include "api.h"
#include "render-target.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <utility>
#include <vector>

namespace XOS::Nerion::Detail {

struct DrawPass;
struct SceneLighting;
class EmissiveLighting;

/**
 * @brief Names reused in submission order at one size for guides or low-resolution scratch.
 */
struct GlesAmbientAttachments {
    /**
     * @brief Temporary world normals and signed roughness attached to the opaque View.
     */
    GLuint normal_{};

    /**
     * @brief Packed ambient-only or ambient/diffuse/specular response images.
     */
    std::array<GLuint, 2> responses_{};

    /**
     * @brief Verified attachment layouts for RGBA8 and RGBA16F scene color.
     */
    std::array<bool, 4> guides_complete_{};

    /**
     * @brief Low-resolution gather and bilateral filter targets.
     */
    std::array<GlesRenderTarget, 2> scratch_{};

    /**
     * @brief Most recent use, allowing unused resize extents to be retired after the frame.
     */
    std::uint64_t epoch_{};
};

/**
 * @brief Own the GLES AO passes while the device owns and selects the physical context.
 */
class GlesAmbientOcclusion final {
public:

    /**
     * @brief Borrow the GLES dispatch table of the enclosing device.
     * @param api Table whose context remains valid while recording and resetting this object.
     */
    explicit GlesAmbientOcclusion(const GlesApi& api) noexcept : api_(api) {
    }

    /**
     * @brief Borrow the native gather, filter or resolve program name, if compiled.
     * @param stage Pipeline index in GPU execution order.
     * @return Program name or zero before the stage has been linked.
     */
    [[nodiscard]] GLuint Program(std::size_t stage) const noexcept {
        return programs_[stage];
    }

    /**
     * @brief Retain one linked program and configure its fixed texture unit bindings.
     * @param stage Pipeline index in GPU execution order.
     * @param program Native program supplied by the device shader compiler.
     */
    void SetProgram(std::size_t stage, GLuint program);

    /**
     * @brief Begin tracking the recycled extents for a submission that draws AO.
     */
    void BeginFrame() noexcept {
        ++epoch_;
    }

    /**
     * @brief Attach normal and ambient outputs to the bound View framebuffer.
     * @param target Color and sampled depth target receiving the opaque draws.
     * @param fullResponse Whether to retain diffuse and specular in addition to ambient.
     */
    void BeginGuides(const GlesRenderTarget& target, bool fullResponse);

    /**
     * @brief Restore ordinary single-output drawing on the bound View framebuffer.
     * @param target View framebuffer bound before the extra guides were recorded.
     */
    void EndGuides(const GlesRenderTarget& target) noexcept;

    /**
     * @brief Gather, filter and subtract ambient light without sampling an attached depth image.
     * @param target View whose opaque geometry and ambient guides are ready.
     * @param pass Scene controls and clip extent used for reconstruction.
     * @param lighting World-to-clip transform and projection mode.
     * @param vao Context's fullscreen-triangle vertex array.
     */
    void Resolve(
        const GlesRenderTarget& target,
        const DrawPass&         pass,
        const SceneLighting&    lighting,
        GLuint                  vao);

    /**
     * @brief Access one diffuse gather, filter or resolve program when linked.
     * @param stage Program index in diffuse stage order.
     * @return Cached program or zero.
     */
    [[nodiscard]] GLuint IndirectProgram(std::size_t stage) const noexcept {
        return indirect_programs_[stage];
    }

    /**
     * @brief Configure the texture and camera bindings of a linked diffuse program.
     * @param stage Program index in diffuse stage order.
     * @param program Native program retained by the cache.
     */
    void SetIndirectProgram(std::size_t stage, GLuint program);

    /**
     * @brief Return the native screen-reflection program when it has been linked.
     * @param composite Select the reconstruction program instead of the ray trace.
     */
    [[nodiscard]] GLuint ReflectionProgram(bool composite = false) const noexcept {
        return reflection_programs_[composite];
    }

    /**
     * @brief Keep a linked reflection program and bind its fixed input units.
     * @param program Native linked program retained by this stage.
     * @param composite Whether this program reconstructs the traced atlas.
     */
    void SetReflectionProgram(GLuint program, bool composite = false);

    /**
     * @brief Trace against a pre-reflection snapshot and replace only valid specular hits.
     * @param target View receiving the reflected color.
     * @param pass Centered scene and reflection settings.
     * @param lighting World projection and environment data.
     * @param opaque Mipmapped opaque color captured before screen lighting.
     * @param environment Environment atlas or a valid placeholder when disabled.
     * @param vao Fullscreen-triangle vertex array.
     * @param atlas Alternate correction atlas, or null for direct reflection.
     * @param history Previous accepted atlas texture, or zero.
     */
    void ResolveReflections(
        const GlesRenderTarget& target,
        const DrawPass&         pass,
        const SceneLighting&    lighting,
        GLuint                  opaque,
        GLuint                  environment,
        GLuint                  vao,
        const GlesRenderTarget* atlas,
        GLuint                  history);

    /**
     * @brief Trace, filter and add the diffuse bounce before the scene's transparent suffix.
     * @param target Scene color and depth after the opaque prefix.
     * @param pass Diffuse and world-space light controls.
     * @param lighting Current projection and camera type.
     * @param opaque Pre-reflection scene color or the unmodified View attachment.
     * @param vao Fullscreen-triangle vertex array.
     * @param historyTarget Retained alternate atlas, or null for spatial filtering alone.
     * @param previousHistory Published atlas texture, or zero when there is no history yet.
     */
    void ResolveIndirect(
        const GlesRenderTarget& target,
        const DrawPass&         pass,
        const SceneLighting&    lighting,
        GLuint                  opaque,
        GLuint                  vao,
        const GlesRenderTarget* historyTarget,
        GLuint                  previousHistory);

    /**
     * @brief Retire extents no longer needed after this frame.
     */
    void EndFrame();

    /**
     * @brief Delete cached objects before releasing the renderer's current context.
     */
    void Reset() noexcept;

private:

    /**
     * @brief Prepare a half-float scratch color target on first use.
     * @param target Target name storage for one gather or filter.
     * @param size Its reduced dimensions in physical pixels.
     */
    void PrepareScratch(GlesRenderTarget& target, PixelSize size);

    /**
     * @brief Reuse or allocate a nearest-sampled guide or obscurance texture.
     * @param name Owned native texture name.
     * @param size Texture extent in physical pixels.
     * @param format Texture storage format.
     */
    void PrepareTexture(GLuint& name, PixelSize size, GLenum format = GL_RGBA16F);

    /**
     * @brief Upload bounded world-space records into one nearest-sampled float texture.
     * @param emission Shared records from the opaque scene, or empty for screen-only lighting.
     */
    void UploadEmitters(const std::shared_ptr<const EmissiveLighting>& emission);

    /**
     * @brief Release guide and scratch storage for one extent.
     * @param resources OpenGL objects recorded under that cache key.
     */
    void Destroy(const GlesAmbientAttachments& resources) noexcept;

    /**
     * @brief Submission context's native entry points.
     */
    const GlesApi& api_;

    /**
     * @brief Textures indexed by physical width and height, shared by sequential Views.
     */
    std::map<std::pair<int, int>, GlesAmbientAttachments> attachments_;

    /**
     * @brief Serial advanced by AO submissions and stored by each borrowed extent.
     */
    std::uint64_t epoch_{};

    /**
     * @brief Fullscreen programs and their reconstruction uniform locations.
     */
    std::array<GLuint, 3> programs_{};

    /**
     * @brief Cached matrix, trace and resolve uniform locations by stage.
     */
    std::array<std::array<GLint, 3>, 3> uniforms_{};

    /**
     * @brief Independent program and camera locations for diffuse screen lighting.
     */
    std::array<GLuint, 4>               indirect_programs_{};
    std::array<std::array<GLint, 5>, 4> indirect_uniforms_{};

    /**
     * @brief Float texture with the emitter storage size and last uploaded record identity.
     */
    GLuint                                emitter_texture_{};
    int                                   emitter_rows_{};
    std::weak_ptr<const EmissiveLighting> emitter_source_;

    /**
     * @brief Uploaded records, reused when a later paint has the same emissive and occluder
     * geometry.
     */
    std::vector<std::byte> emitter_bytes_;

    /**
     * @brief Cached screen-reflection module and its camera uniform locations.
     */
    std::array<GLuint, 2>                reflection_programs_{};
    std::array<std::array<GLint, 11>, 2> reflection_uniforms_{};

    /**
     * @brief Color-only resolve framebuffer shared by the Views.
     */
    GLuint resolve_framebuffer_{};
};

}  // namespace XOS::Nerion::Detail
#endif
