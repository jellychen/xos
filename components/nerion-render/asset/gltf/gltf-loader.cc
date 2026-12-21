/**
 * @file gltf-loader.cc
 * @brief Convert decoded glTF resources into scene objects, materials, and clips.
 */

#include "gltf-loader.h"
#include "accessor.h"
#include "instance-data.h"
#include "../../renderable/instanced-mesh.h"
#include "../../renderable/line.h"
#include "../../renderable/points.h"
#include "../../scene/camera/orthographic.h"
#include "../../scene/camera/perspective.h"
#include "../../scene/light/directional.h"
#include "../../scene/light/point.h"
#include "../../scene/light/spot.h"
#include "../../scene/mesh.h"

#include "../meshopt/load-buffers.h"
#include "../model/material-variant-set.h"
#include "common/json/codec.h"

#define CGLTF_IMPLEMENTATION
#include <cgltf.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <map>
#include <numbers>
#include <numeric>
#include <stdexcept>
#include <type_traits>

namespace XOS::Nerion {
namespace {

/**
 * @brief Read a number from an extension property with a default for missing values.
 * @param value Borrowed JSON property, or null if the file omitted it.
 * @param fallback Number defined by the extension schema.
 * @return A finite number representable by the texture and material controls.
 */
double ExtensionNumber(const XOS::Common::Value* value, double fallback) {
    if (!value) {
        return fallback;
    }
    if (const auto* integer = value->GetScalar<std::int64_t>()) {
        return static_cast<double>(*integer);
    }
    if (const auto* decimal = value->GetScalar<double>();
        decimal && std::abs(*decimal) <= std::numeric_limits<float>::max()) {
        return *decimal;
    }
    throw std::runtime_error("Invalid glTF material extension number");
}

/**
 * @brief Read a textureInfo coordinate channel from a recognized material extension.
 * @param info TextureInfo or its KHR_texture_transform JSON object.
 * @return Validated texture coordinate index, defaulting to zero.
 */
int ExtensionTexcoord(const XOS::Common::Value& info) {
    const auto channel = ExtensionNumber(info.Find("texCoord"), 0);
    if (channel < 0 || channel > 3 || std::trunc(channel) != channel) {
        throw std::runtime_error("glTF material extension requires TEXCOORD_0 through TEXCOORD_3");
    }
    return static_cast<int>(channel);
}

/**
 * @brief Convert an extension's textureInfo to the shared glTF texture load input.
 * @param file Parsed asset whose texture indices have been resolved.
 * @param info JSON textureInfo, or null when the map is absent.
 * @return Native view, including a possible KHR_texture_transform override.
 */
cgltf_texture_view ExtensionTextureView(const cgltf_data& file, const XOS::Common::Value* info) {
    cgltf_texture_view binding{};
    if (!info) {
        return binding;
    }
    // Verify numeric bounds before interpreting the JSON value as an array index.
    const auto index = ExtensionNumber(info->Find("index"), -1);
    if (index < 0 || index >= static_cast<double>(file.textures_count) ||
        std::trunc(index) != index) {
        throw std::runtime_error("glTF material extension texture index is outside the file");
    }
    binding.texture        = file.textures + static_cast<std::size_t>(index);
    binding.texcoord       = ExtensionTexcoord(*info);
    const auto* extensions = info->Find("extensions");
    const auto* transform  = extensions ? extensions->Find("KHR_texture_transform") : nullptr;
    if (!transform) {
        return binding;
    }
    if (!transform->GetObject()) {
        throw std::runtime_error("Invalid KHR_texture_transform in glTF material extension");
    }
    // Apply the usual texture transform defaults so a partial override retains the original UVs.
    binding.has_transform      = true;
    binding.transform.scale[0] = 1;
    binding.transform.scale[1] = 1;
    binding.transform.rotation =
        static_cast<float>(ExtensionNumber(transform->Find("rotation"), 0));
    if (transform->Find("texCoord")) {
        binding.transform.has_texcoord = true;
        binding.transform.texcoord     = ExtensionTexcoord(*transform);
    }
    for (const auto name : {"offset", "scale"}) {
        if (const auto* field = transform->Find(name)) {
            const auto* values = field->GetArray();
            if (!values || values->size() != 2) {
                throw std::runtime_error("glTF texture transform requires a pair of numbers");
            }
            auto* destination = std::string_view{name} == "offset" ? binding.transform.offset
                                                                   : binding.transform.scale;
            destination[0]    = static_cast<float>(ExtensionNumber(&(*values)[0], 0));
            destination[1]    = static_cast<float>(ExtensionNumber(&(*values)[1], 0));
        }
    }
    return binding;
}

/**
 * @brief Construct the lens and default optical pose shared by glTF camera instances.
 * @param source Perspective or orthographic glTF camera definition.
 * @return Camera ready to use at the origin or to mount on a scene node.
 * @throws std::invalid_argument For an invalid camera projection.
 */
std::shared_ptr<Camera> LoadCamera(const cgltf_camera& source) {
    // Read the authored projection independently of any node's position and orientation.
    std::shared_ptr<Camera> camera;
    switch (source.type) {
    case cgltf_camera_type_perspective: {
        const auto& lens  = source.data.perspective;
        const float far   = lens.has_zfar ? lens.zfar : std::numeric_limits<float>::infinity();
        const auto aspect = lens.has_aspect_ratio ? std::optional{lens.aspect_ratio} : std::nullopt;
        camera            = std::make_shared<PerspectiveCamera>(
            lens.yfov * (180 / std::numbers::pi_v<float>), aspect, lens.znear, far);
        break;
    }
    case cgltf_camera_type_orthographic: {
        const auto& lens = source.data.orthographic;
        camera           = std::make_shared<OrthographicCamera>(
            -lens.xmag, lens.xmag, lens.ymag, -lens.ymag, lens.znear, lens.zfar);
        break;
    }
    default: throw std::invalid_argument("Unsupported glTF camera projection");
    }
    if (source.name) {
        camera->name_ = source.name;
    }
    camera->position_ = {};
    camera->LookAt(0, 0, -1);
    return camera;
}

/**
 * @brief Bind imported camera definitions to their instances in the chosen scene.
 * @param file Parsed glTF model with camera definitions and node assignments.
 * @param nodes Scene nodes in source order, with parent links already resolved.
 * @param root Root of the selected scene. Other scene hierarchies will be discarded.
 * @return Definition-order cameras, followed by independent additional instances.
 */
std::vector<std::shared_ptr<Camera>> LoadCameras(
    const cgltf_data&                          file,
    const std::vector<std::shared_ptr<Group>>& nodes,
    const Group&                               root) {
    // Keep authored indices stable for applications that select a camera from a file.
    std::vector<std::shared_ptr<Camera>> cameras(file.cameras_count);
    if (cameras.empty()) {
        return cameras;
    }
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const auto* source = file.nodes[i].camera;
        if (!source) {
            continue;
        }
        // Only a mount retained by this asset's selected scene can provide a live pose.
        const auto& node     = nodes[i];
        const auto* ancestor = node->Parent();
        while (ancestor && ancestor != &root) {
            ancestor = ancestor->Parent();
        }
        if (!ancestor) {
            continue;
        }
        auto       instance = LoadCamera(*source);
        const auto index    = cgltf_camera_index(&file, source);
        instance->SetMount(node);
        if (!cameras[index]) {
            cameras[index] = std::move(instance);
        } else {
            // Multiple glTF nodes can reuse a projection while animating independently.
            cameras.push_back(std::move(instance));
        }
    }
    // Definitions outside the selected scene remain available as unmounted optics.
    for (std::size_t index = 0; index < file.cameras_count; ++index) {
        if (!cameras[index]) {
            cameras[index] = LoadCamera(file.cameras[index]);
        }
    }
    return cameras;
}

/**
 * @brief Attach one KHR_lights_punctual instance to its animated glTF node.
 * @param node Owner of the authored translation, rotation, and scale.
 * @param source Light definition, which may be shared by multiple glTF nodes.
 * @throws std::runtime_error If the type or spot cone cannot define a supported light.
 */
void AttachPunctualLight(Group& node, const cgltf_light& source) {
    // glTF supplies linear RGB and the same illuminance and intensity units as the scene lights.
    const Color               color{source.color[0], source.color[1], source.color[2], 1};
    std::shared_ptr<Object3D> light;
    switch (source.type) {
    case cgltf_light_type_directional: {
        // Store the negative Z aim as a point in the animated mount's coordinates.
        auto directional     = std::make_shared<DirectionalLight>(color, source.intensity);
        directional->target_ = {0, 0, -1};
        light                = std::move(directional);
        break;
    }
    case cgltf_light_type_point:
        light = std::make_shared<PointLight>(color, source.intensity, source.range);
        break;
    case cgltf_light_type_spot: {
        // Convert the inner and outer half-angles to a fractional cone falloff.
        const float outer = source.spot_outer_cone_angle;
        const float inner = source.spot_inner_cone_angle;
        // Reject an empty cone before computing its falloff fraction.
        if (!(inner >= 0 && inner < outer && outer <= std::numbers::pi_v<float> / 2)) {
            throw std::runtime_error("Invalid glTF spot light cone angles");
        }
        auto spot       = std::make_shared<SpotLight>(color, source.intensity, source.range);
        spot->target_   = {0, 0, -1};
        spot->angle_    = outer;
        spot->penumbra_ = 1 - inner / outer;
        light           = std::move(spot);
        break;
    }
    default: throw std::runtime_error("Unsupported glTF punctual light type");
    }
    // NXR aims directed lights at a parent-space point. At the node's origin the local -Z
    // target follows the same hierarchy and animation as the emitter.
    light->position_ = {};
    if (source.name) {
        light->name_ = source.name;
    }
    node.Add(std::move(light));
}

/**
 * @brief Report the decoder stage when an asset cannot be loaded.
 * @param result Completed operation result passed to the consumer.
 * @param stage Import stage named in any diagnostic from this operation.
 */
void Checked(cgltf_result result, std::string_view stage) {
    if (result != cgltf_result_success) {
        throw std::runtime_error(
            std::string{stage} + " failed (cgltf " + std::to_string(result) + ")");
    }
}

/**
 * @brief Read exactly one file into a buffer retained through the parse.
 * @param path Local filesystem path for this operation.
 * @return Owning copy of the file bytes.
 */
std::vector<std::uint8_t> ReadFile(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const auto    size = input.tellg();
    if (size <= 0 || static_cast<std::uintmax_t>(size) > std::vector<std::uint8_t>().max_size()) {
        throw std::runtime_error("Unable to open or size a glTF file");
    }
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    input.seekg(0);
    if (!input.read(
            reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
        throw std::runtime_error("Unable to read a complete glTF file");
    }
    return bytes;
}

/**
 * @brief Map glTF wrapping enumerants to reusable texture sampler controls.
 * @param wrap Texture addressing mode used for sampling.
 * @return The portable sampler wrap mode for the glTF setting.
 */
TextureSampling::Wrap WrapMode(cgltf_wrap_mode wrap) {
    if (wrap == cgltf_wrap_mode_clamp_to_edge) {
        return TextureSampling::Wrap::CLAMP;
    }
    if (wrap == cgltf_wrap_mode_mirrored_repeat) {
        return TextureSampling::Wrap::MIRRORED_REPEAT;
    }
    return TextureSampling::Wrap::REPEAT;
}

/**
 * @brief Preserve explicit glTF filters and use the r187 loader's defaults for omitted filters.
 * @param sampler glTF sampler supplying texture filtering and addressing.
 * @return The portable texture sampling parameters.
 */
TextureSampling Sampling(const cgltf_sampler* sampler) {
    using Filter = TextureSampling::Filter;
    using Mipmap = TextureSampling::Mipmap;
    TextureSampling result;
    result.wrap_u_ = sampler ? WrapMode(sampler->wrap_s) : TextureSampling::Wrap::REPEAT;
    result.wrap_v_ = sampler ? WrapMode(sampler->wrap_t) : TextureSampling::Wrap::REPEAT;
    result.mipmap_ = Mipmap::LINEAR;
    if (!sampler) {
        return result;
    }
    if (sampler->mag_filter == cgltf_filter_type_nearest) {
        result.magnification_ = Filter::NEAREST;
    }
    switch (sampler->min_filter) {
    case cgltf_filter_type_nearest:
        result.minification_ = Filter::NEAREST;
        result.mipmap_       = Mipmap::NONE;
        break;
    case cgltf_filter_type_linear: result.mipmap_ = Mipmap::NONE; break;
    case cgltf_filter_type_nearest_mipmap_nearest:
        result.minification_ = Filter::NEAREST;
        result.mipmap_       = Mipmap::NEAREST;
        break;
    case cgltf_filter_type_linear_mipmap_nearest: result.mipmap_ = Mipmap::NEAREST; break;
    case cgltf_filter_type_nearest_mipmap_linear: result.minification_ = Filter::NEAREST; break;
    case cgltf_filter_type_linear_mipmap_linear:
    case cgltf_filter_type_undefined:             break;
    }
    return result;
}

/**
 * @brief Read one image resource into an NXR texture with its declared encoding and sampler.
 * @param image Image resource accessed by the operation.
 * @param directory Directory kind or location to inspect.
 * @param colorSpace Color encoding associated with the source or output.
 * @param sampling Sampling parameters used for the texture.
 * @return An owned texture decoded from the image source.
 */
std::shared_ptr<const Texture> DecodeImage(
    const cgltf_image&           image,
    const std::filesystem::path& directory,
    TextureColorSpace            colorSpace,
    const TextureSampling&       sampling) {
    if (image.buffer_view) {
        const auto* data = cgltf_buffer_view_data(image.buffer_view);
        if (!data) {
            throw std::runtime_error("Missing embedded glTF image bytes");
        }
        return Texture::FromEncoded({data, image.buffer_view->size}, colorSpace, sampling);
    }
    std::string uri = image.uri ? image.uri : "";
    if (uri.starts_with("data:")) {
        const auto comma = uri.find(',');
        if (comma == std::string::npos ||
            !std::string_view{uri}.substr(0, comma).ends_with(";base64")) {
            throw std::runtime_error("Invalid embedded glTF image URI");
        }
        const auto        encoded = std::string_view{uri}.substr(comma + 1);
        const std::size_t size    = (encoded.size() - (encoded.ends_with("==")  ? 2
                                                       : encoded.ends_with('=') ? 1
                                                                                : 0)) *
                                 6 / 8;
        void*               bytes{};
        const cgltf_options options{};
        Checked(
            cgltf_load_buffer_base64(&options, size, encoded.data(), &bytes),
            "glTF image decoding");
        const std::unique_ptr<void, decltype(&std::free)> decoded(bytes, &std::free);
        return Texture::FromEncoded(
            {static_cast<const std::uint8_t*>(decoded.get()), size}, colorSpace, sampling);
    }
    if (uri.empty() || uri.find("://") != std::string::npos) {
        throw std::runtime_error("glTF texture requires a local or embedded image");
    }
    uri.resize(cgltf_decode_uri(uri.data()));
    return Texture::Load(
        directory / std::filesystem::path(std::u8string(uri.begin(), uri.end())),
        colorSpace,
        sampling);
}

/**
 * @brief Look up one attribute and verify it has one entry per vertex.
 * @param type Requested native format or resource type.
 * @param width Width of the affected image or rendering region.
 * @param count Number of elements to process.
 * @return The sampled floating-point values in processing order.
 * @param primitive glTF primitive containing the requested vertex attributes.
 */
std::vector<float> Attribute(
    const cgltf_primitive& primitive,
    cgltf_attribute_type   type,
    std::size_t            width,
    std::size_t            count) {
    const auto* accessor = cgltf_find_accessor(&primitive, type, 0);
    if (!accessor) {
        return {};
    }
    if (accessor->count != count) {
        throw std::runtime_error("glTF vertex attributes disagree on vertex count");
    }
    return Detail::UnpackGltfAccessor(*accessor, width);
}

/**
 * @brief Decode a three-component target attribute, including sparse accessors without a base.
 * @param accessor Asset accessor describing the source data view.
 * @param count Number of elements to process.
 * @return Dense morph displacements decoded from the accessor.
 */
std::vector<Vec3> DecodeMorphDeltas(const cgltf_accessor& accessor, std::size_t count) {
    if (accessor.count != count) {
        throw std::runtime_error("glTF morph accessor does not match the base vertex count");
    }
    const auto        data = Detail::UnpackGltfAccessor(accessor, 3);
    std::vector<Vec3> deltas(count);
    for (std::size_t i = 0; i < count; ++i) {
        deltas[i] = {data[3 * i], data[3 * i + 1], data[3 * i + 2]};
    }
    return deltas;
}

/**
 * @brief Decode the linear COLOR_0 stream, including normalized or sparse accessors.
 * @param primitive Source glTF primitive defining the vertex attributes.
 * @param count Expected vertex count.
 * @return RGBA multipliers in vertex order, with opaque alpha for an RGB source.
 * @throws std::runtime_error If the source format, count or components are invalid.
 */
std::vector<Color> DecodeVertexColors(const cgltf_primitive& primitive, std::size_t count) {
    const auto* accessor = cgltf_find_accessor(&primitive, cgltf_attribute_type_color, 0);
    if (!accessor) {
        return {};
    }
    const bool floating =
        accessor->component_type == cgltf_component_type_r_32f && !accessor->normalized;
    const bool normalized =
        accessor->normalized && (accessor->component_type == cgltf_component_type_r_8u ||
                                 accessor->component_type == cgltf_component_type_r_16u);
    const auto width = cgltf_num_components(accessor->type);
    if ((!floating && !normalized) || (width != 3 && width != 4) || accessor->count != count) {
        throw std::runtime_error("Invalid glTF COLOR_0 accessor");
    }
    const auto values = Detail::UnpackGltfAccessor(*accessor, width);
    if (std::ranges::any_of(values, [](float value) { return !std::isfinite(value); })) {
        throw std::runtime_error("glTF COLOR_0 requires finite components");
    }
    std::vector<Color> colors(count);
    // Preserve linear values. Only the base texture may carry an sRGB transfer function.
    for (std::size_t index = 0; index < count; ++index) {
        const auto component = values.data() + index * width;
        colors[index]        = {
            std::clamp(component[0], 0.0f, 1.0f),
            std::clamp(component[1], 0.0f, 1.0f),
            std::clamp(component[2], 0.0f, 1.0f),
            width == 4 ? std::clamp(component[3], 0.0f, 1.0f) : 1.0f};
    }
    return colors;
}

/**
 * @brief Decode unsigned element indices without passing 32-bit values through floats.
 * @param accessor Validated glTF index accessor, which may have sparse replacements.
 * @return Indices in authored draw order.
 * @throws std::runtime_error If an index stream is invalid or contains a restart value.
 */
std::vector<std::uint32_t> DecodeIndices(const cgltf_accessor& accessor) {
    // cgltf's bulk integer decoder handles dense accessors. Decode the two sparse streams
    // separately so UINT32 values remain exact, including when the base is implicitly zero.
    const auto unpack = [](const cgltf_accessor& input, std::span<std::uint32_t> output) {
        if (cgltf_accessor_unpack_indices(
                &input, output.data(), sizeof(std::uint32_t), output.size()) != output.size()) {
            throw std::runtime_error("Could not unpack glTF primitive indices");
        }
    };
    std::vector<std::uint32_t> indices(accessor.count);
    if (accessor.buffer_view) {
        auto dense      = accessor;
        dense.is_sparse = false;
        unpack(dense, indices);
    }
    if (accessor.is_sparse) {
        const auto& sparse = accessor.sparse;
        // Both sparse streams are tightly packed, independently of the base accessor stride.
        const auto readSparse =
            [&](cgltf_buffer_view* view, std::size_t offset, cgltf_component_type component) {
                const cgltf_accessor stream{
                    .component_type = component,
                    .type           = cgltf_type_scalar,
                    .offset         = offset,
                    .count          = sparse.count,
                    .stride         = cgltf_component_size(component),
                    .buffer_view    = view};
                std::vector<std::uint32_t> values(sparse.count);
                unpack(stream, values);
                return values;
            };
        const auto offsets = readSparse(
            sparse.indices_buffer_view, sparse.indices_byte_offset, sparse.indices_component_type);
        const auto values = readSparse(
            sparse.values_buffer_view, sparse.values_byte_offset, accessor.component_type);
        // glTF requires ascending replacement offsets with no duplicates.
        for (std::size_t i = 0; i < offsets.size(); ++i) {
            if (offsets[i] >= indices.size() || (i > 0 && offsets[i] <= offsets[i - 1])) {
                throw std::runtime_error("Invalid glTF sparse index offsets");
            }
            indices[offsets[i]] = values[i];
        }
    }
    // The maximum of the source component type is reserved even when it would be in range.
    // Check after applying sparse replacements, which define the effective index values.
    const auto unusedBytes = sizeof(std::uint32_t) - cgltf_component_size(accessor.component_type);
    const auto restart     = std::numeric_limits<std::uint32_t>::max() >>
                         (unusedBytes * std::numeric_limits<std::uint8_t>::digits);
    if (std::ranges::find(indices, restart) != indices.end()) {
        throw std::runtime_error("glTF primitive contains a reserved restart index");
    }
    return indices;
}

/**
 * @brief Convert strips and fans into the backend's shared indexed triangle-list format.
 * @param source Uncompressed glTF triangle primitive with optional explicit indices.
 * @param vertexCount Number of elements in each vertex attribute.
 * @return GPU triangle indices, or an empty array for an implicit triangle list.
 * @throws std::runtime_error If the topology or input count is invalid.
 * @throws std::length_error If the converted draw exceeds the GLES signed count range.
 */
std::vector<std::uint32_t> LoadTriangleIndices(
    const cgltf_primitive& source,
    std::size_t            vertexCount) {
    const bool strip = source.type == cgltf_primitive_type_triangle_strip;
    const bool fan   = source.type == cgltf_primitive_type_triangle_fan;
    if (!strip && !fan && source.type != cgltf_primitive_type_triangles) {
        throw std::runtime_error("Unsupported glTF primitive topology");
    }
    const auto count = source.indices ? source.indices->count : vertexCount;
    if (count < 3 || (!strip && !fan && count % 3 != 0)) {
        throw std::runtime_error("glTF triangle primitive has an invalid element count");
    }
    if (!strip && !fan) {
        return source.indices ? DecodeIndices(*source.indices) : std::vector<std::uint32_t>{};
    }

    // Retain the original vertices and all auxiliary streams. Only the draw order expands.
    const auto faces = count - 2;
    if (faces > std::size_t(std::numeric_limits<std::int32_t>::max()) / 3) {
        throw std::length_error("glTF converted triangle list exceeds the backend draw count");
    }
    const auto indices =
        source.indices ? DecodeIndices(*source.indices) : std::vector<std::uint32_t>{};
    const auto vertexAt = [&](std::size_t ordinal) {
        return source.indices ? indices[ordinal] : static_cast<std::uint32_t>(ordinal);
    };
    std::vector<std::uint32_t> triangles(faces * 3);
    const auto                 anchor = fan ? vertexAt(0) : 0;
    for (std::size_t i = 0; i < faces; ++i) {
        auto* triangle = triangles.data() + 3 * i;
        triangle[1]    = vertexAt(i + 1);
        // Odd strip triangles reverse winding. Repeated connector vertices still consume
        // an ordinal so the first nondegenerate triangle after them has the right facing.
        if (fan) {
            triangle[0] = anchor;
            triangle[2] = vertexAt(i + 2);
        } else {
            const auto flip = 2 * (i % 2);
            triangle[0]     = vertexAt(i + flip);
            triangle[2]     = vertexAt(i + 2 - flip);
        }
    }
    return triangles;
}

/**
 * @brief Decode relative point color deltas without clamping their signed components.
 * @param accessor glTF target accessor, which may use sparse substitutions.
 * @param count Number of elements in the base color stream.
 * @return Linear RGBA deltas in accessor order.
 * @throws std::runtime_error If the accessor shape or encoding is invalid.
 */
std::vector<Color> DecodePointColorDeltas(const cgltf_accessor& accessor, std::size_t count) {
    const auto width    = cgltf_num_components(accessor.type);
    const auto type     = accessor.component_type;
    const bool floating = type == cgltf_component_type_r_32f && !accessor.normalized;
    const bool normalized =
        accessor.normalized &&
        (type == cgltf_component_type_r_8 || type == cgltf_component_type_r_8u ||
         type == cgltf_component_type_r_16 || type == cgltf_component_type_r_16u);
    if ((width != 3 && width != 4) || accessor.count != count || (!floating && !normalized)) {
        throw std::runtime_error("Invalid glTF point morph COLOR_0 accessor");
    }
    const auto         values = Detail::UnpackGltfAccessor(accessor, width);
    std::vector<Color> deltas(count);
    // RGB displacements add no alpha. Clamp the completed morph, after summing every target.
    for (std::size_t i = 0; i < count; ++i) {
        const auto* value = values.data() + i * width;
        deltas[i]         = {value[0], value[1], value[2], width == 4 ? value[3] : 0.0f};
    }
    return deltas;
}

/**
 * @brief Build compact point streams and relative morph deltas in submitted order.
 * @param source Uncompressed POINTS primitive describing the source streams.
 * @param mesh glTF mesh holding the authored target names.
 * @return Immutable geometry shared by all instances of this primitive.
 * @throws std::runtime_error If a point stream or its morph accessor is invalid.
 */
std::shared_ptr<const Geometry> LoadPoints(const cgltf_primitive& source, const cgltf_mesh& mesh) {
    const auto* accessor = cgltf_find_accessor(&source, cgltf_attribute_type_position, 0);
    if (!accessor || accessor->count == 0 || source.has_draco_mesh_compression) {
        throw std::runtime_error("glTF POINTS requires uncompressed positions");
    }
    if (source.targets_count > MorphWeights::capacity_) {
        throw std::runtime_error("glTF point cloud exceeds the supported morph target count");
    }
    const auto count     = accessor->count;
    const auto positions = Detail::UnpackGltfAccessor(*accessor, 3);
    const auto colors    = DecodeVertexColors(source, count);
    const auto uv        = Attribute(source, cgltf_attribute_type_texcoord, 2, count);
    const auto indices =
        source.indices ? DecodeIndices(*source.indices) : std::vector<std::uint32_t>{};
    const auto               drawCount = source.indices ? indices.size() : count;
    std::vector<PointVertex> points(drawCount);
    std::vector<Vec2>        pointUvs(uv.empty() ? 0 : drawCount);
    // Resolve element order once. Both native points and instanced sprites can then stream the
    // same immutable records without an index indirection in the GPU vertex stage.
    for (std::size_t drawIndex = 0; drawIndex < drawCount; ++drawIndex) {
        const auto vertex = source.indices ? indices[drawIndex] : drawIndex;
        if (vertex >= count) {
            throw std::runtime_error("glTF point index is outside its vertex accessor");
        }
        points[drawIndex].position_ = {
            positions[3 * vertex], positions[3 * vertex + 1], positions[3 * vertex + 2]};
        if (!colors.empty()) {
            points[drawIndex].color_ = colors[vertex];
        }
        if (!uv.empty()) {
            pointUvs[drawIndex] = {uv[2 * vertex], uv[2 * vertex + 1]};
        }
    }
    // A native point or a quad instance uses the same ordinal for its base and delta streams.
    // Unindexed primitives can retain the decoded displacement storage directly.
    const auto inDrawOrder = [&](auto deltas) {
        if (!source.indices) {
            return deltas;
        }
        std::vector<typename decltype(deltas)::value_type> ordered(indices.size());
        std::ranges::transform(indices, ordered.begin(), [&](auto index) { return deltas[index]; });
        return ordered;
    };
    std::vector<MorphTarget> targets(source.targets_count);
    for (std::size_t i = 0; i < targets.size(); ++i) {
        auto& target = targets[i];
        if (i < mesh.target_names_count && mesh.target_names[i]) {
            target.name_ = mesh.target_names[i];
        }
        const auto& input = source.targets[i];
        for (const auto& attribute : std::span{input.attributes, input.attributes_count}) {
            if (attribute.type == cgltf_attribute_type_position) {
                target.positions_ = inDrawOrder(DecodeMorphDeltas(*attribute.data, count));
            } else if (attribute.type == cgltf_attribute_type_color && attribute.index == 0) {
                if (colors.empty()) {
                    throw std::runtime_error("glTF point color morph requires base COLOR_0");
                }
                target.colors_ = inDrawOrder(DecodePointColorDeltas(*attribute.data, count));
            }
        }
    }
    return std::make_shared<Geometry>(std::move(points), std::move(pointUvs), std::move(targets));
}

/**
 * @brief Resolve glTF material coverage and the base map for the unlit point shader.
 * @param primitive Source primitive selecting material and linear vertex colors.
 * @param source Original glTF material providing alpha mode, or null for the default material.
 * @param surface Decoded base tint and shared color texture.
 * @return A fixed-size point material with glTF alpha and depth policy.
 */
PointsMaterial LoadPointsMaterial(
    const cgltf_primitive& primitive,
    const cgltf_material*  source,
    const MeshMaterial&    surface) {
    PointsMaterial result;
    result.color_            = surface.color_;
    result.map_              = surface.map_;
    result.size_attenuation_ = false;
    result.vertex_colors_ =
        cgltf_find_accessor(&primitive, cgltf_attribute_type_color, 0) != nullptr;
    // Mask uses the combined alpha as coverage. Blend tests depth without writing it.
    if (source) {
        result.transparent_ = source->alpha_mode == cgltf_alpha_mode_blend;
        result.depth_write_ = !result.transparent_;
        result.alpha_test_ = source->alpha_mode == cgltf_alpha_mode_mask ? source->alpha_cutoff : 0;
    }
    return result;
}

/**
 * @brief Resolve line topology before decoding shared vertex attributes.
 * @param mode glTF topology enumerant from the primitive.
 * @return Matching line mode or no line mode for other primitives.
 */
std::optional<PrimitiveTopology> LineTopology(cgltf_primitive_type mode) noexcept {
    switch (mode) {
    case cgltf_primitive_type_lines:      return PrimitiveTopology::LINE_SEGMENTS;
    case cgltf_primitive_type_line_strip: return PrimitiveTopology::LINE_STRIP;
    case cgltf_primitive_type_line_loop:  return PrimitiveTopology::LINE_LOOP;
    default:                              return std::nullopt;
    }
}

/**
 * @brief Convert the glTF base layer to an unlit line material.
 * @param source Source record supplying its alpha mode and cutoff, or null for defaults.
 * @param surface Decoded material supplying the base color and shared map.
 * @return Color, map and coverage controls for one line object.
 */
LineBasicMaterial LoadLineMaterial(const cgltf_material* source, const MeshMaterial& surface) {
    using AlphaMode = MeshBasicOptions::AlphaMode;
    LineBasicMaterial result;
    result.color_             = surface.color_;
    result.map_               = surface.map_;
    result.unlit_.alpha_mode_ = AlphaMode::OPAQUE_ALPHA;
    // Three.js uses the base material's alpha settings with unlit shading for all line modes.
    if (source) {
        result.transparent_ = source->alpha_mode == cgltf_alpha_mode_blend;
        if (result.transparent_) {
            result.unlit_.alpha_mode_ = AlphaMode::TEXTURE_ALPHA;
        } else if (source->alpha_mode == cgltf_alpha_mode_mask) {
            result.unlit_.alpha_mode_   = AlphaMode::MASK;
            result.unlit_.alpha_cutoff_ = source->alpha_cutoff;
        }
    }
    return result;
}

/**
 * @brief Adapt a triangle material to the primitive supplying its tangent frame.
 * @param primitive Source primitive that may supply explicit tangents.
 * @param material Per-primitive snapshot, safe to change without modifying shared textures.
 * @param repeatAdjustment Reproduce the second r187 material assignment for GPU instances.
 */
void AdjustMeshMaterial(
    const cgltf_primitive& primitive,
    MeshMaterial&          material,
    bool                   repeatAdjustment) {
    auto* standard = material.Standard();
    if (!standard || cgltf_find_accessor(&primitive, cgltf_attribute_type_tangent, 0)) {
        return;
    }
    /*
     * Without tangents the derivative frame follows increasing image rows.
     * The r187 instancing extension assigns the material again after wrapping
     * the original mesh. Its two Y reversals cancel. The clearcoat shader
     * already performs one reversal, so compensate only in that second case.
     */
    if (standard->normal_map_ && !repeatAdjustment) {
        standard->normal_scale_.y_ = -standard->normal_scale_.y_;
    }
    if (standard->clearcoat_normal_map_ && repeatAdjustment) {
        standard->clearcoat_normal_scale_.y_ = -standard->clearcoat_normal_scale_.y_;
    }
}

/**
 * @brief Import the root-level names used by KHR_materials_variants mappings.
 * @param file Parsed glTF document with variant records in authored order.
 * @return Mutable variant bindings for this load, or null when there are no names.
 * @throws std::runtime_error When a variant has a missing or invalid JSON string name.
 */
std::shared_ptr<Detail::MaterialVariantSet> LoadMaterialVariantSet(const cgltf_data& file) {
    if (!file.variants_count) {
        return {};
    }

    std::vector<std::string> names;
    names.reserve(file.variants_count);
    for (const auto& variant : std::span{file.variants, file.variants_count}) {
        if (!variant.name) {
            throw std::runtime_error("glTF material variant is missing its name");
        }
        // cgltf preserves JSON escapes in strings. Use the JSON codec to decode Unicode pairs.
        std::string literal{"\""};
        literal += variant.name;
        literal += '"';
        const auto  decoded = XOS::Common::ParseJson(literal);
        const auto* name    = decoded ? decoded.GetValue().GetScalar<std::string>() : nullptr;
        if (!name) {
            throw std::runtime_error("Invalid glTF material variant name");
        }
        names.push_back(*name);
    }
    return std::make_shared<Detail::MaterialVariantSet>(std::move(names));
}

/**
 * @brief Cache topology-specific mappings by source primitive to share them across scene nodes.
 */
using VariantTables =
    std::map<const cgltf_primitive*, std::shared_ptr<const Detail::PrimitiveMaterialVariants>>;

/**
 * @brief Bind the primitive's alternatives without replacing its geometry or animation state.
 * @param file Parsed source holding the canonical material indices.
 * @param primitive glTF primitive owning the flattened variant-index mappings.
 * @param materials Decoded glTF surfaces, shared with the primitive's default material path.
 * @param object Imported drawable whose topology selects the material representation.
 * @param variants Current load's variant bindings, or null when no names were declared.
 * @param tables Import-local cache for meshes instantiated by multiple glTF nodes.
 * @param repeatAdjustment Apply the same derivative frame to every alternative as to the base.
 * @throws std::runtime_error For a missing variant or material, or repeated variant index.
 */
template <typename Object>
void BindMaterialVariants(
    const cgltf_data&              file,
    const cgltf_primitive&         primitive,
    std::span<const MeshMaterial>  materials,
    const std::shared_ptr<Object>& object,
    Detail::MaterialVariantSet*    variants,
    VariantTables&                 tables,
    bool                           repeatAdjustment = false) {
    if (!primitive.mappings_count) {
        return;
    }
    if (!variants) {
        throw std::runtime_error("glTF material variant mappings require root-level variants");
    }

    auto [entry, inserted] = tables.try_emplace(&primitive);
    if (inserted) {
        auto table       = std::make_shared<Detail::PrimitiveMaterialVariants>();
        table->original_ = object->material_;
        table->alternatives_.reserve(primitive.mappings_count);
        for (const auto& mapping : std::span{primitive.mappings, primitive.mappings_count}) {
            if (!mapping.material || mapping.variant >= variants->Names().size()) {
                throw std::runtime_error("Invalid glTF material variant mapping");
            }
            const auto& surface = materials[cgltf_material_index(&file, mapping.material)];
            if constexpr (std::is_same_v<Object, Mesh>) {
                auto material = surface;
                AdjustMeshMaterial(primitive, material, repeatAdjustment);
                table->alternatives_.emplace_back(mapping.variant, std::move(material));
            } else if constexpr (std::is_same_v<Object, Points>) {
                table->alternatives_.emplace_back(
                    mapping.variant, LoadPointsMaterial(primitive, mapping.material, surface));
            } else {
                table->alternatives_.emplace_back(
                    mapping.variant, LoadLineMaterial(mapping.material, surface));
            }
        }
        // Mapping order is arbitrary in glTF. Sort once so a selection can use binary lookup.
        const auto index = [](const auto& alternative) { return alternative.first; };
        std::ranges::sort(table->alternatives_, {}, index);
        if (std::ranges::adjacent_find(table->alternatives_, {}, index) !=
            table->alternatives_.end()) {
            throw std::runtime_error("Repeated variant index in a glTF primitive");
        }
        entry->second = std::move(table);
    }
    variants->Bind(object, entry->second);
}

/**
 * @brief Load vertex attributes used by native triangles and lines.
 * @param source Source resource read by the operation.
 * @param mesh glTF mesh whose primitives are converted into geometry.
 * @param line Optional topology for native lines. Other modes use triangle conversion.
 * @return Owned renderer geometry for the requested glTF mesh.
 */
std::shared_ptr<const Geometry> LoadGeometry(
    const cgltf_primitive&           source,
    const cgltf_mesh&                mesh,
    std::optional<PrimitiveTopology> line) {
    const auto* points = cgltf_find_accessor(&source, cgltf_attribute_type_position, 0);
    if (!points) {
        throw std::runtime_error("glTF vertex primitive requires uncompressed positions");
    }
    const auto count = points->count;
    auto       indices =
        line ? (source.indices ? DecodeIndices(*source.indices) : std::vector<std::uint32_t>{})
                   : LoadTriangleIndices(source, count);
    const auto position  = Detail::UnpackGltfAccessor(*points, 3);
    const auto normals   = Attribute(source, cgltf_attribute_type_normal, 3, count);
    const auto texcoords = Attribute(source, cgltf_attribute_type_texcoord, 2, count);
    const auto tangents  = Attribute(source, cgltf_attribute_type_tangent, 4, count);
    // glTFLoader creates Line objects without a skin. Their node and position targets still
    // animate.
    const auto joints =
        line ? std::vector<float>{} : Attribute(source, cgltf_attribute_type_joints, 4, count);
    const auto weights =
        line ? std::vector<float>{} : Attribute(source, cgltf_attribute_type_weights, 4, count);
    auto                               colors = DecodeVertexColors(source, count);
    std::vector<Vertex>                vertices(count);
    std::vector<SkinVertex>            skin;
    std::vector<Geometry::SecondaryUv> secondaryUvs;

    // Decode optional channels only when the source stores them. UV0 keeps its existing stride.
    for (int channel = 1; channel <= 3; ++channel) {
        const auto* accessor = cgltf_find_accessor(&source, cgltf_attribute_type_texcoord, channel);
        if (!accessor) {
            continue;
        }
        if (accessor->count != count) {
            throw std::runtime_error("glTF texture coordinate count does not match its geometry");
        }
        if (secondaryUvs.empty()) {
            secondaryUvs.resize(count);
        }
        const auto values = Detail::UnpackGltfAccessor(*accessor, 2);
        for (std::size_t i = 0; i < count; ++i) {
            secondaryUvs[i][channel - 1] = {values[2 * i], values[2 * i + 1]};
        }
    }
    // Skin weights have no meaning without matching joint indices. Reject incomplete streams before
    // indexing either.
    if (joints.empty() != weights.empty()) {
        throw std::runtime_error("glTF skin is missing joints or weights");
    }
    if (!joints.empty()) {
        skin.resize(count);
    }
    for (std::size_t i = 0; i < count; ++i) {
        // Assemble an interleaved GPU vertex from independently decoded, equally sized accessor
        // arrays.
        auto& vertex     = vertices[i];
        vertex.position_ = {position[3 * i], position[3 * i + 1], position[3 * i + 2]};
        if (!normals.empty()) {
            vertex.normal_ = {normals[3 * i], normals[3 * i + 1], normals[3 * i + 2]};
        }
        if (!texcoords.empty()) {
            vertex.uv_ = {texcoords[2 * i], texcoords[2 * i + 1]};
        }
        if (!tangents.empty()) {
            vertex.tangent_      = {tangents[4 * i], tangents[4 * i + 1], tangents[4 * i + 2]};
            vertex.tangent_sign_ = tangents[4 * i + 3];
        }
        if (!skin.empty()) {
            auto& influences = skin[i];
            std::copy_n(joints.begin() + 4 * i, 4, influences.joints_.begin());
            std::copy_n(weights.begin() + 4 * i, 4, influences.weights_.begin());
            const float total =
                std::accumulate(influences.weights_.begin(), influences.weights_.end(), 0.0f);
            // Normalize after decoding quantized data so blended joint transforms do not scale the
            // position.
            if (total > 0) {
                for (float& weight : influences.weights_) {
                    weight /= total;
                }
            } else {
                influences.weights_ = {1, 0, 0, 0};
            }
        }
    }
    if (source.targets_count > MorphWeights::capacity_) {
        throw std::runtime_error("glTF mesh exceeds the supported morph target count");
    }
    std::vector<MorphTarget> morphTargets(source.targets_count);
    // Preserve target order so node weights and animation samples address the same relative
    // streams.
    for (std::size_t i = 0; i < morphTargets.size(); ++i) {
        auto& target = morphTargets[i];
        if (i < mesh.target_names_count && mesh.target_names[i]) {
            target.name_ = mesh.target_names[i];
        }
        const auto& input = source.targets[i];
        for (const auto& attribute : std::span{input.attributes, input.attributes_count}) {
            switch (attribute.type) {
            case cgltf_attribute_type_position:
                target.positions_ = DecodeMorphDeltas(*attribute.data, count);
                break;
            case cgltf_attribute_type_normal:
                target.normals_ = DecodeMorphDeltas(*attribute.data, count);
                break;
            case cgltf_attribute_type_tangent:
                target.tangents_ = DecodeMorphDeltas(*attribute.data, count);
                break;
            default: break;
            }
        }
    }
    if (line) {
        return std::make_shared<Geometry>(
            *line,
            std::move(vertices),
            std::move(indices),
            std::move(skin),
            std::move(morphTargets),
            std::move(secondaryUvs),
            std::move(colors));
    }
    if (!morphTargets.empty() || !secondaryUvs.empty() || !colors.empty()) {
        return std::make_shared<Geometry>(
            std::move(vertices),
            std::move(indices),
            std::move(skin),
            std::move(morphTargets),
            std::move(secondaryUvs),
            std::move(colors));
    }
    if (!skin.empty()) {
        return std::make_shared<Geometry>(std::move(vertices), std::move(indices), std::move(skin));
    }
    if (!indices.empty()) {
        return std::make_shared<Geometry>(std::move(vertices), std::move(indices));
    }
    return std::make_shared<Geometry>(std::move(vertices));
}

/**
 * @brief Load inverse bind matrices and preserve the precise joint order of the source skin.
 * @param source Source resource read by the operation.
 * @param file File being loaded, parsed or written.
 * @param nodes Node collection traversed by the operation.
 * @return The skin and inverse bind matrices referenced by the model.
 */
std::shared_ptr<const Skin> LoadSkin(
    const cgltf_skin&                          source,
    const cgltf_data&                          file,
    const std::vector<std::shared_ptr<Group>>& nodes) {
    if (!source.joints_count || source.joints_count > Skin::capacity_) {
        throw std::runtime_error("glTF skin exceeds the supported joint count");
    }
    auto               skin = std::make_shared<Skin>();
    std::vector<float> matrices;
    if (source.inverse_bind_matrices) {
        if (source.inverse_bind_matrices->count < source.joints_count) {
            throw std::runtime_error("Incomplete inverse binds");
        }
        matrices = Detail::UnpackGltfAccessor(*source.inverse_bind_matrices, 16);
    }
    for (std::size_t i = 0; i < source.joints_count; ++i) {
        skin->joints_.emplace_back(nodes[cgltf_node_index(&file, source.joints[i])]);
        std::array<float, 16> matrix{};
        if (matrices.empty()) {
            matrix[0] = matrix[5] = matrix[10] = matrix[15] = 1;
        } else {
            std::copy_n(matrices.begin() + i * 16, 16, matrix.begin());
        }
        skin->inverse_bind_.push_back(matrix);
    }
    return skin;
}

/**
 * @brief Create clips for transform and instance-local morph channels.
 * @param file File being loaded, parsed or written.
 * @param nodes Node collection traversed by the operation.
 * @param animation glTF animation supplying the channels and keyframes.
 * @param morphs Morph bindings used to resolve animated weight channels.
 * @return Owned animation clip created from the source channels.
 */
std::shared_ptr<const AnimationClip> LoadClip(
    const cgltf_animation&                            animation,
    const cgltf_data&                                 file,
    const std::vector<std::shared_ptr<Group>>&        nodes,
    const std::vector<std::shared_ptr<MorphWeights>>& morphs) {
    using Property      = AnimationTrack::Property;
    using Interpolation = AnimationTrack::Interpolation;
    auto clip           = std::make_shared<AnimationClip>();
    if (animation.name) {
        clip->name_ = animation.name;
    }
    for (const auto& channel : std::span{animation.channels, animation.channels_count}) {
        if (!channel.target_node || !channel.sampler) {
            continue;
        }
        AnimationTrack track;
        const auto     nodeIndex = cgltf_node_index(&file, channel.target_node);
        track.node_              = nodes[nodeIndex];
        switch (channel.target_path) {
        case cgltf_animation_path_type_translation: track.property_ = Property::POSITION; break;
        case cgltf_animation_path_type_rotation:    track.property_ = Property::ROTATION; break;
        case cgltf_animation_path_type_scale:       track.property_ = Property::SCALE; break;
        case cgltf_animation_path_type_weights:     track.property_ = Property::MORPH_WEIGHTS; break;
        default:                                    continue;
        }
        const auto& sampler = *channel.sampler;
        if (!sampler.input || !sampler.output) {
            throw std::runtime_error("Incomplete glTF animation sampler");
        }
        if (sampler.interpolation == cgltf_interpolation_type_step) {
            track.interpolation_ = Interpolation::STEP;
        }
        if (sampler.interpolation == cgltf_interpolation_type_cubic_spline) {
            track.interpolation_ = Interpolation::CUBIC_SPLINE;
        }
        track.times_ = Detail::UnpackGltfAccessor(*sampler.input, 1);
        // Some exported glTF clips repeat timestamps with different values. Keep both sides of
        // that instant, as Three.js does. The mixer only interpolates positive-duration spans.
        if (track.times_.empty() ||
            std::ranges::any_of(track.times_, [](float time) { return !std::isfinite(time); }) ||
            std::ranges::adjacent_find(track.times_, std::greater{}) != track.times_.end()) {
            throw std::runtime_error("glTF animation times must be finite and nondecreasing");
        }
        const bool  morph  = track.property_ == Property::MORPH_WEIGHTS;
        const auto& state  = morphs[nodeIndex];
        const auto  stride = morph && state ? state->Values().size() : 1;
        // A cubic key stores incoming tangent, value and outgoing tangent. Other interpolation
        // modes store only the value.
        const auto groups = track.interpolation_ == Interpolation::CUBIC_SPLINE ? 3u : 1u;
        if ((morph && !state) || sampler.output->count % (stride * groups) != 0 ||
            sampler.output->count / (stride * groups) != track.times_.size()) {
            throw std::runtime_error("Invalid glTF animation sample count");
        }
        if (morph) {
            track.morph_       = state;
            track.weight_keys_ = Detail::UnpackGltfAccessor(*sampler.output, 1);
        } else {
            const auto width  = track.property_ == Property::ROTATION ? 4u : 3u;
            const auto values = Detail::UnpackGltfAccessor(*sampler.output, width);
            track.keys_.resize(sampler.output->count);
            for (std::size_t i = 0; i < track.keys_.size(); ++i) {
                std::copy_n(values.begin() + i * width, width, track.keys_[i].begin());
            }
        }
        clip->duration_ = std::max(clip->duration_, track.times_.back());
        clip->tracks_.push_back(std::move(track));
    }
    return clip;
}

}  // namespace

/**
 * @brief Import with the Khronos rotation convention for standard glTF assets.
 * @param path Local glTF or GLB file and base path for external resources.
 * @return Imported scene and animation clips.
 */
GltfAsset GLTFLoader::Load(const std::filesystem::path& path) const {
    return Load(path, TextureTransformConvention::KHRONOS);
}

/**
 * @brief Decode the glTF asset and apply its selected texture rotation convention during import.
 * @param path Local glTF or GLB file and base path for external resources.
 * @param convention Interprets the rotation authored in KHR_texture_transform.
 * @return Imported scene and animation clips.
 */
GltfAsset GLTFLoader::Load(const std::filesystem::path& path, TextureTransformConvention convention)
    const {
    const auto          bytes = ReadFile(path);
    const cgltf_options options{};
    cgltf_data*         parsed{};
    Checked(cgltf_parse(&options, bytes.data(), bytes.size(), &parsed), "glTF parsing");
    const std::unique_ptr<cgltf_data, decltype(&cgltf_free)> file(parsed, &cgltf_free);
#if defined(NXR_RENDER_DISABLE_GLTF)
    if (file->file_type == cgltf_file_type_gltf) {
        throw std::runtime_error("JSON glTF loading is disabled in this Nerion build");
    }
#endif
#if defined(NXR_RENDER_DISABLE_GLB)
    if (file->file_type == cgltf_file_type_glb) {
        throw std::runtime_error("GLB loading is disabled in this Nerion build");
    }
#endif
    const auto utf8             = path.u8string();
    const auto materialVariants = LoadMaterialVariantSet(*file);
#if defined(NXR_RENDER_DISABLE_MESHOPT)
    // A disabled decoder cannot supply compressed buffer views.
    if (std::ranges::any_of(
            std::span{file->buffer_views, file->buffer_views_count},
            [](const auto& view) { return view.has_meshopt_compression; }) ||
        std::ranges::any_of(
            std::span{file->extensions_required, file->extensions_required_count},
            [](const char* name) {
                return std::string_view{name} == "KHR_meshopt_compression" ||
                       std::string_view{name} == "EXT_meshopt_compression";
            })) {
        throw std::runtime_error("Meshopt compression is disabled in this Nerion build");
    }
    Checked(
        cgltf_load_buffers(&options, file.get(), reinterpret_cast<const char*>(utf8.c_str())),
        "glTF buffer loading");
#else
    Detail::LoadMeshoptBuffers(*file, options, reinterpret_cast<const char*>(utf8.c_str()));
#endif

    std::map<std::pair<std::size_t, TextureColorSpace>, std::shared_ptr<const Texture>> textures;
    const auto texture = [&](const cgltf_texture_view& view,
                             TextureColorSpace colorSpace) -> std::shared_ptr<const Texture> {
        if (!view.texture) {
            return {};
        }
        // Match Three.js r187's extension priority before using the ordinary image source.
        const auto* image = view.texture->image;
#if !defined(NXR_RENDER_DISABLE_AVIF)
        if (view.texture->has_avif) {
            image = view.texture->avif_image;
        }
#endif
#if !defined(NXR_RENDER_DISABLE_WEBP)
        if (view.texture->has_webp) {
            image = view.texture->webp_image;
        }
#endif
#if !defined(NXR_RENDER_DISABLE_KTX2)
        if (view.texture->has_basisu) {
            image = view.texture->basisu_image;
        }
#endif
        if (!image) {
            throw std::runtime_error("glTF texture has no image source supported by this build");
        }
        TextureCoordinates coordinates;
        const int          channel = view.has_transform && view.transform.has_texcoord
                                         ? view.transform.texcoord
                                         : view.texcoord;
        if (channel < 0 || channel > 3) {
            throw std::runtime_error("glTF texture requires a TEXCOORD channel from 0 through 3");
        }
        coordinates.channel_ = static_cast<unsigned>(channel);
        if (view.has_transform) {
            coordinates.offset_ = {view.transform.offset[0], view.transform.offset[1]};
            coordinates.scale_  = {view.transform.scale[0], view.transform.scale[1]};
            // r187's loader negates the sine terms in the rotation matrix. Resolve the
            // difference once at import so both conventions share the same GPU pipeline.
            coordinates.rotation_ = convention == TextureTransformConvention::THREE_JS_R187
                                        ? -view.transform.rotation
                                        : view.transform.rotation;
        }

        // Decode once even when several material slots transform the same glTF texture.
        const auto key      = std::pair{cgltf_texture_index(file.get(), view.texture), colorSpace};
        auto       resource = textures.find(key);
        if (resource == textures.end()) {
            resource = textures
                           .emplace(
                               key,
                               DecodeImage(
                                   *image,
                                   path.parent_path(),
                                   colorSpace,
                                   Sampling(view.texture->sampler)))
                           .first;
        }
        return Texture::WithCoordinates(resource->second, coordinates);
    };

    std::vector<MeshMaterial> materials;
    // Translate material records once so instances share immutable texture resources and source
    // settings.
    for (const auto& source : std::span{file->materials, file->materials_count}) {
        MeshBasicMaterial color;
        const auto&       pbr = source.pbr_metallic_roughness;
        color.color_          = {
            pbr.base_color_factor[0],
            pbr.base_color_factor[1],
            pbr.base_color_factor[2],
            pbr.base_color_factor[3]};
        color.map_         = texture(pbr.base_color_texture, TextureColorSpace::SRGB);
        color.transparent_ = source.alpha_mode == cgltf_alpha_mode_blend;
        if (source.unlit) {
            // Import only base color and coverage for unlit materials. PBR texture slots are
            // fallback data for viewers without the extension and never reach this draw.
            using AlphaMode = MeshBasicOptions::AlphaMode;
            color.unlit_.alpha_mode_ =
                source.alpha_mode == cgltf_alpha_mode_mask
                    ? AlphaMode::MASK
                    : (color.transparent_ ? AlphaMode::TEXTURE_ALPHA : AlphaMode::OPAQUE_ALPHA);
            color.unlit_.alpha_cutoff_ = source.alpha_cutoff;
            color.unlit_.double_sided_ = source.double_sided;
            materials.emplace_back(std::move(color));
            continue;
        }

        MeshStandardMaterial material;
        static_cast<MeshBasicMaterial&>(material) = std::move(color);
        material.metalness_                       = pbr.metallic_factor;
        material.roughness_                       = pbr.roughness_factor;
        material.metallic_roughness_map_ =
            texture(pbr.metallic_roughness_texture, TextureColorSpace::LINEAR);
        material.normal_map_   = texture(source.normal_texture, TextureColorSpace::LINEAR);
        material.normal_scale_ = {source.normal_texture.scale, source.normal_texture.scale};
        material.ao_map_       = texture(source.occlusion_texture, TextureColorSpace::LINEAR);
        // Preserve the public default for a texture that the application may assign later.
        if (material.ao_map_) {
            material.ao_map_intensity_ = source.occlusion_texture.scale;
        }
        material.emissive_ = {
            source.emissive_factor[0], source.emissive_factor[1], source.emissive_factor[2], 1};
        material.emissive_map_ = texture(source.emissive_texture, TextureColorSpace::SRGB);
        // cgltf preserves unknown extension JSON. Read the two material extensions supported
        // by the pinned Three.js loader without reparsing the model or duplicating image uploads.
        for (const auto& extension : std::span{source.extensions, source.extensions_count}) {
            const std::string_view name{extension.name};
            const bool             bump = name == "EXT_materials_bump";
            if (!bump && name != "KHR_materials_diffuse_roughness") {
                continue;
            }
            const auto data = XOS::Common::ParseJson(extension.data);
            if (!data || !data.GetValue().GetObject()) {
                throw std::runtime_error("Invalid " + std::string{name} + " material");
            }
            const auto& properties = data.GetValue();
            const auto  factor     = ExtensionNumber(
                properties.Find(bump ? "bumpFactor" : "diffuseRoughnessFactor"), bump ? 1 : 0);
            auto map = texture(
                ExtensionTextureView(
                    *file, properties.Find(bump ? "bumpTexture" : "diffuseRoughnessTexture")),
                TextureColorSpace::LINEAR);
            if (bump) {
                material.bump_scale_ = static_cast<float>(factor);
                material.bump_map_   = std::move(map);
            } else {
                material.diffuse_roughness_     = static_cast<float>(factor);
                material.diffuse_roughness_map_ = std::move(map);
            }
        }
        if (source.has_emissive_strength) {
            material.emissive_intensity_ = source.emissive_strength.emissive_strength;
        }
        if (source.has_ior) {
            material.ior_ = source.ior.ior;
        }
        if (source.has_specular) {
            const auto& specular         = source.specular;
            material.specular_intensity_ = specular.specular_factor;
            material.specular_color_     = {
                specular.specular_color_factor[0],
                specular.specular_color_factor[1],
                specular.specular_color_factor[2],
                1};
            material.specular_intensity_map_ =
                texture(specular.specular_texture, TextureColorSpace::LINEAR);
            material.specular_color_map_ =
                texture(specular.specular_color_texture, TextureColorSpace::SRGB);
        }
        if (source.has_clearcoat) {
            // Clearcoat is a separate dielectric lobe. None of its three maps encode sRGB.
            const auto& coat              = source.clearcoat;
            material.clearcoat_           = coat.clearcoat_factor;
            material.clearcoat_roughness_ = coat.clearcoat_roughness_factor;
            material.clearcoat_map_ = texture(coat.clearcoat_texture, TextureColorSpace::LINEAR);
            material.clearcoat_roughness_map_ =
                texture(coat.clearcoat_roughness_texture, TextureColorSpace::LINEAR);
            material.clearcoat_normal_map_ =
                texture(coat.clearcoat_normal_texture, TextureColorSpace::LINEAR);
            if (material.clearcoat_normal_map_) {
                material.clearcoat_normal_scale_ = {
                    coat.clearcoat_normal_texture.scale, coat.clearcoat_normal_texture.scale};
            }
        }
        if (source.has_anisotropy) {
            // RG encodes a signed tangent direction and blue scales the material strength.
            const auto& anisotropy        = source.anisotropy;
            material.anisotropy_          = anisotropy.anisotropy_strength;
            material.anisotropy_rotation_ = anisotropy.anisotropy_rotation;
            material.anisotropy_map_ =
                texture(anisotropy.anisotropy_texture, TextureColorSpace::LINEAR);
        }
        if (source.has_iridescence) {
            // The extension's two maps are data, with independent UV and sampler bindings.
            const auto& film                    = source.iridescence;
            material.iridescence_               = film.iridescence_factor;
            material.iridescence_ior_           = film.iridescence_ior;
            material.iridescence_thickness_min_ = film.iridescence_thickness_min;
            material.iridescence_thickness_max_ = film.iridescence_thickness_max;
            material.iridescence_map_ =
                texture(film.iridescence_texture, TextureColorSpace::LINEAR);
            material.iridescence_thickness_map_ =
                texture(film.iridescence_thickness_texture, TextureColorSpace::LINEAR);
        }
        if (source.has_sheen) {
            const auto& sheen     = source.sheen;
            material.sheen_color_ = {
                sheen.sheen_color_factor[0],
                sheen.sheen_color_factor[1],
                sheen.sheen_color_factor[2],
                1};
            material.sheen_roughness_ = sheen.sheen_roughness_factor;
            material.sheen_color_map_ = texture(sheen.sheen_color_texture, TextureColorSpace::SRGB);
            // Using the sRGB source for both slots is safe because the hardware leaves alpha
            // linear. Coordinate views still retain separate TEXCOORD choices and transforms.
            const auto space =
                sheen.sheen_roughness_texture.texture == sheen.sheen_color_texture.texture
                    ? TextureColorSpace::SRGB
                    : TextureColorSpace::LINEAR;
            material.sheen_roughness_map_ = texture(sheen.sheen_roughness_texture, space);
        }
        if (source.has_transmission) {
            material.transmission_ = source.transmission.transmission_factor;
            material.transmission_map_ =
                texture(source.transmission.transmission_texture, TextureColorSpace::LINEAR);
        }
        if (source.has_dispersion) {
            // glTF stores 20 divided by the Abbe number, including the artist exaggeration range.
            material.dispersion_ = source.dispersion.dispersion;
        }
        if (source.has_volume) {
            const auto& volume      = source.volume;
            material.thickness_     = volume.thickness_factor;
            material.thickness_map_ = texture(volume.thickness_texture, TextureColorSpace::LINEAR);
            material.attenuation_distance_ = volume.attenuation_distance;
            material.attenuation_color_    = {
                volume.attenuation_color[0],
                volume.attenuation_color[1],
                volume.attenuation_color[2],
                1};
        }
        material.double_sided_ = source.double_sided;
        if (source.alpha_mode == cgltf_alpha_mode_mask) {
            material.alpha_test_ = source.alpha_cutoff;
        }
        materials.emplace_back(std::move(material));
    }

    std::vector<std::shared_ptr<Group>> nodes;
    // Create every group before linking hierarchy edges or joints. Forward references then resolve
    // by glTF node index.
    nodes.reserve(file->nodes_count);
    for (const auto& source : std::span{file->nodes, file->nodes_count}) {
        const auto node = std::make_shared<Group>();
        if (source.name) {
            node->name_ = source.name;
        }
        if (source.has_translation) {
            node->position_ = {source.translation[0], source.translation[1], source.translation[2]};
        }
        if (source.has_scale) {
            node->scale_ = {source.scale[0], source.scale[1], source.scale[2]};
        }
        if (source.has_rotation) {
            node->quaternion_ = std::array{
                source.rotation[0], source.rotation[1], source.rotation[2], source.rotation[3]};
        }
        if (source.has_matrix) {
            node->matrix_.emplace();
            std::copy_n(source.matrix, 16, node->matrix_->begin());
        }
        nodes.push_back(node);
    }

    std::vector<std::shared_ptr<const Skin>> skins;
    for (const auto& source : std::span{file->skins, file->skins_count}) {
        skins.push_back(LoadSkin(source, *file, nodes));
    }
    // Cache immutable geometry by primitive while storing independent animation state by node.
    std::map<const cgltf_primitive*, std::shared_ptr<const Geometry>> geometries;
    VariantTables                                                     variantTables;
    /*
     * One glTF primitive may appear on both regular and instanced nodes. Their
     * reference-mode material variants cannot share a derivative tangent frame.
     */
    VariantTables                              instanceVariantTables;
    std::vector<std::shared_ptr<MorphWeights>> morphs(nodes.size());
    MeshStandardMaterial                       defaultStandard;
    defaultStandard.metalness_ = 1;
    const MeshMaterial defaultMaterial{defaultStandard};
    for (const auto& source : std::span{file->nodes, file->nodes_count}) {
        const auto  index = cgltf_node_index(file.get(), &source);
        const auto& node  = nodes[index];
        for (const auto* child : std::span{source.children, source.children_count}) {
            node->Add(nodes[cgltf_node_index(file.get(), child)]);
        }
        // Lights can live on nodes with or without a drawable primitive.
        if (source.light) {
            AttachPunctualLight(*node, *source.light);
        }
        if (!source.mesh) {
            continue;
        }
        // Every triangle primitive in this node shares the placement array and its custom data.
        const auto instanceData = Detail::LoadGltfInstanceData(source);
        // glTF defines pose state per node. Sibling points and triangle primitives share it.
        const auto bindMorphWeights = [&](auto& object) {
            if (const auto& weights = object.GetMorphWeights()) {
                auto& instance = morphs[index];
                if (instance) {
                    object.SetMorphWeights(instance);
                } else {
                    instance = weights;
                    // Node overrides take precedence over the mesh defaults.
                    if (source.weights) {
                        instance->Set({source.weights, source.weights_count});
                    } else if (source.mesh->weights) {
                        instance->Set({source.mesh->weights, source.mesh->weights_count});
                    }
                }
            }
        };
        for (const auto& primitive :
             std::span{source.mesh->primitives, source.mesh->primitives_count}) {
            const bool isPoints       = primitive.type == cgltf_primitive_type_points;
            auto [geometry, inserted] = geometries.try_emplace(&primitive);
            if (inserted) {
                // Decode a compressed primitive once, before sharing its immutable geometry
                // with every node that references the source mesh.
                if (primitive.has_draco_mesh_compression) {
#if defined(NXR_RENDER_DISABLE_DRACO)
                    throw std::runtime_error("Draco compression is disabled in this Nerion build");
#else
                    const Detail::DracoPrimitive decoded{primitive};
                    geometry->second = LoadGeometry(decoded.GetPrimitive(), *source.mesh, {});
#endif
                } else {
                    geometry->second =
                        isPoints
                            ? LoadPoints(primitive, *source.mesh)
                            : LoadGeometry(primitive, *source.mesh, LineTopology(primitive.type));
                }
            }
            const MeshMaterial& material =
                primitive.material ? materials[cgltf_material_index(file.get(), primitive.material)]
                                   : defaultMaterial;
            // Three.js realizes POINTS as an independent unlit object, including under a node
            // that also references a skin. Its inherited node transform is still animated.
            if (isPoints) {
                auto points = std::make_shared<Points>(
                    geometry->second, LoadPointsMaterial(primitive, primitive.material, material));
                if (source.mesh->name) {
                    points->name_ = source.mesh->name;
                }
                bindMorphWeights(*points);
                BindMaterialVariants(
                    *file, primitive, materials, points, materialVariants.get(), variantTables);
                node->Add(std::move(points));
                continue;
            }
            if (geometry->second->IsLine()) {
                auto line = std::make_shared<Line>(
                    geometry->second, LoadLineMaterial(primitive.material, material));
                line->depth_write_ = !line->material_.transparent_;
                if (source.mesh->name) {
                    line->name_ = source.mesh->name;
                }
                bindMorphWeights(*line);
                BindMaterialVariants(
                    *file, primitive, materials, line, materialVariants.get(), variantTables);
                node->Add(std::move(line));
                continue;
            }
            std::shared_ptr<Mesh> mesh;
            if (instanceData) {
                mesh = std::make_shared<InstancedMesh>(geometry->second, material, instanceData);
            } else {
                mesh = std::make_shared<Mesh>(geometry->second, material);
            }
            const bool repeatAdjustment =
                instanceData && convention == TextureTransformConvention::THREE_JS_R187;
            AdjustMeshMaterial(primitive, mesh->material_, repeatAdjustment);
            bindMorphWeights(*mesh);
            if (source.skin && !geometry->second->SkinVertices().empty()) {
                mesh->skin_ = skins[cgltf_skin_index(file.get(), source.skin)];
                // Geometry validated the indices once, even if several nodes reuse this accessor.
                if (geometry->second->RequiredJointCount() > mesh->skin_->joints_.size()) {
                    throw std::runtime_error("glTF joint index is outside its skin");
                }
            }
            BindMaterialVariants(
                *file,
                primitive,
                materials,
                mesh,
                materialVariants.get(),
                repeatAdjustment ? instanceVariantTables : variantTables,
                repeatAdjustment);
            node->Add(std::move(mesh));
        }
    }

    GltfAsset asset{std::make_shared<Group>(), {}};
    asset.material_variants_ = materialVariants;
    const auto* scene = file->scene ? file->scene : file->scenes_count ? &file->scenes[0] : nullptr;
    if (scene) {
        if (scene->name) {
            asset.scene_->name_ = scene->name;
        }
        for (const auto* node : std::span{scene->nodes, scene->nodes_count}) {
            asset.scene_->Add(nodes[cgltf_node_index(file.get(), node)]);
        }
    } else {
        for (const auto& node : nodes) {
            if (!node->Parent()) {
                asset.scene_->Add(node);
            }
        }
    }
    // Bind cameras and clips after the scene owns the final set of parent links.
    asset.cameras_ = LoadCameras(*file, nodes, *asset.scene_);
    for (const auto& animation : std::span{file->animations, file->animations_count}) {
        asset.animations_.push_back(LoadClip(animation, *file, nodes, morphs));
    }
    return asset;
}

}  // namespace XOS::Nerion
