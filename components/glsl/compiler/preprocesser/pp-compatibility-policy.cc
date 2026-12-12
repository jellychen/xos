/**
 * @file pp-compatibility-policy.cc
 * @brief Provides immutable pinned capability metadata without linking glslang.
 */

#include "pp-compatibility-policy.h"
#include "pp-capability-rule.h"
#include "pp-parse-context.h"
#include <algorithm>
#include <iterator>

namespace GLSL {
namespace {

/**
 * @brief Sorted names recognized by the pinned upstream extension registry.
 */
constexpr std::string_view kCapabilities[] = {
    "GL_3DL_array_objects",
    "GL_AMD_gcn_shader",
    "GL_AMD_gpu_shader_half_float",
    "GL_AMD_gpu_shader_half_float_fetch",
    "GL_AMD_gpu_shader_int16",
    "GL_AMD_shader_ballot",
    "GL_AMD_shader_early_and_late_fragment_tests",
    "GL_AMD_shader_explicit_vertex_parameter",
    "GL_AMD_shader_fragment_mask",
    "GL_AMD_shader_image_load_store_lod",
    "GL_AMD_shader_trinary_minmax",
    "GL_AMD_texture_gather_bias_lod",
    "GL_ANDROID_extension_pack_es31a",
    "GL_ARB_bindless_texture",
    "GL_ARB_compute_shader",
    "GL_ARB_cull_distance",
    "GL_ARB_derivative_control",
    "GL_ARB_draw_instanced",
    "GL_ARB_enhanced_layouts",
    "GL_ARB_explicit_attrib_location",
    "GL_ARB_explicit_uniform_location",
    "GL_ARB_fragment_coord_conventions",
    "GL_ARB_fragment_shader_interlock",
    "GL_ARB_gpu_shader5",
    "GL_ARB_gpu_shader_fp64",
    "GL_ARB_gpu_shader_int64",
    "GL_ARB_post_depth_coverage",
    "GL_ARB_sample_shading",
    "GL_ARB_separate_shader_objects",
    "GL_ARB_shader_atomic_counter_ops",
    "GL_ARB_shader_atomic_counters",
    "GL_ARB_shader_ballot",
    "GL_ARB_shader_bit_encoding",
    "GL_ARB_shader_clock",
    "GL_ARB_shader_draw_parameters",
    "GL_ARB_shader_group_vote",
    "GL_ARB_shader_image_load_store",
    "GL_ARB_shader_image_size",
    "GL_ARB_shader_stencil_export",
    "GL_ARB_shader_storage_buffer_object",
    "GL_ARB_shader_texture_image_samples",
    "GL_ARB_shader_texture_lod",
    "GL_ARB_shader_viewport_layer_array",
    "GL_ARB_shading_language_420pack",
    "GL_ARB_shading_language_include",
    "GL_ARB_shading_language_packing",
    "GL_ARB_sparse_texture2",
    "GL_ARB_sparse_texture_clamp",
    "GL_ARB_tessellation_shader",
    "GL_ARB_texture_cube_map_array",
    "GL_ARB_texture_gather",
    "GL_ARB_texture_multisample",
    "GL_ARB_texture_query_lod",
    "GL_ARB_texture_rectangle",
    "GL_ARB_uniform_buffer_object",
    "GL_ARB_vertex_attrib_64bit",
    "GL_ARB_viewport_array",
    "GL_ARM_shader_core_builtins",
    "GL_ARM_tensors",
    "GL_EXT_YUV_target",
    "GL_EXT_bfloat16",
    "GL_EXT_blend_func_extended",
    "GL_EXT_buffer_reference",
    "GL_EXT_buffer_reference2",
    "GL_EXT_buffer_reference_uvec2",
    "GL_EXT_control_flow_attributes",
    "GL_EXT_control_flow_attributes2",
    "GL_EXT_debug_printf",
    "GL_EXT_demote_to_helper_invocation",
    "GL_EXT_device_group",
    "GL_EXT_draw_instanced",
    "GL_EXT_expect_assume",
    "GL_EXT_float_e4m3",
    "GL_EXT_float_e5m2",
    "GL_EXT_frag_depth",
    "GL_EXT_fragment_invocation_density",
    "GL_EXT_fragment_shader_barycentric",
    "GL_EXT_fragment_shading_rate",
    "GL_EXT_geometry_point_size",
    "GL_EXT_geometry_shader",
    "GL_EXT_gpu_shader5",
    "GL_EXT_integer_dot_product",
    "GL_EXT_maximal_reconvergence",
    "GL_EXT_mesh_shader",
    "GL_EXT_multiview",
    "GL_EXT_nontemporal_keyword",
    "GL_EXT_nonuniform_qualifier",
    "GL_EXT_null_initializer",
    "GL_EXT_opacity_micromap",
    "GL_EXT_post_depth_coverage",
    "GL_EXT_primitive_bounding_box",
    "GL_EXT_ray_cull_mask",
    "GL_EXT_ray_flags_primitive_culling",
    "GL_EXT_ray_query",
    "GL_EXT_ray_tracing",
    "GL_EXT_ray_tracing_position_fetch",
    "GL_EXT_samplerless_texture_functions",
    "GL_EXT_scalar_block_layout",
    "GL_EXT_shader_16bit_storage",
    "GL_EXT_shader_8bit_storage",
    "GL_EXT_shader_atomic_float",
    "GL_EXT_shader_atomic_float2",
    "GL_EXT_shader_atomic_int64",
    "GL_EXT_shader_explicit_arithmetic_types",
    "GL_EXT_shader_explicit_arithmetic_types_float16",
    "GL_EXT_shader_explicit_arithmetic_types_float32",
    "GL_EXT_shader_explicit_arithmetic_types_float64",
    "GL_EXT_shader_explicit_arithmetic_types_int16",
    "GL_EXT_shader_explicit_arithmetic_types_int32",
    "GL_EXT_shader_explicit_arithmetic_types_int64",
    "GL_EXT_shader_explicit_arithmetic_types_int8",
    "GL_EXT_shader_image_int64",
    "GL_EXT_shader_image_load_formatted",
    "GL_EXT_shader_implicit_conversions",
    "GL_EXT_shader_integer_mix",
    "GL_EXT_shader_io_blocks",
    "GL_EXT_shader_non_constant_global_initializers",
    "GL_EXT_shader_quad_control",
    "GL_EXT_shader_realtime_clock",
    "GL_EXT_shader_subgroup_extended_types_float16",
    "GL_EXT_shader_subgroup_extended_types_int16",
    "GL_EXT_shader_subgroup_extended_types_int64",
    "GL_EXT_shader_subgroup_extended_types_int8",
    "GL_EXT_shader_texture_lod",
    "GL_EXT_shader_tile_image",
    "GL_EXT_shadow_samplers",
    "GL_EXT_shared_memory_block",
    "GL_EXT_spec_constant_composites",
    "GL_EXT_spirv_intrinsics",
    "GL_EXT_subgroup_uniform_control_flow",
    "GL_EXT_terminate_invocation",
    "GL_EXT_tessellation_point_size",
    "GL_EXT_tessellation_shader",
    "GL_EXT_texture_array",
    "GL_EXT_texture_buffer",
    "GL_EXT_texture_cube_map_array",
    "GL_EXT_texture_offset_non_const",
    "GL_EXT_texture_shadow_lod",
    "GL_GOOGLE_cpp_style_line_directive",
    "GL_GOOGLE_include_directive",
    "GL_INTEL_shader_integer_functions2",
    "GL_KHR_blend_equation_advanced",
    "GL_KHR_cooperative_matrix",
    "GL_KHR_memory_scope_semantics",
    "GL_KHR_shader_subgroup_arithmetic",
    "GL_KHR_shader_subgroup_ballot",
    "GL_KHR_shader_subgroup_basic",
    "GL_KHR_shader_subgroup_clustered",
    "GL_KHR_shader_subgroup_quad",
    "GL_KHR_shader_subgroup_rotate",
    "GL_KHR_shader_subgroup_shuffle",
    "GL_KHR_shader_subgroup_shuffle_relative",
    "GL_KHR_shader_subgroup_vote",
    "GL_NVX_multiview_per_view_attributes",
    "GL_NV_cluster_acceleration_structure",
    "GL_NV_compute_shader_derivatives",
    "GL_NV_conservative_raster_underestimation",
    "GL_NV_cooperative_matrix",
    "GL_NV_cooperative_matrix2",
    "GL_NV_cooperative_vector",
    "GL_NV_displacement_micromap",
    "GL_NV_fragment_shader_barycentric",
    "GL_NV_geometry_shader_passthrough",
    "GL_NV_gpu_shader5",
    "GL_NV_integer_cooperative_matrix",
    "GL_NV_linear_swept_spheres",
    "GL_NV_mesh_shader",
    "GL_NV_ray_tracing",
    "GL_NV_ray_tracing_motion_blur",
    "GL_NV_sample_mask_override_coverage",
    "GL_NV_shader_atomic_fp16_vector",
    "GL_NV_shader_atomic_int64",
    "GL_NV_shader_invocation_reorder",
    "GL_NV_shader_noperspective_interpolation",
    "GL_NV_shader_sm_builtins",
    "GL_NV_shader_subgroup_partitioned",
    "GL_NV_shader_texture_footprint",
    "GL_NV_shading_rate_image",
    "GL_NV_stereo_view_rendering",
    "GL_NV_viewport_array2",
    "GL_OES_EGL_image_external",
    "GL_OES_EGL_image_external_essl3",
    "GL_OES_geometry_point_size",
    "GL_OES_geometry_shader",
    "GL_OES_gpu_shader5",
    "GL_OES_primitive_bounding_box",
    "GL_OES_sample_variables",
    "GL_OES_shader_image_atomic",
    "GL_OES_shader_io_blocks",
    "GL_OES_shader_multisample_interpolation",
    "GL_OES_standard_derivatives",
    "GL_OES_tessellation_point_size",
    "GL_OES_tessellation_shader",
    "GL_OES_texture_3D",
    "GL_OES_texture_buffer",
    "GL_OES_texture_cube_map_array",
    "GL_OES_texture_storage_multisample_2d_array",
    "GL_OVR_multiview",
    "GL_OVR_multiview2",
    "GL_QCOM_cooperative_matrix_conversion",
    "GL_QCOM_image_processing",
    "GL_QCOM_image_processing2",
    "GL_QCOM_tile_shading",
};

/**
 * @brief Macro spelling, desktop-version mask and ESSL-version mask share one aligned row.
 */
constexpr PpCapabilityRule kMacroRules[] = {
    {                              "GL_AMD_gcn_shader", 8191,  0},
    {                   "GL_AMD_gpu_shader_half_float", 8191,  0},
    {             "GL_AMD_gpu_shader_half_float_fetch", 8191,  0},
    {                        "GL_AMD_gpu_shader_int16", 8191,  0},
    {                           "GL_AMD_shader_ballot", 8191,  0},
    {        "GL_AMD_shader_explicit_vertex_parameter", 8191,  0},
    {                    "GL_AMD_shader_fragment_mask", 8191,  0},
    {             "GL_AMD_shader_image_load_store_lod", 8191,  0},
    {                   "GL_AMD_shader_trinary_minmax", 8191,  0},
    {                 "GL_AMD_texture_gather_bias_lod", 8191,  0},
    {                "GL_ANDROID_extension_pack_es31a",    0, 15},
    {                        "GL_ARB_bindless_texture", 8191,  0},
    {                          "GL_ARB_compute_shader", 8191,  0},
    {                      "GL_ARB_derivative_control", 8191,  0},
    {                          "GL_ARB_draw_instanced", 8191,  0},
    {                        "GL_ARB_enhanced_layouts", 8191,  0},
    {                "GL_ARB_explicit_attrib_location", 8191,  0},
    {               "GL_ARB_explicit_uniform_location", 8191,  0},
    {              "GL_ARB_fragment_coord_conventions", 8191,  0},
    {               "GL_ARB_fragment_shader_interlock", 8191,  0},
    {                             "GL_ARB_gpu_shader5", 8191,  0},
    {                         "GL_ARB_gpu_shader_fp64", 8191,  0},
    {                        "GL_ARB_gpu_shader_int64", 8191,  0},
    {                     "GL_ARB_post_depth_coverage", 8191,  0},
    {                          "GL_ARB_sample_shading", 8191,  0},
    {                 "GL_ARB_separate_shader_objects", 8191,  0},
    {                  "GL_ARB_shader_atomic_counters", 8191,  0},
    {                           "GL_ARB_shader_ballot", 8191,  0},
    {                     "GL_ARB_shader_bit_encoding", 8191,  0},
    {                  "GL_ARB_shader_draw_parameters", 8191,  0},
    {                       "GL_ARB_shader_group_vote", 8191,  0},
    {                 "GL_ARB_shader_image_load_store", 8191,  0},
    {                       "GL_ARB_shader_image_size", 8191,  0},
    {                   "GL_ARB_shader_stencil_export", 8191,  0},
    {            "GL_ARB_shader_storage_buffer_object", 8191,  0},
    {            "GL_ARB_shader_texture_image_samples", 8191,  0},
    {                      "GL_ARB_shader_texture_lod", 8191,  0},
    {                "GL_ARB_shading_language_420pack", 8191,  0},
    {                "GL_ARB_shading_language_packing", 8191,  0},
    {                         "GL_ARB_sparse_texture2", 8191,  0},
    {                    "GL_ARB_sparse_texture_clamp", 8191,  0},
    {                     "GL_ARB_tessellation_shader", 8191,  0},
    {                  "GL_ARB_texture_cube_map_array", 8191,  0},
    {                          "GL_ARB_texture_gather", 8191,  0},
    {                     "GL_ARB_texture_multisample", 8191,  0},
    {                       "GL_ARB_texture_query_lod", 8191,  0},
    {                       "GL_ARB_texture_rectangle", 8191,  0},
    {                   "GL_ARB_uniform_buffer_object", 8191,  0},
    {                     "GL_ARB_vertex_attrib_64bit", 8191,  0},
    {                          "GL_ARB_viewport_array", 8191,  0},
    {                              "GL_EXT_YUV_target",    0, 15},
    {                                "GL_EXT_bfloat16", 8191,  0},
    {                     "GL_EXT_blend_func_extended",    0, 15},
    {                        "GL_EXT_buffer_reference", 8191,  0},
    {                       "GL_EXT_buffer_reference2", 8191,  0},
    {                  "GL_EXT_buffer_reference_uvec2", 8191,  0},
    {                 "GL_EXT_control_flow_attributes", 8191,  0},
    {                "GL_EXT_control_flow_attributes2", 8191,  0},
    {                            "GL_EXT_debug_printf", 8191,  0},
    {             "GL_EXT_demote_to_helper_invocation", 8191,  0},
    {                            "GL_EXT_device_group", 8184, 12},
    {                              "GL_EXT_float_e4m3", 8191,  0},
    {                              "GL_EXT_float_e5m2", 8191,  0},
    {                              "GL_EXT_frag_depth",    0, 15},
    {             "GL_EXT_fragment_invocation_density", 8191,  0},
    {             "GL_EXT_fragment_shader_barycentric", 8191,  0},
    {                   "GL_EXT_fragment_shading_rate", 8191, 15},
    {                     "GL_EXT_geometry_point_size",    0, 15},
    {                         "GL_EXT_geometry_shader",    0, 15},
    {                             "GL_EXT_gpu_shader5",    0, 15},
    {                     "GL_EXT_integer_dot_product", 8191,  0},
    {                   "GL_EXT_maximal_reconvergence", 8184, 12},
    {                             "GL_EXT_mesh_shader", 8191,  0},
    {                               "GL_EXT_multiview", 8184, 12},
    {                    "GL_EXT_nonuniform_qualifier", 8191,  0},
    {                        "GL_EXT_null_initializer", 8184, 12},
    {                     "GL_EXT_post_depth_coverage", 8191,  0},
    {                  "GL_EXT_primitive_bounding_box",    0, 15},
    {                           "GL_EXT_ray_cull_mask", 8191,  0},
    {             "GL_EXT_ray_flags_primitive_culling", 8191,  0},
    {                               "GL_EXT_ray_query", 8191,  0},
    {                             "GL_EXT_ray_tracing", 8191,  0},
    {              "GL_EXT_ray_tracing_position_fetch", 8191,  0},
    {           "GL_EXT_samplerless_texture_functions", 8191,  0},
    {                     "GL_EXT_scalar_block_layout", 8191,  0},
    {                    "GL_EXT_shader_16bit_storage", 8191,  0},
    {                     "GL_EXT_shader_8bit_storage", 8191,  0},
    {                     "GL_EXT_shader_atomic_float", 8191,  0},
    {                    "GL_EXT_shader_atomic_float2", 8191,  0},
    {                     "GL_EXT_shader_atomic_int64", 8191,  0},
    {        "GL_EXT_shader_explicit_arithmetic_types", 8191,  0},
    {"GL_EXT_shader_explicit_arithmetic_types_float16", 8191,  0},
    {"GL_EXT_shader_explicit_arithmetic_types_float32", 8191,  0},
    {"GL_EXT_shader_explicit_arithmetic_types_float64", 8191,  0},
    {  "GL_EXT_shader_explicit_arithmetic_types_int16", 8191,  0},
    {  "GL_EXT_shader_explicit_arithmetic_types_int32", 8191,  0},
    {  "GL_EXT_shader_explicit_arithmetic_types_int64", 8191,  0},
    {   "GL_EXT_shader_explicit_arithmetic_types_int8", 8191,  0},
    {                      "GL_EXT_shader_image_int64", 8191,  0},
    {             "GL_EXT_shader_image_load_formatted", 8191,  0},
    {             "GL_EXT_shader_implicit_conversions",    0, 15},
    {                      "GL_EXT_shader_integer_mix", 8191, 15},
    {                        "GL_EXT_shader_io_blocks",    0, 15},
    { "GL_EXT_shader_non_constant_global_initializers", 8191, 15},
    {                     "GL_EXT_shader_quad_control", 8191,  0},
    {                   "GL_EXT_shader_realtime_clock", 8191,  0},
    {  "GL_EXT_shader_subgroup_extended_types_float16", 8191,  0},
    {    "GL_EXT_shader_subgroup_extended_types_int16", 8191,  0},
    {    "GL_EXT_shader_subgroup_extended_types_int64", 8191,  0},
    {     "GL_EXT_shader_subgroup_extended_types_int8", 8191,  0},
    {                      "GL_EXT_shader_texture_lod",    0, 15},
    {                         "GL_EXT_shadow_samplers",    0, 15},
    {                     "GL_EXT_shared_memory_block", 8191,  0},
    {                "GL_EXT_spec_constant_composites", 8191,  0},
    {                        "GL_EXT_spirv_intrinsics", 8191,  0},
    {           "GL_EXT_subgroup_uniform_control_flow", 8184, 12},
    {                    "GL_EXT_terminate_invocation", 8191, 15},
    {                 "GL_EXT_tessellation_point_size",    0, 15},
    {                     "GL_EXT_tessellation_shader",    0, 15},
    {                           "GL_EXT_texture_array", 8191,  0},
    {                          "GL_EXT_texture_buffer",    0, 15},
    {                  "GL_EXT_texture_cube_map_array",    0, 15},
    {                "GL_EXT_texture_offset_non_const", 8188, 14},
    {             "GL_INTEL_shader_integer_functions2", 8191,  0},
    {                 "GL_KHR_blend_equation_advanced", 8191, 15},
    {                      "GL_KHR_cooperative_matrix", 8191,  0},
    {              "GL_KHR_shader_subgroup_arithmetic", 8191,  0},
    {                  "GL_KHR_shader_subgroup_ballot", 8191,  0},
    {                   "GL_KHR_shader_subgroup_basic", 8191,  0},
    {               "GL_KHR_shader_subgroup_clustered", 8191,  0},
    {                    "GL_KHR_shader_subgroup_quad", 8191,  0},
    {                 "GL_KHR_shader_subgroup_shuffle", 8191,  0},
    {        "GL_KHR_shader_subgroup_shuffle_relative", 8191,  0},
    {                    "GL_KHR_shader_subgroup_vote", 8191,  0},
    {               "GL_NV_compute_shader_derivatives", 8191,  0},
    {      "GL_NV_conservative_raster_underestimation", 8191,  0},
    {                       "GL_NV_cooperative_matrix", 8191,  0},
    {                      "GL_NV_cooperative_matrix2", 8191,  0},
    {              "GL_NV_fragment_shader_barycentric", 8191,  0},
    {              "GL_NV_geometry_shader_passthrough", 8191,  0},
    {                              "GL_NV_gpu_shader5", 8191,  0},
    {               "GL_NV_integer_cooperative_matrix", 8191,  0},
    {                              "GL_NV_mesh_shader", 8191,  0},
    {                              "GL_NV_ray_tracing", 8191,  0},
    {                  "GL_NV_ray_tracing_motion_blur", 8191,  0},
    {            "GL_NV_sample_mask_override_coverage", 8191,  0},
    {                      "GL_NV_shader_atomic_int64", 8191,  0},
    {                "GL_NV_shader_invocation_reorder", 8191,  0},
    {       "GL_NV_shader_noperspective_interpolation",    0, 14},
    {                       "GL_NV_shader_sm_builtins", 8184, 12},
    {              "GL_NV_shader_subgroup_partitioned", 8191,  0},
    {                 "GL_NV_shader_texture_footprint", 8191,  0},
    {                       "GL_NV_shading_rate_image", 8191,  0},
    {                          "GL_NV_viewport_array2", 8191,  0},
    {                      "GL_OES_EGL_image_external",    0, 15},
    {                "GL_OES_EGL_image_external_essl3",    0, 15},
    {                     "GL_OES_geometry_point_size",    0, 15},
    {                         "GL_OES_geometry_shader",    0, 15},
    {                             "GL_OES_gpu_shader5",    0, 15},
    {                  "GL_OES_primitive_bounding_box",    0, 15},
    {                        "GL_OES_sample_variables",    0, 15},
    {                     "GL_OES_shader_image_atomic",    0, 15},
    {                        "GL_OES_shader_io_blocks",    0, 15},
    {        "GL_OES_shader_multisample_interpolation",    0, 15},
    {                    "GL_OES_standard_derivatives",    0, 15},
    {                 "GL_OES_tessellation_point_size",    0, 15},
    {                     "GL_OES_tessellation_shader",    0, 15},
    {                              "GL_OES_texture_3D",    0, 15},
    {                          "GL_OES_texture_buffer",    0, 15},
    {                  "GL_OES_texture_cube_map_array",    0, 15},
    {    "GL_OES_texture_storage_multisample_2d_array",    0, 15},
    {                               "GL_OVR_multiview", 8160, 14},
    {                              "GL_OVR_multiview2", 8160, 14},
    {          "GL_QCOM_cooperative_matrix_conversion", 8191, 15},
    {                       "GL_QCOM_image_processing", 8191, 15},
    {                      "GL_QCOM_image_processing2", 8191, 15},
    {                           "GL_QCOM_tile_shading", 8191, 15},
};

/**
 * @brief Maps a language version to the corresponding predefine rule bit.
 * @param version Effective numeric language version.
 * @param es Whether to select the ESSL version list.
 * @return Version bit, or zero for an unrecognized version.
 */
unsigned PpPredefineVersionBit(int version, bool es) noexcept {
    constexpr int desktop[]  = {110, 120, 130, 140, 150, 330, 400, 410, 420, 430, 440, 450, 460};
    constexpr int embedded[] = {100, 300, 310, 320};
    const int*    begin      = es ? embedded : desktop;
    const int*    end        = es ? std::end(embedded) : std::end(desktop);
    const auto*   match      = std::find(begin, end, version);
    return match == end ? 0 : 1u << (match - begin);
}
}

/**
 * @brief Counts immutable reference capability names.
 * @return Number of supported extension identities.
 */
std::size_t PpGlslangExtensionCount() noexcept {
    return sizeof(kCapabilities) / sizeof(kCapabilities[0]);
}

/**
 * @brief Borrows one statically retained capability spelling.
 * @param index Capability index.
 * @return Immutable name or empty for an invalid index.
 */
std::string_view PpGlslangExtensionName(std::size_t index) noexcept {
    return index < PpGlslangExtensionCount() ? kCapabilities[index] : std::string_view{};
}

/**
 * @brief Finds a reference-supported extension with binary search.
 * @param name Case-sensitive extension spelling.
 * @return Whether the identity is present.
 */
bool PpGlslangExtensionSupported(std::string_view name) noexcept {
    std::size_t begin = 0, end = PpGlslangExtensionCount();
    while (begin < end) {
        const auto middle = begin + (end - begin) / 2;
        if (kCapabilities[middle] < name) {
            begin = middle + 1;
        } else {
            end = middle;
        }
    }

    return begin < PpGlslangExtensionCount() && kCapabilities[begin] == name;
}

/**
 * @brief Appends matching version masks with a single bounded preamble reservation.
 * @param preamble Existing owned setup text.
 * @param version Effective numeric language version.
 * @param es Whether to select the ESSL masks.
 */
void PpAppendGlslangPredefines(TString& preamble, int version, bool es) {
    const auto mask = PpPredefineVersionBit(version, es);
    if (!mask) {
        return;
    }
    preamble.reserve(preamble.size() + 8192);
    for (const auto& rule : kMacroRules) {
        const auto versions = es ? rule.essl_mask_ : rule.desktop_mask_;
        if (versions & mask) {
            preamble += "#define ";
            preamble += rule.name_;
            preamble += " 1\n";
        }
    }
}

/**
 * @brief Finds an initial extension definition by spelling and language version.
 * @param name Exact macro name.
 * @param version Effective initial GLSL or ESSL version.
 * @param es Whether to select ESSL rules.
 * @return Whether the extension macro is initially defined with value 1.
 */
bool PpGlslangPredefinedMacro(std::string_view name, int version, bool es) noexcept {
    const auto* rule = std::lower_bound(
        std::begin(kMacroRules),
        std::end(kMacroRules),
        name,
        [](const PpCapabilityRule& entry, std::string_view spelling) {
            return entry.name_ < spelling;
        });
    if (rule == std::end(kMacroRules) || rule->name_ != name) {
        return false;
    }
    const auto versions = es ? rule->essl_mask_ : rule->desktop_mask_;
    return (versions & PpPredefineVersionBit(version, es)) != 0;
}

/**
 * @brief Applies only specified transitive behaviors without allocating a capability registry.
 * @param context Current request receiving dependent behavior changes.
 * @param line Parent directive line.
 * @param name Case-sensitive parent extension name.
 * @param behavior Validated parent behavior applied to dependencies.
 */
void PpPropagateCompatibilityExtensions(
    TParseContextBase& context,
    int                line,
    std::string_view   name,
    const char*        behavior) {
    if (name == "GL_ANDROID_extension_pack_es31a") {
        context.UpdateExtensionBehavior(line, "GL_KHR_blend_equation_advanced", behavior);
        context.UpdateExtensionBehavior(line, "GL_OES_sample_variables", behavior);
        context.UpdateExtensionBehavior(line, "GL_OES_shader_image_atomic", behavior);
        context.UpdateExtensionBehavior(line, "GL_OES_shader_multisample_interpolation", behavior);
        context.UpdateExtensionBehavior(
            line, "GL_OES_texture_storage_multisample_2d_array", behavior);
        context.UpdateExtensionBehavior(line, "GL_EXT_geometry_shader", behavior);
        context.UpdateExtensionBehavior(line, "GL_EXT_gpu_shader5", behavior);
        context.UpdateExtensionBehavior(line, "GL_EXT_primitive_bounding_box", behavior);
        context.UpdateExtensionBehavior(line, "GL_EXT_shader_io_blocks", behavior);
        context.UpdateExtensionBehavior(line, "GL_EXT_tessellation_shader", behavior);
        context.UpdateExtensionBehavior(line, "GL_EXT_texture_buffer", behavior);
        context.UpdateExtensionBehavior(line, "GL_EXT_texture_cube_map_array", behavior);
        return;
    }

    if (name == "GL_EXT_geometry_shader") {
        context.UpdateExtensionBehavior(line, "GL_EXT_shader_io_blocks", behavior);
        return;
    }

    if (name == "GL_OES_geometry_shader") {
        context.UpdateExtensionBehavior(line, "GL_OES_shader_io_blocks", behavior);
        return;
    }

    if (name == "GL_EXT_tessellation_shader") {
        context.UpdateExtensionBehavior(line, "GL_EXT_shader_io_blocks", behavior);
        return;
    }

    if (name == "GL_OES_tessellation_shader") {
        context.UpdateExtensionBehavior(line, "GL_OES_shader_io_blocks", behavior);
        return;
    }

    if (name == "GL_GOOGLE_include_directive") {
        context.UpdateExtensionBehavior(line, "GL_GOOGLE_cpp_style_line_directive", behavior);
        return;
    }

    if (name == "GL_ARB_shading_language_include") {
        context.UpdateExtensionBehavior(line, "GL_GOOGLE_cpp_style_line_directive", behavior);
        return;
    }

    if (name == "GL_KHR_shader_subgroup_vote") {
        context.UpdateExtensionBehavior(line, "GL_KHR_shader_subgroup_basic", behavior);
        return;
    }

    if (name == "GL_KHR_shader_subgroup_arithmetic") {
        context.UpdateExtensionBehavior(line, "GL_KHR_shader_subgroup_basic", behavior);
        return;
    }

    if (name == "GL_KHR_shader_subgroup_ballot") {
        context.UpdateExtensionBehavior(line, "GL_KHR_shader_subgroup_basic", behavior);
        return;
    }

    if (name == "GL_KHR_shader_subgroup_shuffle") {
        context.UpdateExtensionBehavior(line, "GL_KHR_shader_subgroup_basic", behavior);
        return;
    }

    if (name == "GL_KHR_shader_subgroup_shuffle_relative") {
        context.UpdateExtensionBehavior(line, "GL_KHR_shader_subgroup_basic", behavior);
        return;
    }

    if (name == "GL_KHR_shader_subgroup_clustered") {
        context.UpdateExtensionBehavior(line, "GL_KHR_shader_subgroup_basic", behavior);
        return;
    }

    if (name == "GL_KHR_shader_subgroup_quad") {
        context.UpdateExtensionBehavior(line, "GL_KHR_shader_subgroup_basic", behavior);
        return;
    }

    if (name == "GL_NV_shader_subgroup_partitioned") {
        context.UpdateExtensionBehavior(line, "GL_KHR_shader_subgroup_basic", behavior);
        return;
    }

    if (name == "GL_EXT_buffer_reference2") {
        context.UpdateExtensionBehavior(line, "GL_EXT_buffer_reference", behavior);
        return;
    }

    if (name == "GL_EXT_buffer_reference_uvec2") {
        context.UpdateExtensionBehavior(line, "GL_EXT_buffer_reference", behavior);
        return;
    }

    if (name == "GL_NV_integer_cooperative_matrix") {
        context.UpdateExtensionBehavior(line, "GL_NV_cooperative_matrix", behavior);
        return;
    }

    if (name == "GL_NV_cooperative_matrix2") {
        context.UpdateExtensionBehavior(line, "GL_KHR_cooperative_matrix", behavior);
        return;
    }

    if (name == "GL_EXT_shader_subgroup_extended_types_int8") {
        context.UpdateExtensionBehavior(
            line, "GL_EXT_shader_explicit_arithmetic_types_int8", behavior);
        return;
    }

    if (name == "GL_EXT_shader_subgroup_extended_types_int16") {
        context.UpdateExtensionBehavior(
            line, "GL_EXT_shader_explicit_arithmetic_types_int16", behavior);
        return;
    }

    if (name == "GL_EXT_shader_subgroup_extended_types_int64") {
        context.UpdateExtensionBehavior(
            line, "GL_EXT_shader_explicit_arithmetic_types_int64", behavior);
        return;
    }

    if (name == "GL_EXT_shader_subgroup_extended_types_float16") {
        context.UpdateExtensionBehavior(
            line, "GL_EXT_shader_explicit_arithmetic_types_float16", behavior);
        return;
    }
}
}
