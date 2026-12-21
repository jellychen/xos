/**
 * @file scene-pipeline.cc
 * @brief Builds Vulkan's initial graphics pipeline and submits indexed and expanded draw packets.
 */

#include "scene-pipeline.h"
#include "../../clip-shift.h"
#include "frame-slot.h"
#include "lit-textures.h"
#include "mesh-push.h"
#include "msaa-sample-locations.h"
#include "../../../scene/morph-deltas.h"
#include "../../mesh-index-storage.h"
#include "../../wireframe-indices.h"
#include "../../point-uniforms.h"
#include "../../raster-instance.h"
#include "../../shadow-draw.h"
#include "../../shadow-indices.h"
#include "../../vertex-bytes.h"
#include "../../wide-line-endpoints.h"
#include "../../wide-line-uniforms.h"

#include <adapter-vulkan/wide-line-vertex-spirv.h>
#include <adapter-vulkan/wide-line-fragment-spirv.h>
#include <adapter-vulkan/wide-line-quad-vertex-spirv.h>
#include <adapter-vulkan/wide-line-quad-fragment-spirv.h>
#include <adapter-vulkan/gaussian-vertex-spirv.h>
#include <adapter-vulkan/volume-vertex-spirv.h>
#include <adapter-vulkan/volume-0-fragment-spirv.h>
#include <adapter-vulkan/volume-1-fragment-spirv.h>
#include <adapter-vulkan/volume-2-fragment-spirv.h>
#include <adapter-vulkan/volume-3-fragment-spirv.h>

#include <adapter-vulkan/gaussian-fragment-spirv.h>
#include <adapter-vulkan/basic-vertex-spirv.h>
#include <adapter-vulkan/basic-fragment-spirv.h>
#include <adapter-vulkan/basic-shadow-mask-fragment-spirv.h>
#include <adapter-vulkan/deformed-vertex-spirv.h>
#include <adapter-vulkan/textured-vertex-spirv.h>
#include <adapter-vulkan/textured-deformed-vertex-spirv.h>
#include <adapter-vulkan/textured-fragment-spirv.h>
#include <adapter-vulkan/depth-mirror-vertex-spirv.h>
#include <adapter-vulkan/depth-mirror-fragment-spirv.h>
#include <adapter-vulkan/textured-shadow-mask-fragment-spirv.h>
#include <adapter-vulkan/lit-vertex-spirv.h>
#include <adapter-vulkan/lit-deformed-vertex-spirv.h>
#include <adapter-vulkan/lit-fragment-spirv.h>
#include <adapter-vulkan/sky-fragment-spirv.h>
#include <adapter-vulkan/normal-vertex-spirv.h>
#include <adapter-vulkan/instanced-normal-vertex-spirv.h>
#include <adapter-vulkan/normal-fragment-spirv.h>
#include <adapter-vulkan/transmission-fragment-spirv.h>
#include <adapter-vulkan/shadowed-fragment-spirv.h>
#include <adapter-vulkan/shadowed-transmission-fragment-spirv.h>
#include <adapter-vulkan/shadow-clip-fragment-spirv.h>
#include <adapter-vulkan/shadow-instances-vertex-spirv.h>
#include <adapter-vulkan/shadow-mask-fragment-spirv.h>
#include <adapter-vulkan/point-vertex-spirv.h>
#include <adapter-vulkan/morph-point-vertex-spirv.h>
#include <adapter-vulkan/morph-unit-point-vertex-spirv.h>
#include <adapter-vulkan/morph-unit-uv-point-vertex-spirv.h>
#include <adapter-vulkan/morph-uv-point-vertex-spirv.h>
#include <adapter-vulkan/unit-point-vertex-spirv.h>
#include <adapter-vulkan/unit-uv-point-vertex-spirv.h>
#include <adapter-vulkan/large-point-vertex-spirv.h>
#include <adapter-vulkan/large-uv-point-vertex-spirv.h>
#include <adapter-vulkan/uv-point-vertex-spirv.h>
#include <adapter-vulkan/point-fragment-spirv.h>
#include <adapter-vulkan/mapped-point-fragment-spirv.h>

#include <adapter-vulkan/colored-basic-vertex-spirv.h>
#include <adapter-vulkan/colored-basic-fragment-spirv.h>
#include <adapter-vulkan/colored-basic-shadow-mask-fragment-spirv.h>
#include <adapter-vulkan/colored-deformed-vertex-spirv.h>
#include <adapter-vulkan/colored-textured-vertex-spirv.h>
#include <adapter-vulkan/colored-textured-deformed-vertex-spirv.h>
#include <adapter-vulkan/colored-textured-fragment-spirv.h>
#include <adapter-vulkan/colored-textured-shadow-mask-fragment-spirv.h>
#include <adapter-vulkan/colored-lit-vertex-spirv.h>
#include <adapter-vulkan/colored-lit-deformed-vertex-spirv.h>
#include <adapter-vulkan/instanced-basic-vertex-spirv.h>
#include <adapter-vulkan/colored-instanced-basic-vertex-spirv.h>
#include <adapter-vulkan/instanced-textured-vertex-spirv.h>
#include <adapter-vulkan/colored-instanced-textured-vertex-spirv.h>
#include <adapter-vulkan/instanced-lit-vertex-spirv.h>
#include <adapter-vulkan/colored-instanced-lit-vertex-spirv.h>
#include <adapter-vulkan/colored-lit-fragment-spirv.h>
#include <adapter-vulkan/colored-transmission-fragment-spirv.h>
#include <adapter-vulkan/colored-shadowed-fragment-spirv.h>
#include <adapter-vulkan/colored-shadowed-transmission-fragment-spirv.h>
#include <adapter-vulkan/colored-shadow-mask-fragment-spirv.h>
#include <adapter-vulkan/ambient-basic-fragment-spirv.h>
#include <adapter-vulkan/ambient-colored-basic-fragment-spirv.h>
#include <adapter-vulkan/ambient-colored-lit-fragment-spirv.h>
#include <adapter-vulkan/ambient-colored-shadowed-fragment-spirv.h>
#include <adapter-vulkan/ambient-colored-textured-fragment-spirv.h>
#include <adapter-vulkan/ambient-lit-fragment-spirv.h>
#include <adapter-vulkan/ambient-sky-fragment-spirv.h>
#include <adapter-vulkan/ambient-mapped-point-fragment-spirv.h>
#include <adapter-vulkan/ambient-point-fragment-spirv.h>
#include <adapter-vulkan/ambient-shadowed-fragment-spirv.h>
#include <adapter-vulkan/ambient-textured-fragment-spirv.h>
#include <adapter-vulkan/ambient-wide-line-fragment-spirv.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <limits>
#include <optional>
#include <stdexcept>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Map color format and sample count to the compatible render-pass and pipeline caches.
 * @param hdr Whether the scene color uses RGBA16F.
 * @param samples Supported sample count from one through eight.
 * @param guideMode Guide layout selecting no guides, ambient-only or expanded response.
 * @return Cache slot shared by every draw in a View.
 */
unsigned RasterIndex(bool hdr, VkSampleCountFlagBits samples, unsigned guideMode = 0) noexcept {
    if (guideMode) {
        // The sampled guide path uses only single-sample RGBA8 or RGBA16F color.
        return 8u + 2u * (guideMode == 3u) + unsigned(hdr);
    }
    return 2u * std::countr_zero(static_cast<unsigned>(samples)) + unsigned(hdr);
}

/**
 * @brief Create a shader module from the Vulkan backend's embedded SPIR-V.
 * @param device Backend device that owns the affected resources.
 * @param words SPIR-V instruction words used to create a shader module.
 * @return The native shader module owned by the calling pipeline.
 */
VkShaderModule Shader(VkDevice device, std::span<const uint32_t> words) {
    const VkShaderModuleCreateInfo create{
        .sType    = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
        .codeSize = words.size_bytes(),
        .pCode    = words.data(),
    };
    VkShaderModule module = VK_NULL_HANDLE;
    CheckVulkan(
        vkCreateShaderModule(device, &create, nullptr, &module), "Creating Vulkan shader module");
    return module;
}

/**
 * @brief Graphics shader stages that consume the mesh push constants.
 */
constexpr auto meshStages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

/**
 * @brief Stride between material families in the mesh shader cache.
 */
constexpr unsigned kMaterialVariantStride = 512;

/**
 * @brief Cache offsets for PBR families and the background-only specialization.
 */
constexpr unsigned kStandardPbrVariant           = kMaterialVariantStride;
constexpr unsigned kExtendedPbrVariant           = 2 * kMaterialVariantStride;
constexpr unsigned kEnvironmentBackgroundVariant = 3 * kMaterialVariantStride;

/**
 * @brief Encode every forward pipeline input shared between preparation and draw recording.
 * @param raster Render target format, attachment set and sample layout.
 * @param variant Material shader, deformation, vertex formats and face policy.
 * @param draw Draw supplying the preset or custom blend state, depth, and color write settings.
 * @param backFaces Whether this pipeline is from the back-face phase of transparent rendering.
 * @param biased Whether the pipeline enables dynamic depth bias.
 * @param alphaCoverage Whether fragment alpha controls the multisample mask.
 * @return Portable integer key scoped to the native device. It contains no resource addresses.
 */
[[nodiscard]] std::uint64_t ForwardKey(
    unsigned    raster,
    unsigned    variant,
    const Draw& draw,
    bool        backFaces,
    bool        biased,
    bool        alphaCoverage) noexcept {
    const auto& material   = draw.Material();
    const auto  blendMode  = material.RasterBlendMode();
    const auto* custom     = material.RasterCustomBlend();
    const auto  blend      = custom ? MaterialBlendFactors(blendMode, custom).Key() : 0;
    const bool  depthTest  = material.depth_test_;
    const bool  depthWrite = draw.DepthWrite();
    const auto  depthCompare =
        DepthFunctionIndex(depthTest ? draw.DepthComparison() : DepthFunction::LESS_EQUAL);
    const auto flags = unsigned(depthTest) | (unsigned(depthWrite) << 1) |
                       (unsigned(backFaces) << 2) | (unsigned(biased) << 3) |
                       (unsigned(alphaCoverage) << 4) | (unsigned(material.color_write_) << 5);

    // Dynamic blend constants and depth offsets are set during draw recording.
    const auto shader = std::uint64_t(raster) * (4 * kMaterialVariantStride) + variant;
    const auto state  = (shader * kMaterialBlendModes + unsigned(blendMode)) * 64 + flags;
    return ((state * kDepthFunctions + depthCompare) << 22) | blend;
}

/**
 * @brief Select the smallest forward fragment family that can shade the material.
 * @param draw Packet used for both pipeline preparation and selection.
 * @return Shader cache offset for the draw's fragment family.
 */
unsigned MaterialVariant(const Draw& draw) noexcept {
    if (draw.environment_background_) {
        // The sky shares the lit descriptor set but compiles without the forward lighting body.
        return kEnvironmentBackgroundVariant;
    }
    const auto& material = draw.Material();
    const auto* physical = material.Standard();
    if (!physical) {
        return 0;
    }
    const auto& sheen    = physical->sheen_color_;
    const bool  extended = physical->alpha_map_ || physical->clearcoat_ > 0 ||
                          physical->ForwardAnisotropy() > 0 || physical->diffuse_roughness_ > 0 ||
                          physical->iridescence_ > 0 || sheen.r_ > 0 || sheen.g_ > 0 ||
                          sheen.b_ > 0 || (material.Transmissive() && physical->dispersion_ > 0);
    return extended ? kExtendedPbrVariant : kStandardPbrVariant;
}

/**
 * @brief Check for a scalar constant used in the RGB blend equation.
 * @param factor Source or destination RGB factor.
 * @return True when the Vulkan blend constant's RGB needs the authored alpha value.
 */
constexpr bool IsConstantAlphaFactor(MaterialBlendFactor factor) noexcept {
    using enum MaterialBlendFactor;
    return factor == CONSTANT_ALPHA || factor == ONE_MINUS_CONSTANT_ALPHA;
}

/**
 * @brief Supply portable dynamic blend constants, including for a constant alpha RGB factor.
 * @param custom Active material blend settings for this draw, if any.
 * @param nativeAlpha True for a device that consumes a separate alpha constant in RGB.
 * @return The four native constants, or no value for a preset pipeline.
 */
std::optional<std::array<float, 4>> VulkanBlendConstant(
    const MaterialCustomBlend* custom,
    bool                       nativeAlpha) noexcept {
    if (!custom) {
        return std::nullopt;
    }
    auto       constant = MaterialBlendConstant(custom->constant_);
    const auto factors  = MaterialBlendFactors(MaterialBlendMode::CUSTOM, custom);
    /*
     * On devices that use the scalar broadcast path, the RGB factor reads the
     * constant vector. Native factors can read alpha directly from the RGBA constant.
     */
    if (!nativeAlpha && (IsConstantAlphaFactor(factors.source_rgb_) ||
                         IsConstantAlphaFactor(factors.destination_rgb_))) {
        constant.fill(constant[3]);
    }
    return constant;
}

/**
 * @brief Select a forward pipeline without aliasing opaque and blended draws.
 * @param deformed Whether the vertex shader reads skin or morph buffers.
 * @param textured Whether an unlit material samples a color map.
 * @param lit Whether the material uses forward lighting.
 * @param blended Whether the pipeline blends color.
 * @param glass Whether the lit material samples the opaque backdrop.
 * @param shadowed Whether the lit material samples shadow maps.
 * @param facing Front face and culling bits returned by MeshFacing().
 * @param vertexColors Whether the shader reads a vertex color stream.
 * @param instanced Whether matrices are read through native instance ID.
 * @param wireframe Whether the same shader pair rasterizes independent triangle edges.
 * @param normalOutput Whether this draw encodes normals without full material varyings.
 * @return Cache index for the shader combination and raster facing.
 */
constexpr unsigned Variant(
    bool     deformed,
    bool     textured,
    bool     lit,
    bool     blended,
    bool     glass,
    bool     shadowed,
    unsigned facing,
    bool     vertexColors,
    bool     instanced    = false,
    bool     wireframe    = false,
    bool     normalOutput = false) noexcept {
    if (normalOutput) {
        // Reserve a separate family for facing, material blending and native instance ID.
        return 480u + facing + 4u * unsigned(instanced) + 8u * unsigned(blended);
    }
    // Unlit shaders specialize by texture presence. Lit shaders specialize by scene inputs.
    const unsigned flags   = unsigned(deformed) | (unsigned(blended) << 1);
    const unsigned shaders = lit ? 8u + (flags | (unsigned(glass) << 2) | (unsigned(shadowed) << 3))
                                 : flags | (unsigned(textured) << 2);
    if (wireframe) {
        // Lines have no face-culling variants. Reserve only the shader and stream combinations.
        return 384u + 24u * (unsigned(vertexColors) + 2u * unsigned(instanced)) + shaders;
    }
    return 24u * (facing + 4u * unsigned(vertexColors)) + shaders + 192u * unsigned(instanced);
}

/**
 * @brief Resolve raster culling and winding from the material and model transform.
 * @param draw Mesh draw with its world-space model matrix.
 * @param side Face selected for the command represented by this pipeline.
 * @return Bit zero enables culling. Bit one selects clockwise front faces.
 */
unsigned MeshFacing(const Draw& draw, MaterialSide side) noexcept {
    if (draw.Wireframe()) {
        return 0;
    }
    const bool cull = side != MaterialSide::DOUBLE;
    // Two-sided lit meshes still need correct front-face orientation for their normals.
    const bool mirrored = (cull || draw.Material().UsesSurfaceShader()) &&
                          glm::determinant(glm::mat3(draw.model_)) < 0;
    return unsigned(cull) | (unsigned(mirrored) << 1);
}

/**
 * @brief Select which polygon face to cull without changing front-face classification.
 * @param facing Packed culling and winding returned by MeshFacing().
 * @param backFaces True when this command is intended to retain only the back faces.
 * @return Native culling flags for the current color draw.
 */
constexpr VkCullModeFlags MeshCullMode(unsigned facing, bool backFaces) noexcept {
    if (backFaces) {
        return VK_CULL_MODE_FRONT_BIT;
    }
    return (facing & 1u) ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE;
}

/**
 * @brief Common triangle state for forward shading and atlas casters.
 * @param context Vulkan device and enabled features for graphics pipeline creation.
 * @param vertexShader Compiled vertex shader used by the pipeline.
 * @param fragmentShader Compiled fragment shader for the requested pipeline.
 * @param attributeCount Number of explicit mesh or wide-line inputs. Zero selects all wide-line
 * inputs.
 * @param layout Native descriptor, vertex or image layout used by the operation.
 * @param renderPass Native render pass compatible with the pipeline.
 * @param blendMode Fixed-function operation for the fragment's premultiplied output.
 * @param depthOnly Whether the pass omits color output.
 * @param cullMode Which faces the rasterizer culls.
 * @param frontFace Winding order the rasterizer considers front-facing.
 * @param vertexColors Whether the vertex shader consumes the optional color attribute.
 * @param pointInstances Whether the vertex binding advances once per quad instance.
 * @param linearDepthWrite Whether lines or points update depth after the inclusive test.
 * @param unitPoints Whether the point shader uses a one-pixel point list.
 * @param pointUvs Whether the point shader reads the optional UV stream.
 * @param topology Immutable connectivity for ordinary vertex streams.
 * @param samples Native raster sample count of the compatible render pass.
 * @param guideMode Guide layout selecting no guides, ambient-only or expanded response.
 * @param triangleDepthWrite Explicit triangle depth-write state, or the blend-mode default.
 * @param depthTest Whether fragment depth is tested in the destination attachment.
 * @param compare Camera depth function used by the forward pass.
 * @param colorWrite Whether to store the fragment's scene color and guide outputs.
 * @param biased Whether to enable native depth bias with dynamic factors.
 * @param custom Borrowed blend factors and equations for CUSTOM mode.
 * @param alphaCoverage Whether fragment alpha controls the multisample mask.
 * @param normalInput Whether to declare only position and normal in the mesh's vertex buffer.
 * @param fragmentSpecialization Optional shader specialization valid until pipeline creation
 * returns.
 * @param mirroredSamples Whether to use the four-sample canvas coverage pattern.
 * @param volume Bind instance matrices instead of surface vertex attributes.
 * @return The pipeline owned by the caller for the requested raster state.
 */
VkPipeline CreateMeshRaster(
    const VulkanContext&           context,
    std::span<const std::uint32_t> vertexShader,
    std::span<const std::uint32_t> fragmentShader,
    unsigned                       attributeCount,
    VkPipelineLayout               layout,
    VkRenderPass                   renderPass,
    MaterialBlendMode              blendMode,
    bool                           depthOnly,
    VkCullModeFlags                cullMode,
    VkFrontFace                    frontFace,
    bool                           vertexColors,
    bool                           pointInstances         = false,
    bool                           linearDepthWrite       = true,
    bool                           unitPoints             = false,
    bool                           pointUvs               = false,
    PrimitiveTopology              topology               = PrimitiveTopology::TRIANGLES,
    VkSampleCountFlagBits          samples                = VK_SAMPLE_COUNT_1_BIT,
    unsigned                       guideMode              = 0,
    std::optional<bool>            triangleDepthWrite     = std::nullopt,
    bool                           depthTest              = true,
    DepthFunction                  compare                = DepthFunction::LESS_EQUAL,
    bool                           colorWrite             = true,
    bool                           biased                 = false,
    const MaterialCustomBlend*     custom                 = nullptr,
    bool                           alphaCoverage          = false,
    bool                           normalInput            = false,
    const VkSpecializationInfo*    fragmentSpecialization = nullptr,
    bool                           mirroredSamples        = false,
    bool                           volume                 = false) {
    const auto                    device = context.device_;
    std::array<VkShaderModule, 2> modules{};
    VkPipeline                    native{};
    try {
        modules[0] = Shader(device, vertexShader);
        if (!fragmentShader.empty()) {
            modules[1] = Shader(device, fragmentShader);
        }
        std::array stages{
            VkPipelineShaderStageCreateInfo{
                                            .sType  = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                            .stage  = VK_SHADER_STAGE_VERTEX_BIT,
                                            .module = modules[0],
                                            .pName  = "main",
                                            },
            VkPipelineShaderStageCreateInfo{
                                            .sType               = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                            .stage               = VK_SHADER_STAGE_FRAGMENT_BIT,
                                            .module              = modules[1],
                                            .pName               = "main",
                                            .pSpecializationInfo = fragmentSpecialization,
                                            },
        };
        std::array bindings{
            VkVertexInputBindingDescription{0,                sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX                                            },
            VkVertexInputBindingDescription{
                                            1, sizeof(Geometry::SecondaryUv), VK_VERTEX_INPUT_RATE_VERTEX},
            VkVertexInputBindingDescription{2,                 sizeof(Color), VK_VERTEX_INPUT_RATE_VERTEX},
        };
        constexpr std::array attributes{
            VkVertexInputAttributeDescription{
                                              0, 0,    VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, position_)},
            VkVertexInputAttributeDescription{1, 0,       VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex,       uv_)},
            VkVertexInputAttributeDescription{
                                              2, 0,    VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex,   normal_)},
            VkVertexInputAttributeDescription{
                                              3, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Vertex,  tangent_)},
        };
        static_assert(
            offsetof(Vertex, tangent_sign_) == offsetof(Vertex, tangent_) + 3 * sizeof(float));
        static_assert(sizeof(Color) == 4 * sizeof(float));
        // Declare only the input ranges used by this shader variant.
        std::array<VkVertexInputAttributeDescription, 8> vertexAttributes{};
        if (normalInput) {
            vertexAttributes[0] = attributes[0];
            vertexAttributes[1] = attributes[2];
        } else {
            std::copy_n(attributes.begin(), attributeCount, vertexAttributes.begin());
        }
        const bool coordinates          = !normalInput && attributeCount > 1;
        auto       nativeAttributeCount = normalInput ? 2u : attributeCount;
        if (coordinates) {
            for (unsigned channel = 0; channel < 3; ++channel) {
                vertexAttributes[nativeAttributeCount++] = {
                    4 + channel,
                    1,
                    VK_FORMAT_R32G32_SFLOAT,
                    static_cast<std::uint32_t>(channel * sizeof(Vec2))};
            }
        }
        if (vertexColors) {
            vertexAttributes[nativeAttributeCount++] = {7, 2, VK_FORMAT_R32G32B32A32_SFLOAT, 0};
            if (!coordinates) {
                // Preserve the shader binding number while skipping the unused UV binding.
                bindings[1] = bindings[2];
            }
        }
        const auto pointRate =
            unitPoints ? VK_VERTEX_INPUT_RATE_VERTEX : VK_VERTEX_INPUT_RATE_INSTANCE;
        const std::array pointBindings{
            VkVertexInputBindingDescription{0, sizeof(PointVertex), pointRate},
            VkVertexInputBindingDescription{1,        sizeof(Vec2), pointRate}
        };
        constexpr std::array pointAttributes{
            VkVertexInputAttributeDescription{
                                              0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(PointVertex, position_)},
            VkVertexInputAttributeDescription{
                                              1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(PointVertex, color_)},
            VkVertexInputAttributeDescription{2, 1, VK_FORMAT_R32G32_SFLOAT, 0}
        };
        const bool                            wide = topology == PrimitiveTopology::WIDE_LINES;
        const VkVertexInputBindingDescription wideBinding{
            0,
            static_cast<std::uint32_t>(
                attributeCount == 2 ? sizeof(WideLineEndpoints) : sizeof(LineSegment)),
            VK_VERTEX_INPUT_RATE_INSTANCE};
        constexpr std::array<VkVertexInputAttributeDescription, 7> wideAttributes{
            {
             {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(LineSegment, start_)},
             {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(LineSegment, end_)},
             {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(LineSegment, start_color_)},
             {3, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(LineSegment, end_color_)},
             {4, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(LineSegment, start_distance_)},
             {5, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(LineSegment, previous_)},
             {6, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(LineSegment, next_)},
             }
        };
        const bool gaussian = topology == PrimitiveTopology::GAUSSIAN_SPLATS;
        constexpr VkVertexInputBindingDescription gaussianBinding{
            0, sizeof(ProjectedGaussian), VK_VERTEX_INPUT_RATE_INSTANCE};
        constexpr std::array<VkVertexInputAttributeDescription, 3> gaussianAttributes{
            {
             {0, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(ProjectedGaussian, center_)},
             {1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(ProjectedGaussian, axes_)},
             {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(ProjectedGaussian, color_)},
             }
        };
        VkPipelineVertexInputStateCreateInfo vertex{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
            .vertexBindingDescriptionCount =
                (wide || gaussian)
                    ? 1u
                    : (pointInstances ? 1u + unsigned(pointUvs)
                                      : 1u + unsigned(coordinates) + unsigned(vertexColors)),
            .pVertexBindingDescriptions =
                gaussian ? &gaussianBinding
                : wide   ? &wideBinding
                         : (pointInstances ? pointBindings.data() : bindings.data()),
            .vertexAttributeDescriptionCount =
                gaussian ? std::uint32_t(gaussianAttributes.size())
                : wide   ? (attributeCount ? attributeCount : std::uint32_t(wideAttributes.size()))
                         : (pointInstances ? 2u + unsigned(pointUvs) : nativeAttributeCount),
            .pVertexAttributeDescriptions =
                gaussian ? gaussianAttributes.data()
                : wide   ? wideAttributes.data()
                         : (pointInstances ? pointAttributes.data() : vertexAttributes.data()),
        };
        /*
         * Each field placement provides its local matrix and inverse. The strip
         * has no authored vertex stream. Its four corners come from gl_VertexIndex.
         */
        constexpr VkVertexInputBindingDescription placement{
            0, 2 * sizeof(Matrix), VK_VERTEX_INPUT_RATE_INSTANCE};
        if (volume) {
            for (unsigned i = 0; i < vertexAttributes.size(); ++i) {
                vertexAttributes[i] = {i, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 16u * i};
            }
            vertex.pVertexBindingDescriptions      = &placement;
            vertex.vertexBindingDescriptionCount   = 1;
            vertex.vertexAttributeDescriptionCount = 8;
            vertex.pVertexAttributeDescriptions    = vertexAttributes.data();
        }
        const bool line = topology == PrimitiveTopology::LINE_SEGMENTS ||
                          topology == PrimitiveTopology::LINE_STRIP ||
                          topology == PrimitiveTopology::LINE_LOOP;
        auto mode = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        if (pointInstances) {
            mode = unitPoints ? VK_PRIMITIVE_TOPOLOGY_POINT_LIST
                              : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
        } else if (wide || gaussian) {
            mode = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
        } else if (line) {
            // Closed loops already contain a final element referencing their first vertex.
            mode = topology == PrimitiveTopology::LINE_SEGMENTS ? VK_PRIMITIVE_TOPOLOGY_LINE_LIST
                                                                : VK_PRIMITIVE_TOPOLOGY_LINE_STRIP;
        }
        const VkPipelineInputAssemblyStateCreateInfo assembly{
            .sType    = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
            .topology = mode,
        };
        constexpr VkPipelineViewportStateCreateInfo viewport{
            .sType         = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
            .viewportCount = 1,
            .scissorCount  = 1,
        };
        const VkPipelineRasterizationStateCreateInfo raster{
            .sType           = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
            .polygonMode     = VK_POLYGON_MODE_FILL,
            .cullMode        = cullMode,
            .frontFace       = frontFace,
            .depthBiasEnable = VkBool32(biased),
            .lineWidth       = 1,
        };
        constexpr VkPipelineSampleLocationsStateCreateInfoEXT kCanvasSamples{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SAMPLE_LOCATIONS_STATE_CREATE_INFO_EXT,
            .sampleLocationsEnable = VK_TRUE,
            .sampleLocationsInfo   = kVulkanMirroredSampleInfo,
        };
        const VkPipelineMultisampleStateCreateInfo multisample{
            .sType                 = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
            .pNext                 = mirroredSamples ? &kCanvasSamples : nullptr,
            .rasterizationSamples  = samples,
            .alphaToCoverageEnable = VkBool32(alphaCoverage),
        };
        const bool blended = blendMode != MaterialBlendMode::NONE;
        constexpr std::array<VkCompareOp, kDepthFunctions> kDepth{
            VK_COMPARE_OP_NEVER,
            VK_COMPARE_OP_LESS,
            VK_COMPARE_OP_EQUAL,
            VK_COMPARE_OP_LESS_OR_EQUAL,
            VK_COMPARE_OP_GREATER,
            VK_COMPARE_OP_NOT_EQUAL,
            VK_COMPARE_OP_GREATER_OR_EQUAL,
            VK_COMPARE_OP_ALWAYS};
        const VkPipelineDepthStencilStateCreateInfo depthState{
            .sType            = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
            .depthTestEnable  = VkBool32(depthTest),
            .depthWriteEnable = VkBool32(
                depthTest &&
                ((pointInstances || line || wide) ? linearDepthWrite
                                                  : triangleDepthWrite.value_or(!blended))),
            // Preserve the closest caster in the atlas, independently of its camera comparison.
            .depthCompareOp =
                depthOnly && !line ? VK_COMPARE_OP_LESS : kDepth[DepthFunctionIndex(compare)],
        };
        constexpr std::array<VkBlendFactor, kMaterialBlendFactors> kFactors{
            VK_BLEND_FACTOR_ZERO,
            VK_BLEND_FACTOR_ONE,
            VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
            VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR,
            VK_BLEND_FACTOR_DST_COLOR,
            VK_BLEND_FACTOR_SRC_COLOR,
            VK_BLEND_FACTOR_SRC_ALPHA,
            VK_BLEND_FACTOR_DST_ALPHA,
            VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA,
            VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR,
            VK_BLEND_FACTOR_SRC_ALPHA_SATURATE,
            VK_BLEND_FACTOR_CONSTANT_COLOR,
            VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR,
            VK_BLEND_FACTOR_CONSTANT_ALPHA,
            VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA};
        constexpr std::array<VkBlendOp, kMaterialBlendEquations> kOperations{
            VK_BLEND_OP_ADD,
            VK_BLEND_OP_SUBTRACT,
            VK_BLEND_OP_REVERSE_SUBTRACT,
            VK_BLEND_OP_MIN,
            VK_BLEND_OP_MAX};
        const auto factors   = MaterialBlendFactors(blendMode, custom);
        const auto rgbFactor = [&](MaterialBlendFactor factor) {
            using enum MaterialBlendFactor;
            /*
             * Broadcast alpha through the color constant only on restricted devices.
             */
            if (!context.SupportsConstantAlphaColorBlend()) {
                if (factor == CONSTANT_ALPHA) {
                    return VK_BLEND_FACTOR_CONSTANT_COLOR;
                }
                if (factor == ONE_MINUS_CONSTANT_ALPHA) {
                    return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR;
                }
            }
            return kFactors[unsigned(factor)];
        };
        // Share the same write mask across the color and auxiliary attachments.
        constexpr VkColorComponentFlags kColorChannels =
            VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
            VK_COLOR_COMPONENT_A_BIT;
        const VkPipelineColorBlendAttachmentState blendAttachment{
            .blendEnable         = blended ? VK_TRUE : VK_FALSE,
            .srcColorBlendFactor = rgbFactor(factors.source_rgb_),
            .dstColorBlendFactor = rgbFactor(factors.destination_rgb_),
            .colorBlendOp        = kOperations[unsigned(factors.rgb_equation_)],
            .srcAlphaBlendFactor = kFactors[std::size_t(factors.source_alpha_)],
            .dstAlphaBlendFactor = kFactors[std::size_t(factors.destination_alpha_)],
            .alphaBlendOp        = kOperations[unsigned(factors.alpha_equation_)],
            .colorWriteMask      = colorWrite ? kColorChannels : 0,
        };
        // Even opaque unlit draws overwrite both guides to mask surfaces behind them.
        const std::array attachments{blendAttachment, blendAttachment, blendAttachment};
        const VkPipelineColorBlendStateCreateInfo blend{
            .sType           = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
            .attachmentCount = depthOnly ? 0u : (guideMode ? 3u : 1u),
            .pAttachments    = attachments.data(),
        };
        // Ordinary draws retain static zero bias. Authored factors reuse one dynamic pipeline.
        const bool       dynamicBlend = blendMode == MaterialBlendMode::CUSTOM;
        const std::array dynamics{
            VK_DYNAMIC_STATE_VIEWPORT,
            VK_DYNAMIC_STATE_SCISSOR,
            biased ? VK_DYNAMIC_STATE_DEPTH_BIAS : VK_DYNAMIC_STATE_BLEND_CONSTANTS,
            VK_DYNAMIC_STATE_BLEND_CONSTANTS};
        const VkPipelineDynamicStateCreateInfo dynamic{
            .sType             = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
            .dynamicStateCount = 2u + unsigned(biased) + unsigned(dynamicBlend),
            .pDynamicStates    = dynamics.data(),
        };
        VkGraphicsPipelineCreateInfo pipeline{
            .sType               = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
            .stageCount          = modules[1] ? 2u : 1u,
            .pStages             = stages.data(),
            .pVertexInputState   = &vertex,
            .pInputAssemblyState = &assembly,
            .pViewportState      = &viewport,
            .pRasterizationState = &raster,
            .pMultisampleState   = &multisample,
            .pDepthStencilState  = &depthState,
            .pColorBlendState    = &blend,
            .pDynamicState       = &dynamic,
            .layout              = layout,
            .renderPass          = renderPass,
        };
        CheckVulkan(
            vkCreateGraphicsPipelines(
                device, context.pipeline_cache_, 1, &pipeline, nullptr, &native),
            "Creating Vulkan mesh pipeline");
    } catch (...) {
        for (const auto module : modules) {
            vkDestroyShaderModule(device, module, nullptr);
        }
        vkDestroyPipeline(device, native, nullptr);
        throw;
    }
    for (const auto module : modules) {
        vkDestroyShaderModule(device, module, nullptr);
    }
    return native;
}

/**
 * @brief Select a depth pipeline for the caster's coverage, deformation and culling.
 * @param caster Coverage and face settings of the mesh in the light-space pass.
 * @param lit Whether the draw needs the forward surface shader for its silhouette.
 * @param deformed Whether vertex deformation is enabled for the draw.
 * @param texturedMask Whether a basic cutout reads its base color map.
 * @param vertexColors Whether a cutout reads interpolated vertex alpha.
 * @param clipped Whether an opaque caster needs a depth-only clipping shader.
 * @param topology Effective connectivity after applying material wireframe.
 * @return Index of the selected shadow pipeline variant.
 */
unsigned ShadowVariant(
    const ShadowDraw& caster,
    bool              lit,
    bool              deformed,
    bool              texturedMask,
    bool              vertexColors,
    bool              clipped,
    PrimitiveTopology topology) noexcept {
    // One unculled state and two winding states for each single-sided mode.
    const unsigned culling =
        caster.side_ == MaterialSide::DOUBLE
            ? 0u
            : 1u + unsigned(caster.mirrored_) + 2u * unsigned(caster.side_ == MaterialSide::FRONT);
    // Basic depth needs separate fragment variants for uniform and textured cutout coverage.
    const unsigned mask = unsigned(caster.alpha_mask_) + unsigned(texturedMask);
    const unsigned pipeline =
        lit ? 30u + unsigned(deformed) + 2u * unsigned(caster.alpha_mask_) + 4u * culling
            : unsigned(deformed) + 2u * mask + 6u * culling;
    const unsigned primitive = unsigned(topology == PrimitiveTopology::LINE_SEGMENTS) +
                               2u * unsigned(
                                        topology == PrimitiveTopology::LINE_STRIP ||
                                        topology == PrimitiveTopology::LINE_LOOP);
    return pipeline + 50u * unsigned(vertexColors) + 100u * primitive +
           300u * unsigned(clipped && !caster.alpha_mask_);
}

/**
 * @brief Pack a basic mesh's coverage and base UV into the 128-byte Vulkan push block.
 * @param push Push block to write for both graphics stages.
 * @param draw Source of the base texture and optional secondary coordinate stream.
 * @param threshold Sample alpha cutoff, or a negative rule value for color.
 */
void PackBasicCoverage(VulkanMeshPush& push, const Draw& draw, float threshold) noexcept {
    if (draw.Material().map_) {
        const bool secondary = !draw.geometry_->SecondaryUvs().empty();
        push.base_uv_        = PackTextureUv(draw.Material().map_, secondary);
        // Channel 4 selects zero coordinates without reading the absent secondary attributes.
        if (!secondary && push.base_uv_[0].w > 0.0f) {
            push.base_uv_[0].w = 4.0f;
        }
    }
    push.base_uv_[1].w = threshold;
}

/**
 * @brief Mesh input bindings known to be current in one render pass.
 * @details The frame slot owns both buffers. Reset after binding a non-mesh vertex layout.
 */
struct VulkanMeshBinding {
    /**
     * @brief Allocation that determines the mesh vertex streams and original index offset.
     */
    const VulkanBuffer* geometry_{};

    /**
     * @brief Optional alternate index allocation for the bound mesh.
     */
    const VulkanBuffer* elements_{};
};

/**
 * @brief Select a narrow element type for validated indices of small triangle meshes.
 * @param geometry Immutable vertex and connectivity source.
 * @return Format used when uploading and rebinding the geometry's original indices.
 */
[[nodiscard]] VkIndexType MeshIndexType(const Geometry& geometry) noexcept {
    return UsesShortMeshIndices(geometry) ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32;
}

/**
 * @brief Bind a mesh's immutable streams when they differ from the last mesh draw.
 * @param commands Native command recording context for the current frame.
 * @param binding Current input bindings in this pass.
 * @param draw Recorded draw item to encode.
 * @param buffer Mesh allocation containing the original geometry and indices.
 * @param elements Alternate element-only buffer, or null for the original topology.
 */
void BindMesh(
    VkCommandBuffer     commands,
    VulkanMeshBinding&  binding,
    const Draw&         draw,
    const VulkanBuffer& buffer,
    const VulkanBuffer* elements = nullptr) {
    // Draw range and pipeline changes preserve the immutable vertex and index layout.
    if (binding.geometry_ == &buffer && binding.elements_ == elements) {
        return;
    }

    // Missing channels use a safe in-range binding. The shader substitutes zero coordinates
    // when the geometry has no auxiliary stream.
    const auto& geometry     = *draw.geometry_;
    const auto  uvOffset     = geometry.Vertices().size_bytes() + MeshIndexBytes(geometry);
    const bool  vertexColors = !geometry.Colors().empty();
    const std::array<VkDeviceSize, 3> offsets{
        0,
        geometry.SecondaryUvs().empty() ? 0u : uvOffset,
        vertexColors ? uvOffset + geometry.SecondaryUvs().size_bytes() : 0u};
    const std::array buffers{buffer.buffer_, buffer.buffer_, buffer.buffer_};
    vkCmdBindVertexBuffers(
        commands, 0, 2u + unsigned(vertexColors), buffers.data(), offsets.data());
    if (elements) {
        vkCmdBindIndexBuffer(commands, elements->buffer_, 0, VK_INDEX_TYPE_UINT32);
    } else if (!geometry.Indices().empty()) {
        vkCmdBindIndexBuffer(
            commands,
            buffer.buffer_,
            draw.geometry_->Vertices().size_bytes(),
            MeshIndexType(geometry));
    }
    binding = {&buffer, elements};
}

/**
 * @brief Submit indexed or sequential vertices using the bound pipeline's topology.
 * @param slot Fenced submission retaining the source and generated index buffers.
 * @param index Offset of this packet in the frame's geometry list.
 * @param draw Recorded draw item to encode.
 * @param instances Number of placements represented by this command.
 * @param elements Bound alternate element buffer, or null for the original geometry.
 */
void DrawMesh(
    const VulkanFrameSlot& slot,
    std::size_t            index,
    const Draw&            draw,
    std::uint32_t          instances = 1,
    const VulkanBuffer*    elements  = nullptr) {
    const auto commands = slot.commands_;
    const auto range    = draw.NativeRange(elements && draw.Wireframe());
    if (!elements && draw.geometry_->Indices().empty()) {
        vkCmdDraw(commands, range.count_, instances, range.first_, 0);
    } else {
        vkCmdDrawIndexed(commands, range.count_, instances, range.first_, 0, 0);
    }
    if (slot.loop_offsets_.empty() || !slot.loop_offsets_[index]) {
        return;
    }
    // The existing strip pipeline renders the last-to-first edge from two original indices.
    // Restore the tracked index binding for following draws that reuse these streams.
    const auto offset = (slot.loop_offsets_[index] - 1) * 2 * sizeof(std::uint32_t);
    vkCmdBindIndexBuffer(commands, slot.loop_closures_->buffer_, offset, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexed(commands, 2, instances, 0, 0, 0);
    vkCmdBindIndexBuffer(
        commands,
        elements ? elements->buffer_ : slot.geometry_[index]->buffer_,
        elements ? 0 : draw.geometry_->Vertices().size_bytes(),
        VK_INDEX_TYPE_UINT32);
}

/**
 * @brief Native rigid and deformable vertex programs reused by depth and color passes.
 */
constexpr std::array<std::array<std::span<const std::uint32_t>, 4>, 2> unlitVertices{
    {
     {kBasicVertexSpirv,
         kDeformedVertexSpirv,
         kTexturedVertexSpirv,
         kTexturedDeformedVertexSpirv},
     {kColoredBasicVertexSpirv,
         kColoredDeformedVertexSpirv,
         kColoredTexturedVertexSpirv,
         kColoredTexturedDeformedVertexSpirv},
     }
};

/**
 * @brief Native lit vertex programs indexed by color stream presence and deformation.
 */
constexpr std::array<std::array<std::span<const std::uint32_t>, 2>, 2> litVertices{
    {
     {kLitVertexSpirv, kLitDeformedVertexSpirv},
     {kColoredLitVertexSpirv, kColoredLitDeformedVertexSpirv},
     }
};

/**
 * @brief Encode the options that affect the native sprite pipeline.
 * @param draw Point packet whose material determines texture, blending and depth use.
 * @param native Whether the point can use the hardware point topology for this pass.
 * @return Index of the corresponding format-local pipeline.
 */
unsigned PointVariant(const Draw& draw, bool native) noexcept {
    const bool mapped = draw.Material().map_ || draw.PointSettings().alpha_map_;
    return unsigned(mapped) | (unsigned(draw.DepthWrite()) << 1) | (unsigned(native) << 2) |
           (unsigned(HasPointMapCoordinates(draw)) << 3) | (unsigned(!draw.Morph().empty()) << 4) |
           (unsigned(!draw.Material().depth_test_) << 5) |
           (unsigned(draw.Material().RasterBlendMode()) << 6);
}

/**
 * @brief Pack only the state needed by unlit line pipelines.
 * @param draw Recorded line whose texture and depth options choose the variant.
 * @return Format-local index shared by open and closed native line strips.
 */
unsigned LineVariant(const Draw& draw) noexcept {
    return unsigned(draw.geometry_->UsesLineStrip()) | (unsigned(draw.DepthWrite()) << 1) |
           (unsigned(bool(draw.Material().map_)) << 2) | (unsigned(!draw.Morph().empty()) << 3) |
           (unsigned(!draw.geometry_->Colors().empty()) << 4) |
           (unsigned(!draw.Material().depth_test_) << 5) |
           (unsigned(draw.Material().RasterBlendMode()) << 6);
}

/**
 * @brief Choose a color pass for one wide stroke's independent blend and depth states.
 * @param draw Recorded stroke material.
 * @param quad Whether to use the independent solid quad shaders.
 * @return Index of the selected pipeline in the destination format.
 */
unsigned WideLineVariant(const Draw& draw, bool quad) noexcept {
    return unsigned(draw.DepthWrite()) | (unsigned(!draw.Material().depth_test_) << 1) |
           (unsigned(quad) << 2) | (unsigned(draw.Material().RasterBlendMode()) << 3);
}

/**
 * @brief Index the mirror's culling, winding and camera depth state.
 * @param draw Depth-fading mirror draw borrowing the reflected camera's depth image.
 * @param facing Packed culling and winding bits.
 * @param backFaces Whether the variant draws back faces exclusively.
 * @return Format-local pipeline slot. The standard state occupies the first four entries.
 */
unsigned DepthMirrorVariant(const Draw& draw, unsigned facing, bool backFaces) noexcept {
    const unsigned depth = draw.Material().depth_test_ ? unsigned(!draw.DepthWrite()) : 2u;
    return facing + 4 * depth + 12 * unsigned(backFaces) +
           24 * unsigned(draw.Material().RasterBlendMode());
}

}  // namespace

/**
 * @brief Create layouts shared by depth-tested draws in either color format.
 * @param context Borrowed graphics context that must outlive the allocated resource.
 */
VulkanScenePipeline::VulkanScenePipeline(const VulkanContext& context) : context_(context) {
    try {
        constexpr VkPushConstantRange    push{meshStages, 0, sizeof(VulkanMeshPush)};
        const VkPipelineLayoutCreateInfo layoutInfo{
            .sType                  = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .pushConstantRangeCount = 1,
            .pPushConstantRanges    = &push,
        };
        constexpr std::array bindings{
            VkDescriptorSetLayoutBinding{
                                         0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr},
            VkDescriptorSetLayoutBinding{
                                         1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr},
        };
        const VkDescriptorSetLayoutCreateInfo descriptorInfo{
            .sType        = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .bindingCount = static_cast<std::uint32_t>(bindings.size()),
            .pBindings    = bindings.data()};
        CheckVulkan(
            vkCreateDescriptorSetLayout(
                context.device_, &descriptorInfo, nullptr, &deformation_bindings_),
            "Creating Vulkan deformation bindings");
        constexpr VkDescriptorSetLayoutBinding textureBinding{
            0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
        const VkDescriptorSetLayoutCreateInfo textureInfo{
            .sType        = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .bindingCount = 1,
            .pBindings    = &textureBinding,
        };
        CheckVulkan(
            vkCreateDescriptorSetLayout(context.device_, &textureInfo, nullptr, &texture_bindings_),
            "Creating Vulkan base-color bindings");
        constexpr std::array litUniforms{
            VkDescriptorSetLayoutBinding{
                                         0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,1,                   meshStages,nullptr                                                                                                                       },
            VkDescriptorSetLayoutBinding{
                                         1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1,                   meshStages,        nullptr},
            VkDescriptorSetLayoutBinding{
                                         2,         VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT,        nullptr},
            VkDescriptorSetLayoutBinding{
                                         3, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
                                         1, VK_SHADER_STAGE_FRAGMENT_BIT,
                                         nullptr                                                                                      },
            VkDescriptorSetLayoutBinding{
                                         4,         VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT,        nullptr},
            VkDescriptorSetLayoutBinding{
                                         5,         VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT,        nullptr},
            VkDescriptorSetLayoutBinding{
                                         6,         VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT,        nullptr}
        };
        const VkDescriptorSetLayoutCreateInfo litUniformInfo{
            .sType        = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .bindingCount = static_cast<std::uint32_t>(litUniforms.size()),
            .pBindings    = litUniforms.data()};
        CheckVulkan(
            vkCreateDescriptorSetLayout(
                context.device_, &litUniformInfo, nullptr, &lit_uniform_bindings_),
            "Creating Vulkan forward uniform bindings");
        // The fog prefix shares the lighting binding across meshes and wide lines.
        const std::array sets{deformation_bindings_, texture_bindings_, lit_uniform_bindings_};
        auto             texturedInfo = layoutInfo;
        texturedInfo.setLayoutCount   = static_cast<std::uint32_t>(sets.size());
        texturedInfo.pSetLayouts      = sets.data();
        CheckVulkan(
            vkCreatePipelineLayout(context.device_, &texturedInfo, nullptr, &layout_),
            "Creating Vulkan scene pipeline layout");
        CheckVulkan(
            vkCreatePipelineLayout(context.device_, &texturedInfo, nullptr, &deformed_layout_),
            "Creating Vulkan deformation layout");
        CheckVulkan(
            vkCreatePipelineLayout(context.device_, &texturedInfo, nullptr, &textured_layout_),
            "Creating Vulkan textured mesh layout");
        auto depthBinding    = textureBinding;
        depthBinding.binding = 1;
        const std::array mirrorBindings{textureBinding, depthBinding};
        auto             mirrorInfo = textureInfo;
        mirrorInfo.bindingCount     = static_cast<std::uint32_t>(mirrorBindings.size());
        mirrorInfo.pBindings        = mirrorBindings.data();
        CheckVulkan(
            vkCreateDescriptorSetLayout(
                context.device_, &mirrorInfo, nullptr, &depth_mirror_bindings_),
            "Creating Vulkan depth mirror bindings");
        const std::array mirrorSets{
            depth_mirror_bindings_, texture_bindings_, lit_uniform_bindings_};
        auto mirrorLayout           = layoutInfo;
        mirrorLayout.setLayoutCount = static_cast<std::uint32_t>(mirrorSets.size());
        mirrorLayout.pSetLayouts    = mirrorSets.data();
        CheckVulkan(
            vkCreatePipelineLayout(context.device_, &mirrorLayout, nullptr, &depth_mirror_layout_),
            "Creating Vulkan depth mirror layout");
        // Each point map uses the existing single-image descriptor, including its own sampler.
        const std::array pointSets{texture_bindings_, texture_bindings_, lit_uniform_bindings_};
        auto             pointInfo = layoutInfo;
        pointInfo.setLayoutCount   = static_cast<uint32_t>(pointSets.size());
        pointInfo.pSetLayouts      = pointSets.data();
        CheckVulkan(
            vkCreatePipelineLayout(context.device_, &pointInfo, nullptr, &point_layout_),
            "Creating Vulkan textured point layout");
        // Static and animated fragments use the same map slots. The vertex shader reserves
        // set 3 for deformations even when a morphed point has no active maps.
        const std::array deformedPointSets{
            texture_bindings_, texture_bindings_, lit_uniform_bindings_, deformation_bindings_};
        pointInfo.setLayoutCount = static_cast<uint32_t>(deformedPointSets.size());
        pointInfo.pSetLayouts    = deformedPointSets.data();
        CheckVulkan(
            vkCreatePipelineLayout(context.device_, &pointInfo, nullptr, &deformed_point_layout_),
            "Creating Vulkan deformed point layout");
        std::array<VkDescriptorSetLayoutBinding, vulkanLitMapCount> litTextures{};
        for (std::uint32_t i = 0; i < litTextures.size(); ++i) {
            // Only the displacement map is visible in the vertex stage.
            litTextures[i] = {
                i,
                VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                1,
                i == vulkanDisplacementMap ? VK_SHADER_STAGE_VERTEX_BIT
                                           : VK_SHADER_STAGE_FRAGMENT_BIT,
                nullptr};
        }
        const VkDescriptorSetLayoutCreateInfo litTextureInfo{
            .sType        = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .bindingCount = static_cast<std::uint32_t>(litTextures.size()),
            .pBindings    = litTextures.data()};
        CheckVulkan(
            vkCreateDescriptorSetLayout(
                context.device_, &litTextureInfo, nullptr, &lit_texture_bindings_),
            "Creating Vulkan forward texture bindings");
        const VkSamplerCreateInfo backdropSampler{
            .sType        = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
            .magFilter    = VK_FILTER_LINEAR,
            .minFilter    = VK_FILTER_LINEAR,
            .mipmapMode   = VK_SAMPLER_MIPMAP_MODE_LINEAR,
            .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
            .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
            .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
            .maxLod       = VK_LOD_CLAMP_NONE};
        CheckVulkan(
            vkCreateSampler(context.device_, &backdropSampler, nullptr, &backdrop_sampler_),
            "Creating Vulkan backdrop sampler");
        auto shadowSampler       = backdropSampler;
        shadowSampler.magFilter  = VK_FILTER_NEAREST;
        shadowSampler.minFilter  = VK_FILTER_NEAREST;
        shadowSampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        shadowSampler.maxLod     = 0;
        CheckVulkan(
            vkCreateSampler(context.device_, &shadowSampler, nullptr, &shadow_sampler_),
            "Creating Vulkan depth atlas sampler");
        // Share the last set between shadows and transmission within Vulkan's core set limit.
        const std::array sceneBindings{
            VkDescriptorSetLayoutBinding{
                                         0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                         1, VK_SHADER_STAGE_FRAGMENT_BIT,
                                         &backdrop_sampler_                                                                    },
            VkDescriptorSetLayoutBinding{
                                         1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                         1, VK_SHADER_STAGE_FRAGMENT_BIT,
                                         &shadow_sampler_                                                                      },
            VkDescriptorSetLayoutBinding{
                                         2,         VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}
        };
        auto sceneInfo         = textureInfo;
        sceneInfo.bindingCount = static_cast<std::uint32_t>(sceneBindings.size());
        sceneInfo.pBindings    = sceneBindings.data();
        CheckVulkan(
            vkCreateDescriptorSetLayout(
                context.device_, &sceneInfo, nullptr, &scene_inputs_bindings_),
            "Creating Vulkan shadow and backdrop bindings");
        const std::array litSets{
            deformation_bindings_,
            lit_texture_bindings_,
            lit_uniform_bindings_,
            scene_inputs_bindings_};
        auto litInfo           = layoutInfo;
        litInfo.setLayoutCount = static_cast<std::uint32_t>(litSets.size());
        litInfo.pSetLayouts    = litSets.data();
        CheckVulkan(
            vkCreatePipelineLayout(context.device_, &litInfo, nullptr, &lit_layout_),
            "Creating Vulkan forward mesh layout");
    } catch (...) {
        Reset();
        throw;
    }
}

/**
 * @brief Prepare the pipelines for this target format and borrow their render pass.
 * @param frame Submission carrying the target configuration and camera lighting data.
 * @param drawPass View whose raster extent and sample offset determine native point eligibility.
 * @param split Whether the scene is split into opaque and later draws.
 * @param draws Draws in recorded submission order.
 * @param samples Supported scene sample count.
 * @param deformation Actual instance batches available in the fenced slot.
 * @param guideMode Guide layout selecting no guides, ambient-only or expanded response.
 * @param canvasAverage Store the samples without a hardware resolve attachment.
 * @return Borrowed render pass compatible with the selected scene configuration.
 */
VkRenderPass VulkanScenePipeline::PrepareRaster(
    const Frame&                  frame,
    const DrawPass&               drawPass,
    bool                          split,
    std::span<const Detail::Draw> draws,
    VkSampleCountFlagBits         samples,
    const VulkanDeformationFrame* deformation,
    unsigned                      guideMode,
    bool                          canvasAverage) {
    const auto& target          = frame.targets_[drawPass.target_];
    const bool  hdr             = target.hdr_;
    const bool  sampleDepth     = guideMode || target.sample_depth_;
    const bool  shadows         = drawPass.shadows_ != nullptr;
    const bool  orthographic    = frame.lighting_[drawPass.lighting_].eye_direction_.w > 0;
    const bool  mirroredSamples = target.UsesMirroredSampleLocations() &&
                                 samples == VK_SAMPLE_COUNT_4_BIT &&
                                 context_.SupportsMirroredMsaa();
    const auto raster = canvasAverage     ? canvas_raster_
                        : mirroredSamples ? mirrored_raster_ + unsigned(hdr)
                                          : RasterIndex(hdr, samples, guideMode);
    auto&      base   = render_passes_[raster];
    if (!base) {
        base = VulkanSceneTarget::CreateRenderPass(
            context_.device_,
            hdr,
            true,
            VK_ATTACHMENT_LOAD_OP_CLEAR,
            guideMode ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE,
            VK_ATTACHMENT_LOAD_OP_CLEAR,
            samples,
            false,
            guideMode,
            canvasAverage);
    }
    auto& pass = !guideMode && (sampleDepth || split) ? depth_passes_[raster] : base;
    if (!pass) {
        pass = VulkanSceneTarget::CreateRenderPass(
            context_.device_,
            hdr,
            true,
            VK_ATTACHMENT_LOAD_OP_CLEAR,
            VK_ATTACHMENT_STORE_OP_STORE,
            VK_ATTACHMENT_LOAD_OP_CLEAR,
            samples,
            split);
    }
    if (split && !resume_passes_[raster][sampleDepth]) {
        // Load opaque color and depth samples after the refraction source has been copied.
        resume_passes_[raster][sampleDepth] = VulkanSceneTarget::CreateRenderPass(
            context_.device_,
            hdr,
            true,
            VK_ATTACHMENT_LOAD_OP_LOAD,
            sampleDepth ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE,
            VK_ATTACHMENT_LOAD_OP_LOAD,
            samples);
    }
    // Walk the same batch starts as command encoding. A split can shorten a run to a singleton.
    auto instanceRuns = deformation ? deformation->InstanceRuns(drawPass.first_)
                                    : std::span<const VulkanRasterInstanceRun>{};
    for (std::size_t local = 0; local < draws.size(); ++local) {
        const auto& draw            = draws[local];
        const auto  index           = static_cast<std::size_t>(&draw - frame.draws_.data());
        const bool  captureBackface = drawPass.CapturesBackfacesAt(index);
        if (captureBackface && !draw.CapturesTransmissionBackface()) {
            continue;
        }
        const bool  depthTest     = draw.Material().depth_test_;
        const bool  depthWrite    = draw.DepthWrite();
        const auto  compare       = draw.DepthComparison();
        const bool  colorWrite    = draw.Material().color_write_;
        const bool  alphaCoverage = samples != VK_SAMPLE_COUNT_1_BIT && draw.AlphaToCoverage();
        const bool  biased        = draw.DepthBias().Enabled();
        const auto* custom        = draw.Material().RasterCustomBlend();
        const bool  splitFaces    = !captureBackface && draw.SplitsTransparentFaces();
        const auto  side          = captureBackface ? MaterialSide::BACK : draw.RasterSide();
        const bool  backFaces     = side == MaterialSide::BACK;
        if (draw.reflection_depth_) {
            const auto facing = MeshFacing(draw, splitFaces ? MaterialSide::FRONT : side);
            // Prepare the optional second face state with the same mirror shader and layout.
            for (unsigned face = 0; face <= unsigned(splitFaces); ++face) {
                const bool rear     = backFaces || face != 0;
                auto&      pipeline = AttachmentPipeline(
                    depth_mirror_pipelines_[raster][DepthMirrorVariant(draw, facing, rear)],
                    draw,
                    biased);
                if (pipeline) {
                    continue;
                }
                pipeline = CreateMeshRaster(
                    context_,
                    kDepthMirrorVertexSpirv,
                    kDepthMirrorFragmentSpirv,
                    1,
                    depth_mirror_layout_,
                    base,
                    draw.Material().RasterBlendMode(),
                    false,
                    MeshCullMode(facing, rear),
                    (facing & 2u) ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE,
                    false,
                    false,
                    true,
                    false,
                    false,
                    PrimitiveTopology::TRIANGLES,
                    samples,
                    0,
                    depthWrite,
                    depthTest,
                    compare,
                    colorWrite,
                    biased,
                    custom,
                    false,
                    false,
                    nullptr,
                    mirroredSamples);
            }
            continue;
        }
        if (const auto& packet = draw.PointSettings().volume_) {
            const unsigned mode     = packet->settings_.x;
            auto&          pipeline = volume_pipelines_[raster][mode];
            if (!pipeline) {
                static constexpr std::span<const std::uint32_t> fragments[]{
                    kVolume0FragmentSpirv,
                    kVolume1FragmentSpirv,
                    kVolume2FragmentSpirv,
                    kVolume3FragmentSpirv};
                pipeline = CreateMeshRaster(
                    context_,
                    kVolumeVertexSpirv,
                    fragments[mode],
                    0,
                    volumes_->layout_,
                    base,
                    MaterialBlendMode::NONE,
                    false,
                    VK_CULL_MODE_NONE,
                    VK_FRONT_FACE_COUNTER_CLOCKWISE,
                    false,
                    true,
                    true,
                    false,
                    false,
                    PrimitiveTopology::TRIANGLES,
                    samples,
                    0,
                    true,
                    true,
                    DepthFunction::LESS_EQUAL,
                    true,
                    false,
                    nullptr,
                    false,
                    false,
                    nullptr,
                    mirroredSamples,
                    true);
            }
            continue;
        }
        if (!draw.geometry_->GaussianInstances().empty()) {
            const auto blend    = draw.Material().RasterBlendMode();
            const auto key      = 2 * unsigned(blend) + unsigned(depthTest);
            auto&      pipeline = AttachmentPipeline(gaussian_pipelines_[raster][key], draw);
            if (!pipeline) {
                pipeline = CreateMeshRaster(
                    context_,
                    kGaussianVertexSpirv,
                    kGaussianFragmentSpirv,
                    0,
                    layout_,
                    base,
                    blend,
                    false,
                    VK_CULL_MODE_NONE,
                    VK_FRONT_FACE_COUNTER_CLOCKWISE,
                    false,
                    false,
                    false,
                    false,
                    false,
                    PrimitiveTopology::GAUSSIAN_SPLATS,
                    samples,
                    0,
                    false,
                    depthTest,
                    compare,
                    colorWrite,
                    false,
                    custom,
                    false,
                    false,
                    nullptr,
                    mirroredSamples);
            }
            continue;
        }
        if (!draw.geometry_->WideLineSegments().empty()) {
            const bool quad     = guideMode == 0 && WideLineUsesIndependentQuad(draw);
            auto&      pipeline = AttachmentPipeline(
                wide_line_pipelines_[raster][WideLineVariant(draw, quad)],
                draw,
                biased,
                alphaCoverage);
            if (!pipeline) {
                using ShaderWords   = std::span<const std::uint32_t>;
                const auto vertex   = quad ? ShaderWords{kWideLineQuadVertexSpirv}
                                           : ShaderWords{kWideLineVertexSpirv};
                const auto fragment = guideMode ? ShaderWords{kAmbientWideLineFragmentSpirv}
                                      : quad    ? ShaderWords{kWideLineQuadFragmentSpirv}
                                                : ShaderWords{kWideLineFragmentSpirv};
                pipeline            = CreateMeshRaster(
                    context_,
                    vertex,
                    fragment,
                    quad ? 2u : 0u,
                    layout_,
                    base,
                    draw.Material().RasterBlendMode(),
                    false,
                    VK_CULL_MODE_NONE,
                    VK_FRONT_FACE_COUNTER_CLOCKWISE,
                    false,
                    false,
                    depthWrite,
                    false,
                    false,
                    PrimitiveTopology::WIDE_LINES,
                    samples,
                    guideMode,
                    std::nullopt,
                    depthTest,
                    compare,
                    colorWrite,
                    biased,
                    custom,
                    alphaCoverage,
                    false,
                    nullptr,
                    mirroredSamples);
            }
            continue;
        }
        if (!draw.geometry_->PointVertices().empty()) {
            const auto limits = context_.PointLimits();
            const bool native = NativePointDiameter(
                                    draw,
                                    drawPass,
                                    target.size_,
                                    samples != VK_SAMPLE_COUNT_1_BIT,
                                    orthographic,
                                    limits) > 0;
            const auto key = PointVariant(draw, native);
            auto&      pipeline =
                AttachmentPipeline(point_pipelines_[raster][key], draw, false, alphaCoverage);
            if (!pipeline) {
                const bool mapped     = (key & 1u) != 0;
                const bool authoredUv = HasPointMapCoordinates(draw);
                const bool morphed    = !draw.Morph().empty();
                const std::array<std::span<const std::uint32_t>, 8> vertices{
                    kPointVertexSpirv,
                    kUnitPointVertexSpirv,
                    kUvPointVertexSpirv,
                    kUnitUvPointVertexSpirv,
                    kMorphPointVertexSpirv,
                    kMorphUnitPointVertexSpirv,
                    kMorphUvPointVertexSpirv,
                    kMorphUnitUvPointVertexSpirv};
                using ShaderWords = std::span<const std::uint32_t>;
                constexpr std::array<ShaderWords, 2> largeVertices{
                    kLargePointVertexSpirv, kLargeUvPointVertexSpirv};
                // The enabled device-wide feature allows the same PSO to draw all native sizes.
                const auto vertex =
                    native && !morphed && limits.maximum_ > 1
                        ? largeVertices[authoredUv]
                        : vertices
                              [unsigned(native) + 2 * unsigned(authoredUv) + 4 * unsigned(morphed)];
                constexpr std::array<std::array<ShaderWords, 2>, 2> fragments{
                    {{kPointFragmentSpirv, kMappedPointFragmentSpirv},
                     {kAmbientPointFragmentSpirv, kAmbientMappedPointFragmentSpirv}}
                };
                const auto fragment = fragments[guideMode != 0][mapped];
                pipeline            = CreateMeshRaster(
                    context_,
                    vertex,
                    fragment,
                    0,
                    morphed ? deformed_point_layout_ : (mapped ? point_layout_ : layout_),
                    base,
                    draw.Material().RasterBlendMode(),
                    false,
                    VK_CULL_MODE_NONE,
                    VK_FRONT_FACE_COUNTER_CLOCKWISE,
                    false,
                    true,
                    depthWrite,
                    native,
                    authoredUv,
                    PrimitiveTopology::TRIANGLES,
                    samples,
                    guideMode,
                    std::nullopt,
                    depthTest,
                    compare,
                    colorWrite,
                    false,
                    custom,
                    alphaCoverage,
                    false,
                    nullptr,
                    mirroredSamples);
            }
            continue;
        }
        // The instances are packed once for the frame. Neither phase may draw through its end.
        const auto  boundary = drawPass.OpaqueEnd();
        const auto  rangeEnd = index + (draws.size() - local);
        const auto  end      = split && index < boundary ? std::min(boundary, rangeEnd) : rangeEnd;
        const auto* run      = FindRasterInstanceRun(instanceRuns, index);
        const auto  instanceCount = run ? std::min(run->end_, end) - index : 1;
        const bool  instanced     = instanceCount > 1;
        const bool  deformed      = !instanced && deformation && deformation->At(index);
        const bool  textured      = draw.Material().map_ != nullptr || draw.reflection_.has_value();
        const bool  lit           = draw.Material().UsesSurfaceShader();
        const auto  blendMode     = draw.Material().RasterBlendMode();
        const bool  blended       = blendMode != MaterialBlendMode::NONE;
        const bool  glass         = draw.Material().Transmissive();
        const bool  shadowed = shadows && draw.Material().ReceivesShadows() && draw.receive_shadow_;
        const auto  facing   = MeshFacing(draw, splitFaces ? MaterialSide::FRONT : side);
        const bool  vertexColors    = !draw.geometry_->Colors().empty();
        const bool  wireframe       = draw.Wireframe();
        const bool  normalOutput    = draw.UsesUntexturedNormalOutput(guideMode != 0, deformed);
        const auto  materialVariant = MaterialVariant(draw);
        const auto  variant         = Variant(
                                 deformed,
                                 textured,
                                 lit,
                                 blended,
                                 glass,
                                 shadowed,
                                 facing,
                                 vertexColors,
                                 instanced,
                                 wireframe,
                                 normalOutput) +
                             materialVariant;
        const bool line    = draw.geometry_->IsLine();
        const bool forward = lit && !line;
        // Retain all variants through recording. The device trims only after queue submission.
        const auto prepare = [&](bool rear, bool useLine) {
            const auto key =
                forward ? ForwardKey(raster, variant, draw, rear, biased, alphaCoverage) : 0;
            auto& entry =
                forward
                    ? forward_pipelines_.Use(key)
                    : AttachmentPipeline(
                          useLine ? line_pipelines_[raster][LineVariant(draw)]
                                  : MeshColorPipeline(
                                        raster, variant, blendMode, depthTest, depthWrite, rear),
                          draw,
                          biased,
                          alphaCoverage);
            if (!entry) {
                CreateRaster(
                    base,
                    samples,
                    deformed,
                    textured,
                    lit,
                    blendMode,
                    glass,
                    shadowed,
                    facing,
                    vertexColors,
                    draw.Topology(),
                    depthTest,
                    depthWrite,
                    entry,
                    guideMode,
                    instanced,
                    rear,
                    compare,
                    colorWrite,
                    biased,
                    custom,
                    alphaCoverage,
                    normalOutput,
                    materialVariant,
                    mirroredSamples);
            }
        };
        prepare(backFaces, line);
        if (splitFaces) {
            prepare(true, false);
        }
        local += instanceCount - 1;
    }
    return pass;
}

/**
 * @brief Compile one layout, color format and shader combination on first use.
 * @param renderPass Compatible scene pass for this color format and sample count.
 * @param samples Native raster sample count of the render pass.
 * @param deformed Whether the geometry uses skinning or morph attributes.
 * @param textured Whether the shader samples material textures.
 * @param lit Lit material configuration or its descriptor layout.
 * @param blendMode Color attachment operation selected by the material.
 * @param glass Whether to read the transmission capture for the draw.
 * @param shadowed Whether the shader samples shadow data.
 * @param facing Culling and winding required by the draw.
 * @param vertexColors Whether the geometry has a linear RGBA stream.
 * @param topology Native vertex connectivity requested by the draw.
 * @param depthTest Whether this draw tests the scene depth before shading.
 * @param depthWrite Whether this draw updates scene depth after passing the test.
 * @param pipeline Destination pipeline cache entry.
 * @param guideMode Guide layout for the selected scene render pass.
 * @param instanced Whether the vertex stage consumes the prepared placement stream.
 * @param backFaces Whether only back faces can reach the fragment shader.
 * @param compare Camera-space comparison for this forward pipeline.
 * @param colorWrite Whether this draw updates the bound color attachments.
 * @param biased Whether to use dynamic polygon offset for this pipeline.
 * @param custom Borrowed blend factors and equations for CUSTOM mode.
 * @param alphaCoverage Whether fragment alpha controls the multisample mask.
 * @param normalOutput Whether the shader only encodes untextured surface normals.
 * @param materialVariant Cache offset identifying the fragment shader's material family.
 * @param mirroredSamples Whether to create the opaque canvas-coverage pipeline.
 */
void VulkanScenePipeline::CreateRaster(
    VkRenderPass               renderPass,
    VkSampleCountFlagBits      samples,
    bool                       deformed,
    bool                       textured,
    bool                       lit,
    MaterialBlendMode          blendMode,
    bool                       glass,
    bool                       shadowed,
    unsigned                   facing,
    bool                       vertexColors,
    PrimitiveTopology          topology,
    bool                       depthTest,
    bool                       depthWrite,
    VkPipeline&                pipeline,
    unsigned                   guideMode,
    bool                       instanced,
    bool                       backFaces,
    DepthFunction              compare,
    bool                       colorWrite,
    bool                       biased,
    const MaterialCustomBlend* custom,
    bool                       alphaCoverage,
    bool                       normalOutput,
    unsigned                   materialVariant,
    bool                       mirroredSamples) {
    using ShaderWords = std::span<const std::uint32_t>;
    constexpr std::array<std::array<ShaderWords, 2>, 2> unlitFragments{
        {
         {kBasicFragmentSpirv, kTexturedFragmentSpirv},
         {kColoredBasicFragmentSpirv, kColoredTexturedFragmentSpirv},
         }
    };
    constexpr std::array<std::array<ShaderWords, 4>, 2> litFragments{
        {
         {kLitFragmentSpirv,
             kTransmissionFragmentSpirv,
             kShadowedFragmentSpirv,
             kShadowedTransmissionFragmentSpirv},
         {kColoredLitFragmentSpirv,
             kColoredTransmissionFragmentSpirv,
             kColoredShadowedFragmentSpirv,
             kColoredShadowedTransmissionFragmentSpirv},
         }
    };
    constexpr std::array<std::array<ShaderWords, 2>, 2> ambientUnlit{
        {{kAmbientBasicFragmentSpirv, kAmbientTexturedFragmentSpirv},
         {kAmbientColoredBasicFragmentSpirv, kAmbientColoredTexturedFragmentSpirv}}
    };
    constexpr std::array<std::array<ShaderWords, 2>, 2> ambientLit{
        {{kAmbientLitFragmentSpirv, kAmbientShadowedFragmentSpirv},
         {kAmbientColoredLitFragmentSpirv, kAmbientColoredShadowedFragmentSpirv}}
    };
    constexpr std::array<std::array<ShaderWords, 3>, 2> instanceVertices{
        {{kInstancedBasicVertexSpirv, kInstancedTexturedVertexSpirv, kInstancedLitVertexSpirv},
         {kColoredInstancedBasicVertexSpirv,
          kColoredInstancedTexturedVertexSpirv,
          kColoredInstancedLitVertexSpirv}}
    };
    const bool sky          = materialVariant == kEnvironmentBackgroundVariant;
    const bool varyingColor = vertexColors || instanced;
    const auto fragment =
        sky ? (guideMode ? ShaderWords{kAmbientSkyFragmentSpirv} : ShaderWords{kSkyFragmentSpirv})
        : normalOutput ? ShaderWords{kNormalFragmentSpirv}
        : lit          ? (guideMode ? ambientLit[varyingColor][shadowed]
                                    : litFragments[varyingColor][2 * unsigned(shadowed) + unsigned(glass)])
                       : (guideMode ? ambientUnlit : unlitFragments)[varyingColor][textured];
    const auto vertex =
        normalOutput ? (instanced ? ShaderWords{kInstancedNormalVertexSpirv}
                                  : ShaderWords{kNormalVertexSpirv})
        : instanced  ? instanceVertices[vertexColors][lit ? 2u : unsigned(textured)]
        : lit        ? litVertices[vertexColors][deformed]
                     : unlitVertices[vertexColors][unsigned(deformed) + 2 * unsigned(textured)];
    const auto layout = lit ? lit_layout_
                            : (textured ? textured_layout_
                                        : ((deformed || instanced) ? deformed_layout_ : layout_));
    // Specialize the material family while keeping the same texture and View bindings.
    constexpr std::array<VkSpecializationMapEntry, 2> entries{
        {
         {0, 0, sizeof(VkBool32)},
         {1, sizeof(VkBool32), sizeof(VkBool32)},
         }
    };
    const std::array<VkBool32, 2> materialFeatures{
        materialVariant == kExtendedPbrVariant, materialVariant != 0};
    const VkSpecializationInfo specialization{
        static_cast<std::uint32_t>(entries.size()),
        entries.data(),
        sizeof(materialFeatures),
        materialFeatures.data()};
    pipeline = CreateMeshRaster(
        context_,
        vertex,
        fragment,
        lit ? 4u : (textured ? 2u : 1u),
        layout,
        renderPass,
        blendMode,
        false,
        MeshCullMode(facing, backFaces),
        (facing & 2u) ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE,
        vertexColors && !normalOutput,
        false,
        depthWrite,
        false,
        false,
        topology,
        samples,
        guideMode,
        depthWrite,
        depthTest,
        compare,
        colorWrite,
        biased,
        custom,
        alphaCoverage,
        normalOutput,
        lit && !normalOutput && !sky ? &specialization : nullptr,
        mirroredSamples);
    if (lit) {
        ++forward_pipeline_builds_;
    }
}

/**
 * @brief Select the regular or alternate pipeline cache for the requested raster policy.
 * @param raster Destination color, sample and guide combination.
 * @param variant Shader and facing index.
 * @param blendMode Fixed-function operation for the retained color.
 * @param depthTest Whether the pipeline uses the camera depth test.
 * @param depthWrite Whether a passing fragment stores its depth.
 * @param backFaces Whether only back faces are drawn.
 * @return Borrowed pipeline slot, which can be initialized by PrepareRaster().
 */
VkPipeline& VulkanScenePipeline::MeshColorPipeline(
    unsigned          raster,
    unsigned          variant,
    MaterialBlendMode blendMode,
    bool              depthTest,
    bool              depthWrite,
    bool              backFaces) {
    const bool blended = blendMode != MaterialBlendMode::NONE;
    if (variant < kExtendedPbrVariant && blendMode <= MaterialBlendMode::NORMAL && !backFaces &&
        depthTest && depthWrite != blended) {
        // Keep the common opaque write and transparent read paths as direct array lookups.
        return pipelines_[raster][variant / kMaterialVariantStride]
                         [variant % kMaterialVariantStride];
    }
    // The shader index and destination format stay part of the key even with depth disabled.
    const unsigned variantIndex = (4u * kMaterialVariantStride) * raster + variant;
    const unsigned depth        = depthTest ? unsigned(depthWrite) : 2u;
    const unsigned key          = 6 * (kMaterialBlendModes * variantIndex + unsigned(blendMode)) +
                         2 * depth + unsigned(backFaces);
    return alternate_raster_pipelines_[key];
}

/**
 * @brief Preserve direct array lookup for the ordinary mask and depth comparison.
 * @param standard Stable standard pipeline slot in this device's raster caches.
 * @param draw Packet supplying the comparison and the color write policy used in this View.
 * @param biased Whether this pipeline needs dynamic polygon offset.
 * @param alphaCoverage Whether fragment alpha controls the multisample mask.
 * @return Cache slot owning the selected pipeline handle.
 */
VkPipeline& VulkanScenePipeline::AttachmentPipeline(
    VkPipeline&        standard,
    const struct Draw& draw,
    bool               biased,
    bool               alphaCoverage) {
    // A disabled depth test never reaches the compare operation, so share that cache entry.
    const auto compare = DepthFunctionIndex(
        draw.Material().depth_test_ ? draw.DepthComparison() : DepthFunction::LESS_EQUAL);
    VkPipeline* slot = &standard;
    if (alphaCoverage || biased || !draw.Material().color_write_ ||
        compare != unsigned(DepthFunction::LESS_EQUAL)) {
        const auto variation = unsigned(!draw.Material().color_write_) + 2u * unsigned(biased) +
                               4u * unsigned(alphaCoverage);
        const auto key = compare + kDepthFunctions * variation;
        slot           = &attachment_pipelines_[&standard][key];
    }
    if (const auto* custom = draw.Material().RasterCustomBlend()) {
        const auto key = MaterialBlendFactors(MaterialBlendMode::CUSTOM, custom).Key();
        return custom_blend_pipelines_[slot][key];
    }
    return *slot;
}

/**
 * @brief Select the compact depth shader variant for face culling and mirrored placements.
 * @param caster Shadow-side policy of a prepared opaque instance run.
 * @return Index into the depth-only instance pipeline array.
 */
[[nodiscard]] static unsigned ShadowInstanceVariant(const ShadowDraw& caster) noexcept {
    return static_cast<unsigned>(caster.side_) + 3 * unsigned(caster.mirrored_);
}

/**
 * @brief Prepare the depth pipelines used by this view's casters and return their pass.
 * @param frame Frame data for the current submission.
 * @param plan Recorded data used to prepare the current pass or submission.
 * @param deformation Fenced slot whose compact caster batches were prepared, when available.
 * @return Borrowed depth render pass used for the prepared shadow draws.
 */
VkRenderPass VulkanScenePipeline::PrepareShadowRaster(
    const Frame&                  frame,
    const ShadowPlan&             plan,
    const VulkanDeformationFrame* deformation) {
    if (!shadow_pass_) {
        shadow_pass_ = VulkanShadowFrame::CreateRenderPass(context_.device_);
    }
    const auto  batches    = deformation ? deformation->ShadowBatches(plan)
                                         : std::span<const VulkanShadowInstanceBatch>{};
    std::size_t batchIndex = 0;
    for (std::size_t casterIndex = 0; casterIndex < plan.casters_.size(); ++casterIndex) {
        const auto       index   = plan.casters_[casterIndex];
        const bool       clipped = plan.Clipping(casterIndex) != 0;
        const auto&      draw    = frame.draws_[index];
        const ShadowDraw caster{draw};
        if (batchIndex < batches.size() && batches[batchIndex].first_caster_ == casterIndex) {
            auto& pipeline = shadow_instance_pipelines_[ShadowInstanceVariant(caster)];
            if (!pipeline) {
                const auto cull = MeshCullMode(
                    unsigned(caster.side_ != MaterialSide::DOUBLE),
                    caster.side_ == MaterialSide::BACK);
                const auto front =
                    caster.mirrored_ ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
                pipeline = CreateMeshRaster(
                    context_,
                    kShadowInstancesVertexSpirv,
                    {},
                    1,
                    deformed_layout_,
                    shadow_pass_,
                    MaterialBlendMode::NONE,
                    true,
                    cull,
                    front,
                    false);
            }
            const auto end = batches[batchIndex].end_caster_;
            do {
                ++batchIndex;
            } while (batchIndex < batches.size() &&
                     batches[batchIndex].first_caster_ == casterIndex);
            casterIndex = end - 1;
            continue;
        }
        const bool lit          = caster.NeedsSurfaceShader(draw);
        const bool deformed     = !draw.Palette().empty() || !draw.Morph().empty();
        const bool texturedMask = !lit && caster.alpha_mask_ && draw.Material().map_;
        const bool vertexColors = caster.alpha_mask_ && !draw.geometry_->Colors().empty();
        auto&      pipeline     = shadow_pipelines_[ShadowVariant(
            caster, lit, deformed, texturedMask, vertexColors, clipped, draw.Topology())];
        if (pipeline) {
            continue;
        }
        // Rigid surfaces without displacement or a cutout transform only their positions.
        // Other surface casters retain the forward vertex stage and its material layout.
        using ShaderWords = std::span<const std::uint32_t>;
        const auto vertex =
            lit ? litVertices[vertexColors][deformed]
                : unlitVertices[vertexColors][unsigned(deformed) + 2 * unsigned(texturedMask)];
        constexpr std::array<std::array<ShaderWords, 3>, 2> masks{
            {
             {kBasicShadowMaskFragmentSpirv,
                 kTexturedShadowMaskFragmentSpirv,
                 kShadowMaskFragmentSpirv},
             {kColoredBasicShadowMaskFragmentSpirv,
                 kColoredTexturedShadowMaskFragmentSpirv,
                 kColoredShadowMaskFragmentSpirv},
             }
        };
        const auto fragment =
            caster.alpha_mask_ ? masks[vertexColors][lit ? 2u : unsigned(texturedMask)]
                               : (clipped ? ShaderWords{kShadowClipFragmentSpirv} : ShaderWords{});
        const auto cull = MeshCullMode(
            unsigned(caster.side_ != MaterialSide::DOUBLE), caster.side_ == MaterialSide::BACK);
        const auto front =
            caster.mirrored_ ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
        pipeline = CreateMeshRaster(
            context_,
            vertex,
            fragment,
            lit ? 4u : (texturedMask ? 2u : 1u),
            lit ? lit_layout_
                : (texturedMask ? textured_layout_ : (deformed ? deformed_layout_ : layout_)),
            shadow_pass_,
            MaterialBlendMode::NONE,
            true,
            cull,
            front,
            vertexColors,
            false,
            true,
            false,
            false,
            draw.Topology());
    }
    return shadow_pass_;
}

/**
 * @brief Release the graphics pipeline, render pass and geometry cache.
 */
VulkanScenePipeline::~VulkanScenePipeline() {
    Reset();
}

/**
 * @brief Remove evicted handles from the live cache without destroying pipelines in use.
 * @param limit Maximum number of reusable pipelines to keep.
 * @param retired Destination reserved to fit the eviction batch.
 */
void VulkanScenePipeline::TrimForwardPipelines(
    std::size_t              limit,
    std::vector<VkPipeline>& retired) noexcept {
    forward_pipelines_.Trim(limit, [&](VkPipeline pipeline) {
        // An interrupted preparation can leave an empty slot.
        if (pipeline) {
            retired.push_back(pipeline);
        }
    });
}

/**
 * @brief Destroy created native handles, including on a partially failed construction.
 */
void VulkanScenePipeline::Reset() noexcept {
    forward_pipelines_.Trim(
        0, [this](VkPipeline pipeline) { vkDestroyPipeline(context_.device_, pipeline, nullptr); });
    for (const auto& entry : custom_blend_pipelines_) {
        for (const auto& variant : entry.second) {
            vkDestroyPipeline(context_.device_, variant.second, nullptr);
        }
    }
    custom_blend_pipelines_.clear();
    for (const auto& entry : attachment_pipelines_) {
        for (const auto pipeline : entry.second) {
            vkDestroyPipeline(context_.device_, pipeline, nullptr);
        }
    }
    attachment_pipelines_.clear();
    for (const auto& entry : alternate_raster_pipelines_) {
        vkDestroyPipeline(context_.device_, entry.second, nullptr);
    }
    alternate_raster_pipelines_.clear();
    for (const auto pipeline : shadow_pipelines_) {
        vkDestroyPipeline(context_.device_, pipeline, nullptr);
    }
    for (const auto pipeline : shadow_instance_pipelines_) {
        vkDestroyPipeline(context_.device_, pipeline, nullptr);
    }
    vkDestroyRenderPass(context_.device_, shadow_pass_, nullptr);
    for (std::size_t format = 0; format < render_passes_.size(); ++format) {
        for (const auto& family : pipelines_[format]) {
            for (const auto pipeline : family) {
                vkDestroyPipeline(context_.device_, pipeline, nullptr);
            }
        }
        for (const auto pipeline : point_pipelines_[format]) {
            vkDestroyPipeline(context_.device_, pipeline, nullptr);
        }
        for (const auto pipeline : line_pipelines_[format]) {
            vkDestroyPipeline(context_.device_, pipeline, nullptr);
        }
        for (const auto pipeline : depth_mirror_pipelines_[format]) {
            vkDestroyPipeline(context_.device_, pipeline, nullptr);
        }
        for (const auto pipeline : wide_line_pipelines_[format]) {
            vkDestroyPipeline(context_.device_, pipeline, nullptr);
        }
        for (const auto pipeline : volume_pipelines_[format]) {
            vkDestroyPipeline(context_.device_, pipeline, nullptr);
        }
        for (const auto pipeline : gaussian_pipelines_[format]) {
            vkDestroyPipeline(context_.device_, pipeline, nullptr);
        }
        vkDestroyRenderPass(context_.device_, render_passes_[format], nullptr);
        vkDestroyRenderPass(context_.device_, depth_passes_[format], nullptr);
        for (const auto resume : resume_passes_[format]) {
            vkDestroyRenderPass(context_.device_, resume, nullptr);
        }
    }
    vkDestroyPipelineLayout(context_.device_, layout_, nullptr);
    vkDestroyPipelineLayout(context_.device_, deformed_layout_, nullptr);
    vkDestroyPipelineLayout(context_.device_, textured_layout_, nullptr);
    vkDestroyPipelineLayout(context_.device_, depth_mirror_layout_, nullptr);
    vkDestroyPipelineLayout(context_.device_, point_layout_, nullptr);
    vkDestroyPipelineLayout(context_.device_, deformed_point_layout_, nullptr);
    vkDestroyPipelineLayout(context_.device_, lit_layout_, nullptr);
    vkDestroyDescriptorSetLayout(context_.device_, deformation_bindings_, nullptr);
    vkDestroyDescriptorSetLayout(context_.device_, texture_bindings_, nullptr);
    vkDestroyDescriptorSetLayout(context_.device_, depth_mirror_bindings_, nullptr);
    vkDestroyDescriptorSetLayout(context_.device_, lit_texture_bindings_, nullptr);
    vkDestroyDescriptorSetLayout(context_.device_, lit_uniform_bindings_, nullptr);
    vkDestroyDescriptorSetLayout(context_.device_, scene_inputs_bindings_, nullptr);
    vkDestroySampler(context_.device_, backdrop_sampler_, nullptr);
    vkDestroySampler(context_.device_, shadow_sampler_, nullptr);
}

/**
 * @brief Borrow a cached vertex/index allocation or upload a newly visible geometry.
 * @param geometry Geometry containing the vertices and attribute streams needed by the operation.
 * @param endpointsOnly Whether the stroke uses only a compact endpoint stream.
 * @return Reference to the cache entry that owns the vertex and index allocation.
 */
const std::shared_ptr<VulkanBuffer>& VulkanScenePipeline::GeometryBuffer(
    const std::shared_ptr<const Geometry>& geometry,
    bool                                   endpointsOnly) {
    auto& cache = endpointsOnly ? line_endpoints_ : geometry_;
    if (const auto existing = cache.find(geometry); existing != cache.end()) {
        return existing->second;
    }
    if (endpointsOnly) {
        const auto lines    = geometry->WideLineSegments();
        auto       uploaded = std::make_shared<VulkanBuffer>(
            context_, lines.size() * sizeof(WideLineEndpoints), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        WriteWideLineEndpoints(lines, std::as_writable_bytes(uploaded->Bytes()));
        return cache.emplace(geometry, std::move(uploaded)).first->second;
    }
    const auto vertices     = VertexBytes(*geometry);
    const auto secondaryUvs = geometry->PointUvs().empty() ? std::as_bytes(geometry->SecondaryUvs())
                                                           : std::as_bytes(geometry->PointUvs());
    const auto colors       = geometry->Colors();
    const auto uvOffset     = vertices.size_bytes() + MeshIndexBytes(*geometry);
    const auto colorOffset  = uvOffset + secondaryUvs.size_bytes();
    auto       uploaded     = std::make_shared<VulkanBuffer>(
        context_,
        colorOffset + colors.size_bytes(),
        VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    auto bytes = uploaded->Bytes();
    std::memcpy(bytes.data(), vertices.data(), vertices.size_bytes());
    WriteMeshIndices(*geometry, bytes.data() + vertices.size_bytes());
    if (!secondaryUvs.empty()) {
        std::memcpy(bytes.data() + uvOffset, secondaryUvs.data(), secondaryUvs.size_bytes());
    }
    if (!colors.empty()) {
        std::memcpy(bytes.data() + colorOffset, colors.data(), colors.size_bytes());
    }
    return cache.emplace(geometry, std::move(uploaded)).first->second;
}

/**
 * @brief Upload triangle-edge indices separately from the cached vertex attributes.
 * @param geometry Shared source of validated triangle connectivity.
 * @return Device buffer whose ownership can be passed to a fenced frame slot.
 */
const std::shared_ptr<VulkanBuffer>& VulkanScenePipeline::WireframeBuffer(
    const std::shared_ptr<const Geometry>& geometry) {
    if (const auto cached = wireframes_.find(geometry); cached != wireframes_.end()) {
        return cached->second;
    }
    const auto indices = MakeWireframeIndices(*geometry);
    const auto bytes   = std::as_bytes(std::span{indices});
    auto       buffer =
        std::make_shared<VulkanBuffer>(context_, bytes.size(), VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    std::memcpy(buffer->Bytes().data(), bytes.data(), bytes.size());
    return wireframes_.emplace(geometry, std::move(buffer)).first->second;
}

/**
 * @brief Upload an alternate index stream without duplicating vertex or Morph attributes.
 * @param geometry Immutable mesh used by a complete opaque instance batch.
 * @return Buffer owner retained by submitted slots, empty when the original indices are used.
 */
const std::shared_ptr<VulkanBuffer>& VulkanScenePipeline::ShadowIndexBuffer(
    const std::shared_ptr<const Geometry>& geometry) {
    const auto [entry, inserted] = shadow_indices_.try_emplace(geometry);
    if (!inserted) {
        return entry->second;
    }
    const auto indices = MakeShadowIndices(*geometry);
    if (!indices.empty()) {
        const auto bytes = std::as_bytes(std::span{indices});
        try {
            entry->second = std::make_shared<VulkanBuffer>(
                context_, bytes.size(), VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
            std::memcpy(entry->second->Bytes().data(), bytes.data(), bytes.size());
        } catch (const std::runtime_error&) {
            // This optional allocation may fail on a device already at its memory budget.
        }
    }
    return entry->second;
}

/**
 * @brief Upload only element streams that will be bound by the atlas pass.
 * @param frame Scene draws and completed shadow plans.
 * @param slot Fenced storage retaining Vulkan buffers for every prepared batch.
 */
void VulkanScenePipeline::PrepareShadowIndices(const Frame& frame, VulkanFrameSlot& slot) {
    for (const auto& plan : frame.shadow_plans_) {
        auto previous = std::numeric_limits<std::size_t>::max();
        for (const auto& batch : slot.deformation_->ShadowBatches(*plan)) {
            const auto index = plan->casters_[batch.first_caster_];
            // Every face of a prepared depth batch binds the same element allocation.
            if (index == previous) {
                continue;
            }
            previous         = index;
            const auto& draw = frame.draws_[index];
            if (CanUseShadowIndices(draw)) {
                if (const auto& elements = ShadowIndexBuffer(draw.geometry_); elements) {
                    if (slot.shadow_indices_.empty()) {
                        slot.shadow_indices_.resize(frame.draws_.size());
                    }
                    if (!slot.shadow_indices_[index]) {
                        slot.shadow_indices_[index] =
                            slot.geometry_owners_.emplace_back(elements).get();
                    }
                }
            }
        }
    }
}

/**
 * @brief Borrow immutable morph and skin attributes from the geometry cache.
 * @param geometry Geometry containing the vertices and attribute streams needed by the operation.
 * @param texels Number of packed attribute elements expected by the GPU buffer.
 * @return Reference to the cache entry owning the uploaded deformation attributes.
 */
const std::shared_ptr<VulkanBuffer>& VulkanScenePipeline::DeformationBuffer(
    const std::shared_ptr<const Geometry>& geometry,
    std::size_t                            texels) {
    if (const auto existing = deformation_.find(geometry); existing != deformation_.end()) {
        return existing->second;
    }
    const auto skin = geometry->SkinVertices();
    static_assert(sizeof(SkinVertex) == 2 * sizeof(glm::uvec4));
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(context_.physical_, &properties);
    const auto range = properties.limits.maxStorageBufferRange;
    if (skin.size_bytes() > range || texels > (range - skin.size_bytes()) / sizeof(glm::vec4)) {
        throw std::length_error("Vulkan geometry deformation exceeds the storage buffer range");
    }
    const auto morphBytes = texels * sizeof(glm::vec4);
    const auto size       = morphBytes + skin.size_bytes();
    auto       buffer =
        std::make_shared<VulkanBuffer>(context_, size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    if (texels) {
        auto* deltas = reinterpret_cast<glm::vec4*>(buffer->Bytes().data());
        std::uninitialized_default_construct_n(deltas, texels);
        PackMorphDeltas(*geometry, {deltas, texels});
    }
    if (!skin.empty()) {
        std::memcpy(buffer->Bytes().data() + morphBytes, skin.data(), skin.size_bytes());
    }
    return deformation_.emplace(geometry, std::move(buffer)).first->second;
}

/**
 * @brief Upload before acquisition and retain geometry until the slot can be reused.
 * @param frame Frame data for the current submission.
 * @param slot Fenced frame slot that retains vertex, index and deformation resources.
 */
void VulkanScenePipeline::Prepare(const Frame& frame, VulkanFrameSlot& slot) {
    auto& deformation = slot.deformation_;
    // The slot's fence protects its previous submission. Drop borrowed entries before owners.
    slot.volume_indices_.clear();
    if (volumes_) {
        volumes_->Collect();
    }
    slot.geometry_.clear();
    slot.wireframes_.clear();
    slot.shadow_indices_.clear();
    slot.line_endpoints_.clear();
    slot.geometry_owners_.clear();
    slot.loop_offsets_.clear();
    std::erase_if(geometry_, [](const auto& entry) { return entry.first.expired(); });
    std::erase_if(line_endpoints_, [](const auto& entry) { return entry.first.expired(); });
    std::erase_if(wireframes_, [](const auto& entry) { return entry.first.expired(); });
    std::erase_if(shadow_indices_, [](const auto& entry) { return entry.first.expired(); });
    std::erase_if(deformation_, [](const auto& entry) { return entry.first.expired(); });
    slot.geometry_.reserve(frame.draws_.size());
    const auto Retain = [&](const std::shared_ptr<VulkanBuffer>& buffer) {
        return slot.geometry_owners_.emplace_back(buffer).get();
    };
    std::vector<std::array<std::uint32_t, 2>> closures;
    const bool hasGuides = std::ranges::any_of(frame.passes_, [](const auto& operation) {
        const auto* pass = std::get_if<DrawPass>(&operation);
        return pass && pass->screen_lighting_;
    });
    // Keep native variants of the current geometry while consecutive draws share their source.
    const Geometry*     previousGeometry = nullptr;
    const VulkanBuffer* full             = nullptr;
    const VulkanBuffer* endpoints        = nullptr;
    const VulkanBuffer* edges            = nullptr;
    for (std::size_t index = 0; index < frame.draws_.size();) {
        const auto& draw = frame.draws_[index];
        if (!draw.geometry_->PointVertices().empty() && draw.PointSettings().volume_) {
            if (!volumes_) {
                volumes_ = std::make_unique<VulkanVolumeCache>(
                    context_, texture_bindings_, lit_uniform_bindings_);
            }
            if (!slot.volumes_) {
                slot.volumes_ = std::make_unique<VulkanVolumeFrame>();
            }
            slot.volume_indices_.push_back(index);
        }
        if (draw.geometry_.get() != previousGeometry) {
            previousGeometry = draw.geometry_.get();
            full             = nullptr;
            endpoints        = nullptr;
            edges            = nullptr;
        }
        const bool quad =
            !draw.geometry_->WideLineSegments().empty() && WideLineUsesIndependentQuad(draw);
        const bool endpointsOnly = quad && !hasGuides;
        auto&      primary       = endpointsOnly ? endpoints : full;
        if (!primary) {
            primary = Retain(GeometryBuffer(draw.geometry_, endpointsOnly));
        }
        const auto edge      = draw.LoopClosure();
        const bool wireframe = draw.Wireframe();
        if (draw.rigid_instance_run_ > 1 && !edge && !wireframe && !(quad && hasGuides)) {
            // The certified run shares its geometry and raster settings. Fill its lookup range
            // in one operation when there are no per-packet auxiliary index or vertex bindings.
            const auto count = RigidInstanceAdvance(draw, frame.draws_.size() - index);
            slot.geometry_.insert(slot.geometry_.end(), count, primary);
            index += count;
            continue;
        }

        // Each packet still has direct lookup, while repeated native buffers need no refcount work.
        slot.geometry_.push_back(primary);
        if (edge) {
            if (slot.loop_offsets_.empty()) {
                slot.loop_offsets_.resize(frame.draws_.size());
            }
            closures.push_back(*edge);
            slot.loop_offsets_[index] = closures.size();
        }
        if (quad && hasGuides) {
            // A guide draw can use the full stroke while a normal draw of it uses the compact quad.
            if (slot.line_endpoints_.empty()) {
                slot.line_endpoints_.resize(frame.draws_.size());
            }
            if (!endpoints) {
                endpoints = Retain(GeometryBuffer(draw.geometry_, true));
            }
            slot.line_endpoints_[index] = endpoints;
        }
        if (wireframe) {
            // Do not create per-draw edge entries in a frame containing only ordinary topology.
            if (slot.wireframes_.empty()) {
                slot.wireframes_.resize(frame.draws_.size());
            }
            if (!edges) {
                edges = Retain(WireframeBuffer(draw.geometry_));
            }
            slot.wireframes_[index] = edges;
        }
        ++index;
    }
    if (!closures.empty()) {
        const auto bytes  = std::as_bytes(std::span{closures});
        auto&      buffer = slot.loop_closures_;
        if (!buffer || buffer->Size() < bytes.size_bytes()) {
            buffer = std::make_unique<VulkanBuffer>(
                context_, std::bit_ceil(bytes.size_bytes()), VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
        }
        std::memcpy(buffer->Bytes().data(), bytes.data(), bytes.size_bytes());
    }
    if (!deformation &&
        (!frame.shadow_plans_.empty() || std::ranges::any_of(frame.draws_, [](const auto& draw) {
            return !draw.Palette().empty() || !draw.Morph().empty() || CanBatchRasterInstance(draw);
        }))) {
        deformation = std::make_unique<VulkanDeformationFrame>(context_);
    }
    if (deformation) {
        deformation->Prepare(frame, deformation_bindings_, frame.mesh_instance_stats_);
        PrepareShadowIndices(frame, slot);
        // Keep stable geometry deltas separate from frame-specific pose and morph weight records.
        for (std::size_t i = 0; i < frame.draws_.size(); ++i) {
            const auto& draw = frame.draws_[i];
            if (deformation->NeedsPoseUpload(i)) {
                const auto texels = MorphTexelCount(*draw.geometry_);
                deformation->Set(
                    i,
                    draw,
                    DeformationBuffer(draw.geometry_, texels),
                    static_cast<std::uint32_t>(texels));
            }
        }
        deformation->CommitBindings();
    }
}

/**
 * @brief Record one depth-tested scene pass, retaining buffers until its slot is recycled.
 * @param frame Camera transforms and geometry packets compiled by the compositor.
 * @param pass Draw range and target-space scissor.
 * @param slot Attachments, command buffer and fenced per-draw resources.
 * @param phase Section of the pass to encode.
 * @param sceneInputs Depth and opaque color bindings required by the active variants.
 */
void VulkanScenePipeline::Draw(
    const Frame&           frame,
    const DrawPass&        pass,
    const VulkanFrameSlot& slot,
    Phase                  phase,
    VkDescriptorSet        sceneInputs) {
    const auto& target      = *slot.targets_[pass.target_];
    const auto  commands    = slot.commands_;
    const auto* deformation = slot.deformation_.get();
    const auto* textures    = slot.textures_.get();
    const bool  sampleDepth = frame.targets_[pass.target_].sample_depth_;
    const auto  boundary    = pass.OpaqueEnd();
    const bool  resume  = phase == Phase::TRANSMISSION || phase == Phase::TRANSMISSION_SINGLE_PIXEL;
    const auto  first   = resume ? boundary : pass.first_;
    const auto  end     = phase == Phase::OPAQUE_DRAW ? boundary : pass.first_ + pass.count_;
    const auto& effects = pass.screen_lighting_;
    const unsigned guideMode  = phase == Phase::OPAQUE_DRAW && effects
                                    ? ((effects->indirect_ || effects->reflections_) ? 3u
                                       : effects->occlusion_                         ? 2u
                                                                                     : 0u)
                                    : 0u;
    const auto     raster     = target.canvas_average_ ? canvas_raster_
                                : target.mirrored_samples_
                                    ? mirrored_raster_ + unsigned(target.hdr_)
                                    : RasterIndex(target.hdr_, target.samples_, guideMode);
    const auto     renderPass = resume ? resume_passes_[raster][sampleDepth]
                                : !guideMode && (sampleDepth || phase == Phase::OPAQUE_DRAW)
                                    ? depth_passes_[raster]
                                    : render_passes_[raster];
    const auto&    clip       = pass.clip_;
    const auto     size       = target.color_.size_;
    const VkRect2D rect{
        {                           clip.x_,                             clip.y_},
        {static_cast<uint32_t>(clip.width_), static_cast<uint32_t>(clip.height_)}
    };
    const auto         color = pass.clear_color_;
    const VkClearValue clear[]{
        {.color = {{color.r_ * color.a_, color.g_ * color.a_, color.b_ * color.a_, color.a_}}},
        {.depthStencil = {frame.targets_[pass.target_].reversed_depth_ ? 0.0f : 1.0f, 0}},
        {.color = {{0, 0, 0, 0}}},
        {.color = {.uint32 = {0, 0, 0, 0}}},
    };
    // The depth attachment is index 1. When drawing glass after an opaque capture, its
    // loaded depth samples must be associated with the same grid as the preceding pass.
    static constexpr VkAttachmentSampleLocationsEXT kPreviousDepthSamples{
        1, kVulkanMirroredSampleInfo};
    static constexpr VkSubpassSampleLocationsEXT  kSubpassSamples{0, kVulkanMirroredSampleInfo};
    const VkRenderPassSampleLocationsBeginInfoEXT kPassSamples{
        .sType = VK_STRUCTURE_TYPE_RENDER_PASS_SAMPLE_LOCATIONS_BEGIN_INFO_EXT,
        .attachmentInitialSampleLocationsCount = resume ? 1u : 0u,
        .pAttachmentInitialSampleLocations     = resume ? &kPreviousDepthSamples : nullptr,
        .postSubpassSampleLocationsCount       = 1,
        .pPostSubpassSampleLocations           = &kSubpassSamples,
    };
    const VkRenderPassBeginInfo begin{
        .sType      = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
        .pNext      = target.mirrored_samples_ ? &kPassSamples : nullptr,
        .renderPass = renderPass,
        .framebuffer =
            guideMode ? target.ambient_framebuffers_[guideMode == 3u] : target.scene_framebuffer_,
        .renderArea      = rect,
        .clearValueCount = resume ? 0u : (guideMode ? 4u : 2u),
        .pClearValues    = resume ? nullptr : clear,
    };
    const VkViewport viewport{
        0,
        static_cast<float>(size.height_),
        static_cast<float>(size.width_),
        -static_cast<float>(size.height_),
        0,
        1};
    vkCmdBeginRenderPass(commands, &begin, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdSetViewport(commands, 0, 1, &viewport);
    // Retain the real load/store operations and geometry. Only the fragment footprint
    // changes on this diagnostic frame. One live pixel also prevents an empty pass.
    const VkRect2D singlePixel{
        {rect.offset.x + clip.width_ / 3, rect.offset.y + clip.height_ / 3},
        {                              1,                                1}
    };
    const bool restricted =
        phase == Phase::ALL_SINGLE_PIXEL || phase == Phase::TRANSMISSION_SINGLE_PIXEL;
    vkCmdSetScissor(commands, 0, 1, restricted ? &singlePixel : &rect);
    VkPipeline       current{};
    VkPipelineLayout currentLayout{};
    VkDescriptorSet  boundTexture{};
    bool             boundSceneInputs{};
    // Mesh bindings are local to this render pass, including across pipeline changes.
    VulkanMeshBinding                   meshBinding;
    RasterDepthBias                     boundBias;
    std::optional<std::array<float, 4>> boundBlend;
    // Keep pipeline binds local to the command stream, including consecutive face commands.
    const auto bindPipeline = [&](VkPipeline                                 pipeline,
                                  const RasterDepthBias&                     bias  = {},
                                  const std::optional<std::array<float, 4>>& blend = std::nullopt) {
        if (current != pipeline) {
            vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
            current = pipeline;
        }

        // Binding a static pipeline invalidates previously submitted dynamic bias factors.
        if (boundBias != bias) {
            if (bias.Enabled()) {
                vkCmdSetDepthBias(commands, bias.units_, 0, bias.factor_);
            }
            boundBias = bias;
        }

        // A preset pipeline uses static constants and invalidates any previous custom setting.
        if (boundBlend != blend) {
            if (blend) {
                vkCmdSetBlendConstants(commands, blend->data());
            }
            boundBlend = blend;
        }
    };
    unsigned   boundClipping = 0;
    const auto bindView      = [&](VkPipelineLayout layout, unsigned clipping) {
        slot.lighting_->BindView(commands, layout, pass.lighting_, clipping);
        boundClipping = clipping;
    };
    // Use the compositor's packet order. Bind a different pipeline or material set only when the
    // next draw requires it.
    auto instanceRuns =
        deformation ? deformation->InstanceRuns(first) : std::span<const VulkanRasterInstanceRun>{};
    for (std::size_t index = first; index < end; ++index) {
        const auto& draw            = frame.draws_[index];
        const bool  captureBackface = pass.CapturesBackfacesAt(index);
        if (captureBackface && !draw.CapturesTransmissionBackface()) {
            continue;
        }
        const auto* buffer     = slot.geometry_[index];
        const auto* animated   = deformation ? deformation->At(index) : nullptr;
        const auto  texture    = draw.reflection_ ? slot.planar_->At(*draw.reflection_)
                                 : textures       ? textures->At(index)
                                                  : VK_NULL_HANDLE;
        const bool  splitFaces = !captureBackface && draw.SplitsTransparentFaces();
        const auto  side       = captureBackface ? MaterialSide::BACK : draw.RasterSide();
        const bool  backFaces  = side == MaterialSide::BACK;
        const auto  bias       = draw.DepthBias();
        const bool  biased     = bias.Enabled();
        const bool  alphaCoverage =
            target.samples_ != VK_SAMPLE_COUNT_1_BIT && draw.AlphaToCoverage();
        const auto blendConstant = VulkanBlendConstant(
            draw.Material().RasterCustomBlend(), context_.SupportsConstantAlphaColorBlend());
        if (draw.reflection_depth_) {
            const auto facing  = MeshFacing(draw, splitFaces ? MaterialSide::FRONT : side);
            auto&      mirrors = depth_mirror_pipelines_[raster];
            bindPipeline(
                AttachmentPipeline(
                    mirrors[DepthMirrorVariant(draw, facing, splitFaces || backFaces)],
                    draw,
                    biased),
                bias,
                blendConstant);
            if (currentLayout != depth_mirror_layout_ || texture != boundTexture) {
                vkCmdBindDescriptorSets(
                    commands,
                    VK_PIPELINE_BIND_POINT_GRAPHICS,
                    depth_mirror_layout_,
                    0,
                    1,
                    &texture,
                    0,
                    nullptr);
                boundTexture = texture;
            }
            if (currentLayout != depth_mirror_layout_ || boundClipping != draw.raster_material_) {
                bindView(depth_mirror_layout_, draw.raster_material_);
                boundSceneInputs = false;
            }
            currentLayout       = depth_mirror_layout_;
            const auto&    fade = frame.planar_depth_[*draw.reflection_depth_];
            VulkanMeshPush push{pass.Projection(draw), draw.UnlitTint()};
            // Match the dedicated shader's 128-byte push block without enlarging the core layout.
            push.tint_.a_ *= fade.opacity_;
            push.deformation_ = std::bit_cast<decltype(push.deformation_)>(fade.height_);
            push.base_uv_     = {
                fade.divisor_,
                {fade.range_, fade.inverse_far_, pass.clip_shift_.x, pass.clip_shift_.y}
            };
            vkCmdPushConstants(commands, depth_mirror_layout_, meshStages, 0, sizeof(push), &push);
            BindMesh(commands, meshBinding, draw, *buffer);
            DrawMesh(slot, index, draw);
            if (splitFaces) {
                bindPipeline(
                    AttachmentPipeline(
                        mirrors[DepthMirrorVariant(draw, facing, false)], draw, biased),
                    bias,
                    blendConstant);
                DrawMesh(slot, index, draw);
            }
            continue;
        }
        if (const auto& packet = draw.PointSettings().volume_) {
            bindPipeline(volume_pipelines_[raster][packet->settings_.x]);
            if (currentLayout != volumes_->layout_ || boundClipping != draw.raster_material_) {
                bindView(volumes_->layout_, draw.raster_material_);
                currentLayout    = volumes_->layout_;
                boundTexture     = VK_NULL_HANDLE;
                boundSceneInputs = false;
            }
            volumes_->Draw(commands, *slot.volumes_, packet, pass.Projection(draw), size);
            meshBinding = {};
            continue;
        }
        const auto gaussians = draw.geometry_->GaussianInstances();
        if (!gaussians.empty()) {
            const auto key = 2 * unsigned(draw.Material().RasterBlendMode()) +
                             unsigned(draw.Material().depth_test_);
            bindPipeline(
                AttachmentPipeline(gaussian_pipelines_[raster][key], draw), {}, blendConstant);
            if (currentLayout != layout_ || boundClipping != draw.raster_material_) {
                bindView(layout_, draw.raster_material_);
                currentLayout    = layout_;
                boundTexture     = VK_NULL_HANDLE;
                boundSceneInputs = false;
            }
            const glm::vec4 controls{pass.clip_shift_, draw.Material().Opacity(), 0};
            vkCmdPushConstants(commands, layout_, meshStages, 0, sizeof(controls), &controls);
            constexpr VkDeviceSize offset = 0;
            vkCmdBindVertexBuffers(commands, 0, 1, &buffer->buffer_, &offset);
            // The instance stream has replaced mesh vertex binding zero.
            meshBinding = {};
            vkCmdDraw(commands, 4, static_cast<std::uint32_t>(gaussians.size()), 0, 0);
            continue;
        }
        const auto segments = draw.geometry_->WideLineSegments();
        if (!segments.empty()) {
            const bool quad     = guideMode == 0 && WideLineUsesIndependentQuad(draw);
            const auto pipeline = AttachmentPipeline(
                wide_line_pipelines_[raster][WideLineVariant(draw, quad)],
                draw,
                biased,
                alphaCoverage);
            bindPipeline(pipeline, bias, blendConstant);
            if (currentLayout != layout_ || boundClipping != draw.raster_material_) {
                bindView(layout_, draw.raster_material_);
                currentLayout    = layout_;
                boundTexture     = VK_NULL_HANDLE;
                boundSceneInputs = false;
            }
            const auto controls = MakeWideLineUniforms(
                draw,
                pass,
                size,
                frame.lighting_[pass.lighting_],
                target.samples_ == VK_SAMPLE_COUNT_1_BIT);
            vkCmdPushConstants(commands, layout_, meshStages, 0, sizeof(controls), &controls);
            constexpr VkDeviceSize offset = 0;
            const auto*            endpointBuffer =
                quad && !slot.line_endpoints_.empty() ? slot.line_endpoints_[index] : buffer;
            vkCmdBindVertexBuffers(commands, 0, 1, &endpointBuffer->buffer_, &offset);
            // Stroke instances share binding zero with ordinary mesh vertices.
            meshBinding         = {};
            const auto vertices = WideLineVertexCount(controls);
            draw.ForEachVisibleInstanceRange([&](std::uint32_t first, std::uint32_t count) {
                vkCmdDraw(commands, vertices, count, 0, first);
            });
            continue;
        }
        const auto points = draw.geometry_->PointVertices();
        if (!points.empty()) {
            const auto& lighting         = frame.lighting_[pass.lighting_];
            const float hardwareDiameter = NativePointDiameter(
                draw,
                pass,
                size,
                target.samples_ != VK_SAMPLE_COUNT_1_BIT,
                lighting.eye_direction_.w > 0,
                context_.PointLimits());
            const bool native   = hardwareDiameter > 0;
            const auto pipeline = AttachmentPipeline(
                point_pipelines_[raster][PointVariant(draw, native)], draw, false, alphaCoverage);
            const auto layout =
                animated ? deformed_point_layout_ : (texture ? point_layout_ : layout_);
            bindPipeline(pipeline, {}, blendConstant);
            if (texture) {
                const std::array maps{texture, textures->PointAlphaAt(index)};
                vkCmdBindDescriptorSets(
                    commands,
                    VK_PIPELINE_BIND_POINT_GRAPHICS,
                    layout,
                    0,
                    2,
                    maps.data(),
                    0,
                    nullptr);
            }
            if (animated) {
                vkCmdBindDescriptorSets(
                    commands,
                    VK_PIPELINE_BIND_POINT_GRAPHICS,
                    layout,
                    3,
                    1,
                    &animated->descriptor_,
                    0,
                    nullptr);
            }
            bindView(layout, draw.raster_material_);
            const auto controls = MakePointUniforms(draw, pass, size, lighting, hardwareDiameter);
            vkCmdPushConstants(commands, layout, meshStages, 0, sizeof(controls), &controls);
            // A mapped point binds its appended UV stream from the same immutable allocation.
            const std::array                  buffers{buffer->buffer_, buffer->buffer_};
            const VkDeviceSize                uvOffset = points.size_bytes();
            const std::array<VkDeviceSize, 2> offsets{0, uvOffset};
            vkCmdBindVertexBuffers(
                commands,
                0,
                1 + unsigned(HasPointMapCoordinates(draw)),
                buffers.data(),
                offsets.data());
            // Point position and UV streams occupy the mesh input slots.
            meshBinding = {};
            draw.ForEachVisibleInstanceRange([&](std::uint32_t first, std::uint32_t count) {
                if (native) {
                    vkCmdDraw(commands, count, 1, first, 0);
                } else {
                    vkCmdDraw(commands, 4, count, 0, first);
                }
            });
            // Texture sets 0 and 1 serve a different role for the next mesh pipeline.
            currentLayout = VK_NULL_HANDLE;
            continue;
        }
        const bool lit   = draw.Material().UsesSurfaceShader();
        const bool glass = draw.Material().Transmissive();
        const bool shadowed =
            pass.shadows_ && draw.Material().ReceivesShadows() && draw.receive_shadow_;
        const auto  blendMode       = draw.Material().RasterBlendMode();
        const bool  blended         = blendMode != MaterialBlendMode::NONE;
        const auto* run             = FindRasterInstanceRun(instanceRuns, index);
        const auto  instanceCount   = run ? std::min(run->end_, end) - index : 1;
        const bool  instanced       = instanceCount > 1;
        const bool  deformed        = !instanced && animated != nullptr;
        const bool  normalOutput    = draw.UsesUntexturedNormalOutput(guideMode != 0, deformed);
        const auto  materialVariant = MaterialVariant(draw);
        const auto* wireframe       = slot.wireframes_.empty() ? nullptr : slot.wireframes_[index];
        const auto  variant         = Variant(
                                 deformed,
                                 texture != VK_NULL_HANDLE,
                                 lit,
                                 blended,
                                 glass,
                                 shadowed,
                                 MeshFacing(draw, splitFaces ? MaterialSide::FRONT : side),
                                 !draw.geometry_->Colors().empty(),
                                 instanced,
                                 wireframe,
                                 normalOutput) +
                             materialVariant;
        const bool depthTest      = draw.Material().depth_test_;
        const bool depthWrite     = draw.DepthWrite();
        const bool line           = draw.geometry_->IsLine();
        const auto selectPipeline = [&](bool rear, bool useLine) {
            if (lit && !line) {
                // PrepareRaster built this exact variant earlier in the same submission.
                const auto key = ForwardKey(raster, variant, draw, rear, biased, alphaCoverage);
                return *forward_pipelines_.Find(key);
            }
            auto& standard = useLine ? line_pipelines_[raster][LineVariant(draw)]
                                     : MeshColorPipeline(
                                           raster, variant, blendMode, depthTest, depthWrite, rear);
            return AttachmentPipeline(standard, draw, biased, alphaCoverage);
        };
        const auto pipeline = selectPipeline(backFaces, line);
        const auto layout =
            lit ? lit_layout_
                : (texture ? textured_layout_
                           : ((animated || instanced) ? deformed_layout_ : layout_));
        bindPipeline(splitFaces ? selectPipeline(true, false) : pipeline, bias, blendConstant);
        const bool layoutChanged = currentLayout != layout;
        if (layoutChanged) {
            currentLayout    = layout;
            boundTexture     = VK_NULL_HANDLE;
            boundSceneInputs = false;
        }
        if (!lit && (layoutChanged || boundClipping != draw.raster_material_)) {
            bindView(layout, draw.raster_material_);
        }
        VulkanMeshPush push{pass.Projection(draw), draw.UnlitTint()};
        if (instanced) {
            const auto [descriptor, hasMorphs] = deformation->InstanceDescriptor(*run);
            push.tint_                         = {1, 1, 1, push.tint_.a_};
            // The final lane tells every vertex how to read this batch's compact or full stream.
            push.deformation_ = {
                run->Offset(index),
                std::bit_cast<std::uint32_t>(pass.clip_shift_.x),
                std::bit_cast<std::uint32_t>(pass.clip_shift_.y),
                run->ShaderFlags(hasMorphs)};
            vkCmdBindDescriptorSets(
                commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &descriptor, 0, nullptr);
        }
        if (!lit) {
            PackBasicCoverage(push, draw, draw.Material().UnlitAlphaThreshold());
            if (draw.reflection_) {
                push.base_uv_[0] = {1.0f / size.width_, 1.0f / size.height_, 0, -2};
                push.base_uv_[1] = {pass.clip_shift_.x * 0.5f, -pass.clip_shift_.y * 0.5f, 0, -1};
            }
        }
        if (animated && !instanced) {
            vkCmdBindDescriptorSets(
                commands,
                VK_PIPELINE_BIND_POINT_GRAPHICS,
                layout,
                0,
                1,
                &animated->descriptor_,
                0,
                nullptr);
            push.deformation_ = animated->offsets_;
        }
        if (!lit && !draw.Material().fog_) {
            // The high bit leaves both deformation counts and instance addresses intact.
            push.deformation_[3] |= 0x80000000u;
        }
        if (texture && texture != boundTexture) {
            vkCmdBindDescriptorSets(
                commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 1, 1, &texture, 0, nullptr);
            boundTexture = texture;
        }
        if (lit) {
            slot.lighting_->Bind(
                commands, layout, index, pass.lighting_, instanced, draw.raster_material_);
        }
        if ((glass || shadowed) && !boundSceneInputs) {
            vkCmdBindDescriptorSets(
                commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 3, 1, &sceneInputs, 0, nullptr);
            boundSceneInputs = true;
        }
        vkCmdPushConstants(commands, layout, meshStages, 0, sizeof(push), &push);
        BindMesh(commands, meshBinding, draw, *buffer, wireframe);
        const auto count = static_cast<std::uint32_t>(instanceCount);
        DrawMesh(slot, index, draw, count, wireframe);
        if (splitFaces) {
            // Identical shader layouts keep descriptors, push constants and vertex bindings valid.
            bindPipeline(pipeline, bias, blendConstant);
            DrawMesh(slot, index, draw, count, wireframe);
        }
        frame.RecordMeshInstances(draw, instanceCount, 1 + unsigned(splitFaces));
        index += instanceCount - 1;
    }
    vkCmdEndRenderPass(commands);
}

/**
 * @brief Rasterize all active shadow faces before either scene draw phase samples the atlas.
 * @param frame Frame data for the current submission.
 * @param pass Recorded pass data, including the view bounds and render settings.
 * @param slot Frame slot that owns the per-submission resources.
 */
void VulkanScenePipeline::DrawShadows(
    const Frame&           frame,
    const DrawPass&        pass,
    const VulkanFrameSlot& slot) const {
    const auto&            plan     = *pass.shadows_;
    const auto             commands = slot.commands_;
    const auto             extent   = plan.Extent();
    constexpr VkClearValue clear{
        .depthStencil = {1, 0}
    };
    const VkRenderPassBeginInfo begin{
        .sType           = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
        .renderPass      = shadow_pass_,
        .framebuffer     = slot.shadows_->Framebuffer(),
        .renderArea      = {{0, 0}, {std::uint32_t(extent.width_), std::uint32_t(extent.height_)}},
        .clearValueCount = 1,
        .pClearValues    = &clear
    };
    std::array<VkViewport, ShadowUniforms::capacity_> viewports;
    std::array<VkRect2D, ShadowUniforms::capacity_>   scissors;
    // Flip each tile independently so atlas rows match shader lookup coordinates.
    for (unsigned face = 0; face < plan.faces_; ++face) {
        const auto tile = plan.Tile(face);
        scissors[face]  = {
            {                   tile.x_,                     tile.y_},
            {std::uint32_t(tile.width_), std::uint32_t(tile.height_)}
        };
        viewports[face] = {
            float(tile.x_),
            float(tile.y_ + tile.height_),
            float(tile.width_),
            -float(tile.height_),
            0,
            1};
    }
    // Keep dynamic raster state when consecutive casters use the same atlas tile.
    auto       boundTile = plan.faces_;
    const auto setTile   = [&](unsigned face) {
        if (boundTile != face) {
            vkCmdSetViewport(commands, 0, 1, &viewports[face]);
            vkCmdSetScissor(commands, 0, 1, &scissors[face]);
            boundTile = face;
        }
    };
    vkCmdBeginRenderPass(commands, &begin, VK_SUBPASS_CONTENTS_INLINE);
    VkPipeline        current{};
    VulkanMeshBinding meshBinding;
    // Descriptor bindings persist across casters until the graphics layout changes.
    VkPipelineLayout currentLayout{};
    VkDescriptorSet  boundPose{};
    VkDescriptorSet  boundMaterial{};
    // Reuse each caster's geometry and descriptors for every face, including point-light cubes.
    const auto  batches    = slot.deformation_ ? slot.deformation_->ShadowBatches(plan)
                                               : std::span<const VulkanShadowInstanceBatch>{};
    std::size_t batchIndex = 0;
    for (std::size_t casterIndex = 0; casterIndex < plan.casters_.size(); ++casterIndex) {
        const auto       index    = plan.casters_[casterIndex];
        const bool       clipped  = plan.Clipping(casterIndex) != 0;
        const auto&      draw     = frame.draws_[index];
        const auto*      animated = slot.deformation_ ? slot.deformation_->At(index) : nullptr;
        const ShadowDraw caster{draw};
        if (batchIndex < batches.size() && batches[batchIndex].first_caster_ == casterIndex) {
            const auto pipeline = shadow_instance_pipelines_[ShadowInstanceVariant(caster)];
            if (pipeline != current) {
                vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
                current = pipeline;
            }
            if (currentLayout != deformed_layout_) {
                currentLayout = deformed_layout_;
                boundPose     = {};
                boundMaterial = {};
            }
            const auto* indices =
                slot.shadow_indices_.empty() ? nullptr : slot.shadow_indices_[index];
            BindMesh(commands, meshBinding, draw, *slot.geometry_[index], indices);
            const auto end = batches[batchIndex].end_caster_;
            do {
                const auto& batch = batches[batchIndex++];
                setTile(batch.face_);
                const auto set = slot.deformation_->ShadowDescriptor(batch);
                if (boundPose != set) {
                    vkCmdBindDescriptorSets(
                        commands,
                        VK_PIPELINE_BIND_POINT_GRAPHICS,
                        deformed_layout_,
                        0,
                        1,
                        &set,
                        0,
                        nullptr);
                    boundPose = set;
                }
                vkCmdPushConstants(
                    commands,
                    deformed_layout_,
                    meshStages,
                    0,
                    sizeof(batch.offsets_),
                    batch.offsets_.data());
                DrawMesh(slot, index, draw, batch.count_, indices);
            } while (batchIndex < batches.size() &&
                     batches[batchIndex].first_caster_ == casterIndex);
            casterIndex = end - 1;
            continue;
        }
        const bool lit          = caster.NeedsSurfaceShader(draw);
        const bool texturedMask = !lit && caster.alpha_mask_ && draw.Material().map_;
        const bool vertexColors = caster.alpha_mask_ && !draw.geometry_->Colors().empty();
        const auto pipeline     = shadow_pipelines_[ShadowVariant(
            caster, lit, animated, texturedMask, vertexColors, clipped, draw.Topology())];
        const auto layout =
            lit ? lit_layout_
                : (texturedMask ? textured_layout_ : (animated ? deformed_layout_ : layout_));
        if (pipeline != current) {
            vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
            current = pipeline;
        }
        if (layout != currentLayout) {
            // A different silhouette variant can repurpose the same descriptor set numbers.
            currentLayout = layout;
            boundPose     = VK_NULL_HANDLE;
            boundMaterial = VK_NULL_HANDLE;
        }
        VulkanMeshPush push{Matrix{1}, draw.MaterialColor()};
        if (animated) {
            if (boundPose != animated->descriptor_) {
                vkCmdBindDescriptorSets(
                    commands,
                    VK_PIPELINE_BIND_POINT_GRAPHICS,
                    layout,
                    0,
                    1,
                    &animated->descriptor_,
                    0,
                    nullptr);
                boundPose = animated->descriptor_;
            }
            push.deformation_ = animated->offsets_;
        }
        if (lit || texturedMask) {
            const auto material = slot.textures_->At(index);
            if (boundMaterial != material) {
                vkCmdBindDescriptorSets(
                    commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 1, 1, &material, 0, nullptr);
                boundMaterial = material;
            }
        }
        if (caster.alpha_mask_) {
            if (lit) {
                // Lit shadow vertices leave this field unused. Keep the cutoff in the push block
                // so the light's mask can differ from the forward material without reuploading it.
                push.tint_.a_ = caster.coverage_.y;
            } else {
                PackBasicCoverage(push, draw, caster.coverage_.y);
            }
        }
        const auto* wireframe = slot.wireframes_.empty() ? nullptr : slot.wireframes_[index];
        BindMesh(commands, meshBinding, draw, *slot.geometry_[index], wireframe);
        plan.ForEachCasterFace(casterIndex, [&](unsigned face, bool firstFace) {
            setTile(face);
            // Bind the first surviving face. Only clipped casters vary this binding later.
            if (firstFace || clipped) {
                const auto clipping = plan.Clipping(casterIndex, face);
                if (lit) {
                    slot.lighting_->Bind(commands, layout, index, pass.lighting_, false, clipping);
                } else if (caster.alpha_mask_ || clipped) {
                    slot.lighting_->BindView(commands, layout, pass.lighting_, clipping);
                }
            }
            push.transform_ = plan.uniforms_.transforms_[face] * draw.model_;
            vkCmdPushConstants(commands, layout, meshStages, 0, sizeof(push), &push);
            DrawMesh(slot, index, draw, 1, wireframe);
        });
    }
    vkCmdEndRenderPass(commands);
}

/**
 * @brief Record pending transfers before rendering any of the views that share them.
 * @param frame Immutable draw list.
 * @param slot Active frame and command buffer.
 */
void VulkanScenePipeline::UploadVolumes(const Frame& frame, VulkanFrameSlot& slot) {
    for (const auto index : slot.volume_indices_) {
        const auto& packet = frame.draws_[index].PointSettings().volume_;
        if (!packet->transforms_.empty()) {
            volumes_->Upload(slot.commands_, *slot.volumes_, packet);
        }
    }
}

}  // namespace XOS::Nerion::Detail
