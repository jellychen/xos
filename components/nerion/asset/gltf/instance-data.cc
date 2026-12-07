/**
 * @file instance-data.cc
 * @brief Decode EXT_mesh_gpu_instancing node attributes into shared placement data.
 */

#include "instance-data.h"
#include "accessor.h"
#include "../../renderable/instance-data.h"

#include <cgltf.h>
#include <glm/ext/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Decode the local arrays of an EXT_mesh_gpu_instancing triangle node.
 * @param source Node whose triangle primitives will share these placement attributes.
 * @return Shared placement data, or null for a regular node or a non-triangle Three.js fallback.
 * @throws std::runtime_error For invalid shapes, component types or rotation data.
 */
std::shared_ptr<InstanceData> LoadGltfInstanceData(const cgltf_node& source) {
    if (!source.has_mesh_gpu_instancing) {
        return {};
    }
    // r187 applies this extension to triangle primitives, including strips and fans.
    if (!std::ranges::all_of(
            std::span{source.mesh->primitives, source.mesh->primitives_count},
            [](const auto& primitive) {
                return primitive.type == cgltf_primitive_type_triangles ||
                       primitive.type == cgltf_primitive_type_triangle_strip ||
                       primitive.type == cgltf_primitive_type_triangle_fan;
            })) {
        return {};
    }
    const auto attributes = std::span{
        source.mesh_gpu_instancing.attributes, source.mesh_gpu_instancing.attributes_count};
    const auto            count     = attributes.front().data->count;
    constexpr std::size_t kMaxBytes = 256 * 1024 * 1024;
    if (count == 0 || count > kMaxBytes / sizeof(MeshInstance)) {
        throw std::length_error("glTF mesh instance count exceeds the instance data budget");
    }

    // Known streams have format requirements. Custom semantics keep their unpacked values.
    const auto find = [&](std::string_view name) -> const cgltf_accessor* {
        const cgltf_accessor* match = nullptr;
        for (const auto& attribute : attributes) {
            if (attribute.name == name) {
                if (match) {
                    throw std::runtime_error("Duplicate glTF mesh instance attribute");
                }
                match = attribute.data;
            }
        }
        return match;
    };
    const auto vectorStream = [&](std::string_view name) -> std::vector<float> {
        const auto* accessor = find(name);
        if (!accessor) {
            return {};
        }
        if (accessor->component_type != cgltf_component_type_r_32f ||
            accessor->type != cgltf_type_vec3 || accessor->normalized) {
            throw std::runtime_error("glTF mesh instance translation and scale require FLOAT VEC3");
        }
        return UnpackGltfAccessor(*accessor, 3);
    };
    const auto         translations = vectorStream("TRANSLATION");
    const auto         scales       = vectorStream("SCALE");
    std::vector<float> rotations;
    if (const auto* accessor = find("ROTATION")) {
        const bool floating =
            accessor->component_type == cgltf_component_type_r_32f && !accessor->normalized;
        const bool quantized =
            accessor->normalized && (accessor->component_type == cgltf_component_type_r_8 ||
                                     accessor->component_type == cgltf_component_type_r_16);
        if (accessor->type != cgltf_type_vec4 || (!floating && !quantized)) {
            throw std::runtime_error("Invalid glTF mesh instance rotation accessor");
        }
        rotations = UnpackGltfAccessor(*accessor, 4);
    }
    std::vector<float> colors;
    std::size_t        colorWidth = 0;
    if (const auto* accessor = find("_COLOR_0")) {
        if (accessor->type != cgltf_type_vec3 && accessor->type != cgltf_type_vec4) {
            throw std::runtime_error("glTF mesh instance color requires VEC3 or VEC4");
        }
        colorWidth = cgltf_num_components(accessor->type);
        colors     = UnpackGltfAccessor(*accessor, colorWidth);
    }

    std::vector<MeshInstance> instances(count);
    for (std::size_t index = 0; index < count; ++index) {
        auto& instance = instances[index];
        // Absent channels use identity TRS. Normalize rotations after component quantization.
        glm::mat4 matrix{1};
        if (!rotations.empty()) {
            const auto*     xyzw = rotations.data() + 4 * index;
            const glm::quat rotation{xyzw[3], xyzw[0], xyzw[1], xyzw[2]};
            const float     squared = glm::dot(rotation, rotation);
            if (!(squared > 0) || !std::isfinite(squared)) {
                throw std::runtime_error("Invalid glTF mesh instance quaternion");
            }
            matrix = glm::mat4_cast(glm::normalize(rotation));
        }
        if (!scales.empty()) {
            matrix = glm::scale(matrix, glm::make_vec3(scales.data() + 3 * index));
        }
        if (!translations.empty()) {
            matrix[3] = glm::vec4{glm::make_vec3(translations.data() + 3 * index), 1};
        }
        std::copy_n(glm::value_ptr(matrix), instance.matrix_.size(), instance.matrix_.data());
        if (!colors.empty()) {
            const auto* rgb = colors.data() + colorWidth * index;
            // Match WebGLRenderer's instance color multiplication, leaving alpha to the material.
            instance.color_ = {rgb[0], rgb[1], rgb[2]};
        }
    }

    std::vector<InstanceAttribute> custom;
    std::size_t                    bytes = count * sizeof(MeshInstance);
    for (const auto& attribute : attributes) {
        const std::string_view name{attribute.name};
        if (!name.starts_with('_') || name == "_COLOR_0") {
            continue;
        }
        const auto width = cgltf_num_components(attribute.data->type);
        if (width == 0 || count > (kMaxBytes - bytes) / sizeof(float) / width) {
            throw std::length_error(
                "glTF custom mesh instance data exceeds the instance data budget");
        }
        custom.push_back({std::string{name}, width, UnpackGltfAccessor(*attribute.data, width)});
        bytes += count * width * sizeof(float);
    }
    return std::make_shared<InstanceData>(std::move(instances), std::move(custom));
}

}  // namespace XOS::Nerion::Detail
