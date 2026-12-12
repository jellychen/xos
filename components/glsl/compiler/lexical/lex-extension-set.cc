/**
 * @file lex-extension-set.cc
 * @brief Resolves static extension names and updates fixed feature bits.
 */

#include "lex-extension-set.h"

namespace GLSL {
namespace {

/**
 * @brief Case-sensitive extension names sorted in enum order.
 */
constexpr std::string_view kExtensionNames[] = {
    "GL_AMD_gpu_shader_half_float",
    "GL_AMD_gpu_shader_half_float_fetch",
    "GL_AMD_gpu_shader_int16",
    "GL_AMD_shader_explicit_vertex_parameter",
    "GL_ANDROID_extension_pack_es31a",
    "GL_ARB_explicit_attrib_location",
    "GL_ARB_gpu_shader5",
    "GL_ARB_gpu_shader_fp64",
    "GL_ARB_gpu_shader_int64",
    "GL_ARB_shader_atomic_counters",
    "GL_ARB_shader_image_load_store",
    "GL_ARB_shader_storage_buffer_object",
    "GL_ARB_shading_language_420pack",
    "GL_ARB_tessellation_shader",
    "GL_ARB_texture_cube_map_array",
    "GL_ARB_texture_multisample",
    "GL_ARB_texture_rectangle",
    "GL_ARB_vertex_attrib_64bit",
    "GL_ARM_tensors",
    "GL_EXT_YUV_target",
    "GL_EXT_bfloat16",
    "GL_EXT_debug_printf",
    "GL_EXT_demote_to_helper_invocation",
    "GL_EXT_float_e4m3",
    "GL_EXT_float_e5m2",
    "GL_EXT_fragment_shader_barycentric",
    "GL_EXT_gpu_shader5",
    "GL_EXT_mesh_shader",
    "GL_EXT_nontemporal_keyword",
    "GL_EXT_nonuniform_qualifier",
    "GL_EXT_ray_query",
    "GL_EXT_ray_tracing",
    "GL_EXT_shader_16bit_storage",
    "GL_EXT_shader_8bit_storage",
    "GL_EXT_shader_explicit_arithmetic_types",
    "GL_EXT_shader_explicit_arithmetic_types_float16",
    "GL_EXT_shader_explicit_arithmetic_types_float32",
    "GL_EXT_shader_explicit_arithmetic_types_float64",
    "GL_EXT_shader_explicit_arithmetic_types_int16",
    "GL_EXT_shader_explicit_arithmetic_types_int32",
    "GL_EXT_shader_explicit_arithmetic_types_int64",
    "GL_EXT_shader_explicit_arithmetic_types_int8",
    "GL_EXT_shader_image_int64",
    "GL_EXT_shader_subgroup_extended_types_float16",
    "GL_EXT_shader_subgroup_extended_types_int16",
    "GL_EXT_shader_subgroup_extended_types_int64",
    "GL_EXT_shader_subgroup_extended_types_int8",
    "GL_EXT_shadow_samplers",
    "GL_EXT_spirv_intrinsics",
    "GL_EXT_terminate_invocation",
    "GL_EXT_tessellation_shader",
    "GL_EXT_texture_array",
    "GL_EXT_texture_buffer",
    "GL_EXT_texture_cube_map_array",
    "GL_KHR_cooperative_matrix",
    "GL_NV_cooperative_matrix",
    "GL_NV_cooperative_matrix2",
    "GL_NV_cooperative_vector",
    "GL_NV_displacement_micromap",
    "GL_NV_fragment_shader_barycentric",
    "GL_NV_gpu_shader5",
    "GL_NV_integer_cooperative_matrix",
    "GL_NV_mesh_shader",
    "GL_NV_ray_tracing",
    "GL_NV_shader_invocation_reorder",
    "GL_NV_shader_noperspective_interpolation",
    "GL_OES_EGL_image_external",
    "GL_OES_EGL_image_external_essl3",
    "GL_OES_gpu_shader5",
    "GL_OES_shader_multisample_interpolation",
    "GL_OES_tessellation_shader",
    "GL_OES_texture_3D",
    "GL_OES_texture_buffer",
    "GL_OES_texture_cube_map_array",
    "GL_OES_texture_storage_multisample_2d_array",
};
}

/**
 * @brief Looks up a feature with binary search over immutable names.
 * @param name Case-sensitive extension name.
 * @return Enum identity or COUNT for unknown names.
 */
LexExtension LexFindExtension(std::string_view name) noexcept {
    unsigned begin = 0, end = static_cast<unsigned>(LexExtension::COUNT);
    while (begin < end) {
        const auto middle = begin + (end - begin) / 2;
        if (kExtensionNames[middle] < name) {
            begin = middle + 1;
        } else {
            end = middle;
        }
    }

    return begin < static_cast<unsigned>(LexExtension::COUNT) && kExtensionNames[begin] == name
               ? static_cast<LexExtension>(begin)
               : LexExtension::COUNT;
}

/**
 * @brief Changes a feature and propagates aliases without allocating names or containers.
 * @param extension Fixed feature identity; COUNT is ignored.
 * @param enabled Desired feature state.
 */
void LexExtensionSet::Set(LexExtension extension, bool enabled) noexcept {
    Assign(extension, enabled);
    switch (extension) {
    case LexExtension::GL_ANDROID_EXTENSION_PACK_ES31A:
        Set(LexExtension::GL_EXT_GPU_SHADER5, enabled);
        Set(LexExtension::GL_EXT_TESSELLATION_SHADER, enabled);
        Set(LexExtension::GL_EXT_TEXTURE_BUFFER, enabled);
        Set(LexExtension::GL_EXT_TEXTURE_CUBE_MAP_ARRAY, enabled);
        Set(LexExtension::GL_OES_SHADER_MULTISAMPLE_INTERPOLATION, enabled);
        Set(LexExtension::GL_OES_TEXTURE_STORAGE_MULTISAMPLE_2D_ARRAY, enabled);
        break;
    case LexExtension::GL_NV_INTEGER_COOPERATIVE_MATRIX:
        Set(LexExtension::GL_NV_COOPERATIVE_MATRIX, enabled);
        break;
    case LexExtension::GL_NV_COOPERATIVE_MATRIX2:
        Set(LexExtension::GL_KHR_COOPERATIVE_MATRIX, enabled);
        break;
    case LexExtension::GL_EXT_SHADER_SUBGROUP_EXTENDED_TYPES_INT8:
        Set(LexExtension::GL_EXT_SHADER_EXPLICIT_ARITHMETIC_TYPES_INT8, enabled);
        break;
    case LexExtension::GL_EXT_SHADER_SUBGROUP_EXTENDED_TYPES_INT16:
        Set(LexExtension::GL_EXT_SHADER_EXPLICIT_ARITHMETIC_TYPES_INT16, enabled);
        break;
    case LexExtension::GL_EXT_SHADER_SUBGROUP_EXTENDED_TYPES_INT64:
        Set(LexExtension::GL_EXT_SHADER_EXPLICIT_ARITHMETIC_TYPES_INT64, enabled);
        break;
    case LexExtension::GL_EXT_SHADER_SUBGROUP_EXTENDED_TYPES_FLOAT16:
        Set(LexExtension::GL_EXT_SHADER_EXPLICIT_ARITHMETIC_TYPES_FLOAT16, enabled);
        break;

    default: break;
    }
}

/**
 * @brief Restores an individual captured bit without changing dependent feature states.
 * @param extension Feature identity; COUNT is ignored.
 * @param enabled Exact state for this identity.
 */
void LexExtensionSet::Assign(LexExtension extension, bool enabled) noexcept {
    const auto index = static_cast<unsigned>(extension);
    if (index >= static_cast<unsigned>(LexExtension::COUNT)) {
        return;
    }
    const auto mask = std::uint64_t{1} << (index % 64);
    if (enabled) {
        bits_[index / 64] |= mask;
    } else {
        bits_[index / 64] &= ~mask;
    }
}

/**
 * @brief Sets every known lexical extension bit and leaves unused bits zero.
 * @param enabled Whether to activate all features or reset them all.
 */
void LexExtensionSet::SetAll(bool enabled) noexcept {
    bits_[0] = enabled ? UINT64_MAX : 0;
    bits_[1] =
        enabled ? ((std::uint64_t{1} << (static_cast<unsigned>(LexExtension::COUNT) - 64)) - 1) : 0;
}
}
