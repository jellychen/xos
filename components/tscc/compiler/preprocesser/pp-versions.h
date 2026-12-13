/**
 * @file pp-versions.h
 * @brief GLSL language profiles and retained target-version metadata.
 */

#ifndef TSCC_PP_VERSIONS_H
#define TSCC_PP_VERSIONS_H

#include "pp-extensions.h"
#include "pp-strings.h"

/**
 * @brief Marks the final enum entry while preserving its token spelling.
 *
 * @param x Enumerator identifier emitted unchanged by this compatibility macro.
 */
#define LAST_ELEMENT_MARKER(x) x

/**
 * @brief Language profile bitmask values.
 */
typedef enum : unsigned {
    /**
     * @brief Invalid or unrecognized language profile.
     */
    E_BAD_PROFILE = 0,

    /**
     * @brief Desktop mode without an explicit core or compatibility profile.
     */
    E_NO_PROFILE = (1 << 0),

    /**
     * @brief Desktop core language profile.
     */
    E_CORE_PROFILE = (1 << 1),

    /**
     * @brief Desktop compatibility language profile.
     */
    E_COMPATIBILITY_PROFILE = (1 << 2),

    /**
     * @brief OpenGL ES shading language profile.
     */
    E_ES_PROFILE = (1 << 3),

    /**
     * @brief Final marker for the profile enumeration.
     */
    LAST_ELEMENT_MARKER(E_PROFILE_COUNT),
} EProfile;

namespace XOS::TSCC::PP {

/**
 * @brief Returns the printable name of a GLSL language profile.
 *
 * @param profile GLSL language profile used for version and feature checks.
 * @return Static profile-name text; the caller must not free or modify it.
 */
inline const char* ProfileName(EProfile profile) {
    switch (profile) {
    case E_NO_PROFILE:            return Text::kNone;
    case E_CORE_PROFILE:          return Text::kCore;
    case E_COMPATIBILITY_PROFILE: return Text::kCompatibility;
    case E_ES_PROFILE:            return Text::kEs;
    default:                      return Text::kUnknownProfile;
    }
}

/**
 * @brief Stores upstream target-version metadata; standalone preprocessing does not emit SPIR-V.
 */
struct SpvVersion {
    /**
     * @brief Clears retained target-version metadata; no SPIR-V target is selected.
     */
    SpvVersion() : spv_(0), vulkan_glsl_(0), vulkan_(0), open_gl_(0), vulkan_relaxed_(false) {
    }

    /**
     * @brief Upstream SPIR-V target version metadata; zero leaves the target disabled.
     */
    unsigned int spv_;

    /**
     * @brief Upstream Vulkan GLSL semantic-version metadata; zero disables that rule set.
     */
    int vulkan_glsl_;

    /**
     * @brief Upstream Vulkan environment-version metadata; zero disables that target.
     */
    int vulkan_;

    /**
     * @brief Upstream OpenGL SPIR-V semantic-version metadata; zero disables that rule set.
     */
    int open_gl_;

    /**
     * @brief Upstream flag for relaxed Vulkan GLSL rules; unused by standalone preprocessing.
     */
    bool vulkan_relaxed_;
};

/**
 * @brief Extension behavior policies retained for directive processing.
 */
typedef enum {
    /**
     * @brief No behavior directive has been specified for this extension.
     */
    E_BH_MISSING = 0,

    /**
     * @brief Require support for the extension; absence is an error.
     */
    E_BH_REQUIRE,

    /**
     * @brief Enable the extension when supported.
     */
    E_BH_ENABLE,

    /**
     * @brief Enable the extension and warn when it is used.
     */
    E_BH_WARN,

    /**
     * @brief Disable use of the extension.
     */
    E_BH_DISABLE,

    /**
     * @brief Retained policy for partially disabled upstream extension functionality.
     */
    E_BH_DISABLE_PARTIAL
} TExtensionBehavior;

/**
 * @brief Canonical extension-name strings used for directive recognition and feature checks. These
 * static strings are borrowed and must never be freed or modified.
 */
const char* const E_GL_OES_texture_3D               = Extension::kOesTexture3d;
const char* const E_GL_OES_standard_derivatives     = Extension::kOesStandardDerivatives;
const char* const E_GL_EXT_frag_depth               = Extension::kExtFragDepth;
const char* const E_GL_OES_EGL_image_external       = Extension::kOesEglImageExternal;
const char* const E_GL_OES_EGL_image_external_essl3 = Extension::kOesEglImageExternalEssl3;
const char* const E_GL_EXT_YUV_target               = Extension::kExtYuvTarget;
const char* const E_GL_EXT_shader_texture_lod       = Extension::kExtShaderTextureLod;
const char* const E_GL_EXT_shadow_samplers          = Extension::kExtShadowSamplers;

const char* const E_GL_ARB_texture_rectangle            = Extension::kArbTextureRectangle;
const char* const E_GL_3DL_array_objects                = Extension::k3dlArrayObjects;
const char* const E_GL_ARB_shading_language_420pack     = Extension::kArbShadingLanguage420pack;
const char* const E_GL_ARB_texture_gather               = Extension::kArbTextureGather;
const char* const E_GL_ARB_gpu_shader5                  = Extension::kArbGpuShader5;
const char* const E_GL_ARB_separate_shader_objects      = Extension::kArbSeparateShaderObjects;
const char* const E_GL_ARB_compute_shader               = Extension::kArbComputeShader;
const char* const E_GL_ARB_tessellation_shader          = Extension::kArbTessellationShader;
const char* const E_GL_ARB_enhanced_layouts             = Extension::kArbEnhancedLayouts;
const char* const E_GL_ARB_texture_cube_map_array       = Extension::kArbTextureCubeMapArray;
const char* const E_GL_ARB_texture_multisample          = Extension::kArbTextureMultisample;
const char* const E_GL_ARB_shader_texture_lod           = Extension::kArbShaderTextureLod;
const char* const E_GL_ARB_explicit_attrib_location     = Extension::kArbExplicitAttribLocation;
const char* const E_GL_ARB_explicit_uniform_location    = Extension::kArbExplicitUniformLocation;
const char* const E_GL_ARB_shader_image_load_store      = Extension::kArbShaderImageLoadStore;
const char* const E_GL_ARB_shader_atomic_counters       = Extension::kArbShaderAtomicCounters;
const char* const E_GL_ARB_shader_atomic_counter_ops    = Extension::kArbShaderAtomicCounterOps;
const char* const E_GL_ARB_shader_draw_parameters       = Extension::kArbShaderDrawParameters;
const char* const E_GL_ARB_shader_group_vote            = Extension::kArbShaderGroupVote;
const char* const E_GL_ARB_derivative_control           = Extension::kArbDerivativeControl;
const char* const E_GL_ARB_shader_texture_image_samples = Extension::kArbShaderTextureImageSamples;
const char* const E_GL_ARB_viewport_array               = Extension::kArbViewportArray;
const char* const E_GL_ARB_gpu_shader_int64             = Extension::kArbGpuShaderInt64;
const char* const E_GL_ARB_gpu_shader_fp64              = Extension::kArbGpuShaderFp64;
const char* const E_GL_ARB_shader_ballot                = Extension::kArbShaderBallot;
const char* const E_GL_ARB_sparse_texture2              = Extension::kArbSparseTexture2;
const char* const E_GL_ARB_sparse_texture_clamp         = Extension::kArbSparseTextureClamp;
const char* const E_GL_ARB_shader_stencil_export        = Extension::kArbShaderStencilExport;

const char* const E_GL_ARB_post_depth_coverage          = Extension::kArbPostDepthCoverage;
const char* const E_GL_ARB_shader_viewport_layer_array  = Extension::kArbShaderViewportLayerArray;
const char* const E_GL_ARB_fragment_shader_interlock    = Extension::kArbFragmentShaderInterlock;
const char* const E_GL_ARB_shader_clock                 = Extension::kArbShaderClock;
const char* const E_GL_ARB_uniform_buffer_object        = Extension::kArbUniformBufferObject;
const char* const E_GL_ARB_sample_shading               = Extension::kArbSampleShading;
const char* const E_GL_ARB_shader_bit_encoding          = Extension::kArbShaderBitEncoding;
const char* const E_GL_ARB_shader_image_size            = Extension::kArbShaderImageSize;
const char* const E_GL_ARB_shader_storage_buffer_object = Extension::kArbShaderStorageBufferObject;
const char* const E_GL_ARB_shading_language_packing     = Extension::kArbShadingLanguagePacking;
const char* const E_GL_ARB_texture_query_lod            = Extension::kArbTextureQueryLod;
const char* const E_GL_ARB_vertex_attrib_64bit          = Extension::kArbVertexAttrib64bit;
const char* const E_GL_ARB_draw_instanced               = Extension::kArbDrawInstanced;
const char* const E_GL_ARB_fragment_coord_conventions   = Extension::kArbFragmentCoordConventions;
const char* const E_GL_ARB_bindless_texture             = Extension::kArbBindlessTexture;

const char* const E_GL_KHR_shader_subgroup_basic      = Extension::kKhrShaderSubgroupBasic;
const char* const E_GL_KHR_shader_subgroup_vote       = Extension::kKhrShaderSubgroupVote;
const char* const E_GL_KHR_shader_subgroup_arithmetic = Extension::kKhrShaderSubgroupArithmetic;
const char* const E_GL_KHR_shader_subgroup_ballot     = Extension::kKhrShaderSubgroupBallot;
const char* const E_GL_KHR_shader_subgroup_shuffle    = Extension::kKhrShaderSubgroupShuffle;
const char* const E_GL_KHR_shader_subgroup_shuffle_relative =
    Extension::kKhrShaderSubgroupShuffleRelative;
const char* const E_GL_KHR_shader_subgroup_rotate    = Extension::kKhrShaderSubgroupRotate;
const char* const E_GL_KHR_shader_subgroup_clustered = Extension::kKhrShaderSubgroupClustered;
const char* const E_GL_KHR_shader_subgroup_quad      = Extension::kKhrShaderSubgroupQuad;
const char* const E_GL_KHR_memory_scope_semantics    = Extension::kKhrMemoryScopeSemantics;
const char* const E_GL_KHR_cooperative_matrix        = Extension::kKhrCooperativeMatrix;

const char* const E_GL_EXT_shader_atomic_int64 = Extension::kExtShaderAtomicInt64;

const char* const E_GL_EXT_shader_non_constant_global_initializers =
    Extension::kExtShaderNonConstantGlobalInitializers;
const char* const E_GL_EXT_shader_image_load_formatted = Extension::kExtShaderImageLoadFormatted;

const char* const E_GL_EXT_shader_16bit_storage = Extension::kExtShader16bitStorage;
const char* const E_GL_EXT_shader_8bit_storage  = Extension::kExtShader8bitStorage;

const char* const E_GL_EXT_device_group            = Extension::kExtDeviceGroup;
const char* const E_GL_EXT_multiview               = Extension::kExtMultiview;
const char* const E_GL_EXT_post_depth_coverage     = Extension::kExtPostDepthCoverage;
const char* const E_GL_EXT_control_flow_attributes = Extension::kExtControlFlowAttributes;
const char* const E_GL_EXT_nonuniform_qualifier    = Extension::kExtNonuniformQualifier;
const char* const E_GL_EXT_samplerless_texture_functions =
    Extension::kExtSamplerlessTextureFunctions;
const char* const E_GL_EXT_scalar_block_layout         = Extension::kExtScalarBlockLayout;
const char* const E_GL_EXT_fragment_invocation_density = Extension::kExtFragmentInvocationDensity;
const char* const E_GL_EXT_buffer_reference            = Extension::kExtBufferReference;
const char* const E_GL_EXT_buffer_reference2           = Extension::kExtBufferReference2;
const char* const E_GL_EXT_buffer_reference_uvec2      = Extension::kExtBufferReferenceUvec2;
const char* const E_GL_EXT_demote_to_helper_invocation = Extension::kExtDemoteToHelperInvocation;
const char* const E_GL_EXT_shader_realtime_clock       = Extension::kExtShaderRealtimeClock;
const char* const E_GL_EXT_debug_printf                = Extension::kExtDebugPrintf;
const char* const E_GL_EXT_ray_tracing                 = Extension::kExtRayTracing;
const char* const E_GL_EXT_ray_query                   = Extension::kExtRayQuery;
const char* const E_GL_EXT_ray_flags_primitive_culling = Extension::kExtRayFlagsPrimitiveCulling;
const char* const E_GL_EXT_ray_cull_mask               = Extension::kExtRayCullMask;
const char* const E_GL_EXT_blend_func_extended         = Extension::kExtBlendFuncExtended;
const char* const E_GL_EXT_shader_implicit_conversions = Extension::kExtShaderImplicitConversions;
const char* const E_GL_EXT_fragment_shading_rate       = Extension::kExtFragmentShadingRate;
const char* const E_GL_EXT_shader_image_int64          = Extension::kExtShaderImageInt64;
const char* const E_GL_EXT_null_initializer            = Extension::kExtNullInitializer;
const char* const E_GL_EXT_shared_memory_block         = Extension::kExtSharedMemoryBlock;
const char* const E_GL_EXT_subgroup_uniform_control_flow =
    Extension::kExtSubgroupUniformControlFlow;
const char* const E_GL_EXT_spirv_intrinsics            = Extension::kExtSpirvIntrinsics;
const char* const E_GL_EXT_fragment_shader_barycentric = Extension::kExtFragmentShaderBarycentric;
const char* const E_GL_EXT_mesh_shader                 = Extension::kExtMeshShader;
const char* const E_GL_EXT_opacity_micromap            = Extension::kExtOpacityMicromap;
const char* const E_GL_EXT_shader_quad_control         = Extension::kExtShaderQuadControl;
const char* const E_GL_EXT_draw_instanced              = Extension::kExtDrawInstanced;
const char* const E_GL_EXT_texture_array               = Extension::kExtTextureArray;
const char* const E_GL_EXT_maximal_reconvergence       = Extension::kExtMaximalReconvergence;
const char* const E_GL_EXT_expect_assume               = Extension::kExtExpectAssume;
const char* const E_GL_EXT_control_flow_attributes2    = Extension::kExtControlFlowAttributes2;
const char* const E_GL_EXT_spec_constant_composites    = Extension::kExtSpecConstantComposites;
const char* const E_GL_EXT_texture_offset_non_const    = Extension::kExtTextureOffsetNonConst;
const char* const E_GL_EXT_nontemporal_keyword         = Extension::kExtNontemporalKeyword;

const char* const post_depth_coverageEXTs[] = {
    E_GL_ARB_post_depth_coverage,
    E_GL_EXT_post_depth_coverage};
const int Num_post_depth_coverageEXTs =
    sizeof(post_depth_coverageEXTs) / sizeof(post_depth_coverageEXTs[0]);

const char* const ray_tracing_EXTs[]   = {E_GL_EXT_ray_query, E_GL_EXT_ray_tracing};
const int         Num_ray_tracing_EXTs = sizeof(ray_tracing_EXTs) / sizeof(ray_tracing_EXTs[0]);

const char* const E_GL_OVR_multiview  = Extension::kOvrMultiview;
const char* const E_GL_OVR_multiview2 = Extension::kOvrMultiview2;

const char* const OVR_multiview_EXTs[] = {E_GL_OVR_multiview, E_GL_OVR_multiview2};
const int Num_OVR_multiview_EXTs       = sizeof(OVR_multiview_EXTs) / sizeof(OVR_multiview_EXTs[0]);

const char* const E_GL_GOOGLE_cpp_style_line_directive = Extension::kGoogleCppStyleLineDirective;
const char* const E_GL_GOOGLE_include_directive        = Extension::kGoogleIncludeDirective;
const char* const E_GL_ARB_shading_language_include    = Extension::kArbShadingLanguageInclude;

const char* const E_GL_AMD_shader_ballot         = Extension::kAmdShaderBallot;
const char* const E_GL_AMD_shader_trinary_minmax = Extension::kAmdShaderTrinaryMinmax;
const char* const E_GL_AMD_shader_explicit_vertex_parameter =
    Extension::kAmdShaderExplicitVertexParameter;
const char* const E_GL_AMD_gcn_shader                  = Extension::kAmdGcnShader;
const char* const E_GL_AMD_gpu_shader_half_float       = Extension::kAmdGpuShaderHalfFloat;
const char* const E_GL_AMD_texture_gather_bias_lod     = Extension::kAmdTextureGatherBiasLod;
const char* const E_GL_AMD_gpu_shader_int16            = Extension::kAmdGpuShaderInt16;
const char* const E_GL_AMD_shader_image_load_store_lod = Extension::kAmdShaderImageLoadStoreLod;
const char* const E_GL_AMD_shader_fragment_mask        = Extension::kAmdShaderFragmentMask;
const char* const E_GL_AMD_gpu_shader_half_float_fetch = Extension::kAmdGpuShaderHalfFloatFetch;
const char* const E_GL_AMD_shader_early_and_late_fragment_tests =
    Extension::kAmdShaderEarlyAndLateFragmentTests;

const char* const E_GL_INTEL_shader_integer_functions2 = Extension::kIntelShaderIntegerFunctions2;

const char* const E_GL_NV_sample_mask_override_coverage = Extension::kNvSampleMaskOverrideCoverage;
const char* const E_SPV_NV_geometry_shader_passthrough  = Extension::kNvGeometryShaderPassthrough;
const char* const E_GL_NV_viewport_array2               = Extension::kNvViewportArray2;
const char* const E_GL_NV_stereo_view_rendering         = Extension::kNvStereoViewRendering;
const char* const E_GL_NVX_multiview_per_view_attributes =
    Extension::kNvxMultiviewPerViewAttributes;
const char* const E_GL_NV_shader_atomic_int64 = Extension::kNvShaderAtomicInt64;
const char* const E_GL_NV_conservative_raster_underestimation =
    Extension::kNvConservativeRasterUnderestimation;
const char* const E_GL_NV_shader_noperspective_interpolation =
    Extension::kNvShaderNoperspectiveInterpolation;
const char* const E_GL_NV_shader_subgroup_partitioned = Extension::kNvShaderSubgroupPartitioned;
const char* const E_GL_NV_shading_rate_image          = Extension::kNvShadingRateImage;
const char* const E_GL_NV_ray_tracing                 = Extension::kNvRayTracing;
const char* const E_GL_NV_ray_tracing_motion_blur     = Extension::kNvRayTracingMotionBlur;
const char* const E_GL_NV_fragment_shader_barycentric = Extension::kNvFragmentShaderBarycentric;
const char* const E_GL_NV_compute_shader_derivatives  = Extension::kNvComputeShaderDerivatives;
const char* const E_GL_NV_shader_texture_footprint    = Extension::kNvShaderTextureFootprint;
const char* const E_GL_NV_mesh_shader                 = Extension::kNvMeshShader;
const char* const E_GL_NV_cooperative_matrix          = Extension::kNvCooperativeMatrix;
const char* const E_GL_NV_shader_sm_builtins          = Extension::kNvShaderSmBuiltins;
const char* const E_GL_NV_integer_cooperative_matrix  = Extension::kNvIntegerCooperativeMatrix;
const char* const E_GL_NV_shader_invocation_reorder   = Extension::kNvShaderInvocationReorder;
const char* const E_GL_EXT_ray_tracing_position_fetch = Extension::kExtRayTracingPositionFetch;
const char* const E_GL_NV_displacement_micromap       = Extension::kNvDisplacementMicromap;
const char* const E_GL_NV_shader_atomic_fp16_vector   = Extension::kNvShaderAtomicFp16Vector;
const char* const E_GL_NV_cooperative_matrix2         = Extension::kNvCooperativeMatrix2;
const char* const E_GL_NV_cooperative_vector          = Extension::kNvCooperativeVector;
const char* const E_GL_NV_cluster_acceleration_structure =
    Extension::kNvClusterAccelerationStructure;
const char* const E_GL_NV_linear_swept_spheres = Extension::kNvLinearSweptSpheres;
const char* const E_GL_NV_gpu_shader5          = Extension::kNvGpuShader5;

const char* const E_GL_ARM_shader_core_builtins = Extension::kArmShaderCoreBuiltins;
const char* const E_GL_ARM_tensors              = Extension::kArmTensors;

const char* const viewportEXTs[] = {E_GL_ARB_shader_viewport_layer_array, E_GL_NV_viewport_array2};
const int         Num_viewportEXTs = sizeof(viewportEXTs) / sizeof(viewportEXTs[0]);

const char* const E_GL_QCOM_image_processing  = Extension::kQcomImageProcessing;
const char* const E_GL_QCOM_image_processing2 = Extension::kQcomImageProcessing2;
const char* const E_GL_QCOM_tile_shading      = Extension::kQcomTileShading;
const char* const E_GL_QCOM_cooperative_matrix_conversion =
    Extension::kQcomCooperativeMatrixConversion;

const char* const E_GL_ANDROID_extension_pack_es31a = Extension::kAndroidExtensionPackEs31a;
const char* const E_GL_KHR_blend_equation_advanced  = Extension::kKhrBlendEquationAdvanced;
const char* const E_GL_OES_sample_variables         = Extension::kOesSampleVariables;
const char* const E_GL_OES_shader_image_atomic      = Extension::kOesShaderImageAtomic;
const char* const E_GL_OES_shader_multisample_interpolation =
    Extension::kOesShaderMultisampleInterpolation;
const char* const E_GL_OES_texture_storage_multisample_2d_array =
    Extension::kOesTextureStorageMultisample2dArray;
const char* const E_GL_EXT_geometry_shader         = Extension::kExtGeometryShader;
const char* const E_GL_EXT_geometry_point_size     = Extension::kExtGeometryPointSize;
const char* const E_GL_EXT_gpu_shader5             = Extension::kExtGpuShader5;
const char* const E_GL_EXT_primitive_bounding_box  = Extension::kExtPrimitiveBoundingBox;
const char* const E_GL_EXT_shader_io_blocks        = Extension::kExtShaderIoBlocks;
const char* const E_GL_EXT_tessellation_shader     = Extension::kExtTessellationShader;
const char* const E_GL_EXT_tessellation_point_size = Extension::kExtTessellationPointSize;
const char* const E_GL_EXT_texture_buffer          = Extension::kExtTextureBuffer;
const char* const E_GL_EXT_texture_cube_map_array  = Extension::kExtTextureCubeMapArray;
const char* const E_GL_EXT_shader_integer_mix      = Extension::kExtShaderIntegerMix;

const char* const E_GL_OES_geometry_shader         = Extension::kOesGeometryShader;
const char* const E_GL_OES_geometry_point_size     = Extension::kOesGeometryPointSize;
const char* const E_GL_OES_gpu_shader5             = Extension::kOesGpuShader5;
const char* const E_GL_OES_primitive_bounding_box  = Extension::kOesPrimitiveBoundingBox;
const char* const E_GL_OES_shader_io_blocks        = Extension::kOesShaderIoBlocks;
const char* const E_GL_OES_tessellation_shader     = Extension::kOesTessellationShader;
const char* const E_GL_OES_tessellation_point_size = Extension::kOesTessellationPointSize;
const char* const E_GL_OES_texture_buffer          = Extension::kOesTextureBuffer;
const char* const E_GL_OES_texture_cube_map_array  = Extension::kOesTextureCubeMapArray;

const char* const E_GL_EXT_shader_explicit_arithmetic_types =
    Extension::kExtShaderExplicitArithmeticTypes;
const char* const E_GL_EXT_shader_explicit_arithmetic_types_int8 =
    Extension::kExtShaderExplicitArithmeticTypesInt8;
const char* const E_GL_EXT_shader_explicit_arithmetic_types_int16 =
    Extension::kExtShaderExplicitArithmeticTypesInt16;
const char* const E_GL_EXT_shader_explicit_arithmetic_types_int32 =
    Extension::kExtShaderExplicitArithmeticTypesInt32;
const char* const E_GL_EXT_shader_explicit_arithmetic_types_int64 =
    Extension::kExtShaderExplicitArithmeticTypesInt64;
const char* const E_GL_EXT_shader_explicit_arithmetic_types_float16 =
    Extension::kExtShaderExplicitArithmeticTypesFloat16;
const char* const E_GL_EXT_shader_explicit_arithmetic_types_float32 =
    Extension::kExtShaderExplicitArithmeticTypesFloat32;
const char* const E_GL_EXT_shader_explicit_arithmetic_types_float64 =
    Extension::kExtShaderExplicitArithmeticTypesFloat64;

const char* const E_GL_EXT_shader_subgroup_extended_types_int8 =
    Extension::kExtShaderSubgroupExtendedTypesInt8;
const char* const E_GL_EXT_shader_subgroup_extended_types_int16 =
    Extension::kExtShaderSubgroupExtendedTypesInt16;
const char* const E_GL_EXT_shader_subgroup_extended_types_int64 =
    Extension::kExtShaderSubgroupExtendedTypesInt64;
const char* const E_GL_EXT_shader_subgroup_extended_types_float16 =
    Extension::kExtShaderSubgroupExtendedTypesFloat16;
const char* const E_GL_EXT_terminate_invocation = Extension::kExtTerminateInvocation;

const char* const E_GL_EXT_shader_atomic_float  = Extension::kExtShaderAtomicFloat;
const char* const E_GL_EXT_shader_atomic_float2 = Extension::kExtShaderAtomicFloat2;

const char* const E_GL_EXT_shader_tile_image = Extension::kExtShaderTileImage;

const char* const E_GL_EXT_texture_shadow_lod = Extension::kExtTextureShadowLod;

const char* const E_GL_EXT_integer_dot_product = Extension::kExtIntegerDotProduct;

const char* const E_GL_EXT_bfloat16   = Extension::kExtBfloat16;
const char* const E_GL_EXT_float_e5m2 = Extension::kExtFloatE5m2;
const char* const E_GL_EXT_float_e4m3 = Extension::kExtFloatE4m3;

/**
 * @brief Alternative extension names satisfying the geometry shader feature requirement.
 */
const char* const AEP_geometry_shader[] = {E_GL_EXT_geometry_shader, E_GL_OES_geometry_shader};

/**
 * @brief Number of names in the corresponding AEP_geometry_shader extension array.
 */
const int Num_AEP_geometry_shader = sizeof(AEP_geometry_shader) / sizeof(AEP_geometry_shader[0]);

/**
 * @brief Alternative extension names satisfying the geometry point size feature requirement.
 */
const char* const AEP_geometry_point_size[] = {
    E_GL_EXT_geometry_point_size,
    E_GL_OES_geometry_point_size};

/**
 * @brief Number of names in the corresponding AEP_geometry_point_size extension array.
 */
const int Num_AEP_geometry_point_size =
    sizeof(AEP_geometry_point_size) / sizeof(AEP_geometry_point_size[0]);

/**
 * @brief Alternative extension names satisfying the gpu shader5 feature requirement.
 */
const char* const AEP_gpu_shader5[] = {E_GL_EXT_gpu_shader5, E_GL_OES_gpu_shader5};

/**
 * @brief Number of names in the corresponding AEP_gpu_shader5 extension array.
 */
const int Num_AEP_gpu_shader5 = sizeof(AEP_gpu_shader5) / sizeof(AEP_gpu_shader5[0]);

/**
 * @brief Alternative extension names satisfying the core gpu shader5 feature requirement.
 */
const char* const AEP_core_gpu_shader5[] = {E_GL_ARB_gpu_shader5, E_GL_NV_gpu_shader5};

/**
 * @brief Number of names in the corresponding AEP_core_gpu_shader5 extension array.
 */
const int Num_AEP_core_gpu_shader5 = sizeof(AEP_core_gpu_shader5) / sizeof(AEP_core_gpu_shader5[0]);

/**
 * @brief Alternative extension names satisfying the primitive bounding box feature requirement.
 */
const char* const AEP_primitive_bounding_box[] = {
    E_GL_EXT_primitive_bounding_box,
    E_GL_OES_primitive_bounding_box};

/**
 * @brief Number of names in the corresponding AEP_primitive_bounding_box extension array.
 */
const int Num_AEP_primitive_bounding_box =
    sizeof(AEP_primitive_bounding_box) / sizeof(AEP_primitive_bounding_box[0]);

/**
 * @brief Alternative extension names satisfying the shader io blocks feature requirement.
 */
const char* const AEP_shader_io_blocks[] = {E_GL_EXT_shader_io_blocks, E_GL_OES_shader_io_blocks};

/**
 * @brief Number of names in the corresponding AEP_shader_io_blocks extension array.
 */
const int Num_AEP_shader_io_blocks = sizeof(AEP_shader_io_blocks) / sizeof(AEP_shader_io_blocks[0]);

/**
 * @brief Alternative extension names satisfying the tessellation shader feature requirement.
 */
const char* const AEP_tessellation_shader[] = {
    E_GL_EXT_tessellation_shader,
    E_GL_OES_tessellation_shader};

/**
 * @brief Number of names in the corresponding AEP_tessellation_shader extension array.
 */
const int Num_AEP_tessellation_shader =
    sizeof(AEP_tessellation_shader) / sizeof(AEP_tessellation_shader[0]);

/**
 * @brief Alternative extension names satisfying the tessellation point size feature requirement.
 */
const char* const AEP_tessellation_point_size[] = {
    E_GL_EXT_tessellation_point_size,
    E_GL_OES_tessellation_point_size};

/**
 * @brief Number of names in the corresponding AEP_tessellation_point_size extension array.
 */
const int Num_AEP_tessellation_point_size =
    sizeof(AEP_tessellation_point_size) / sizeof(AEP_tessellation_point_size[0]);

/**
 * @brief Alternative extension names satisfying the texture buffer feature requirement.
 */
const char* const AEP_texture_buffer[] = {E_GL_EXT_texture_buffer, E_GL_OES_texture_buffer};

/**
 * @brief Number of names in the corresponding AEP_texture_buffer extension array.
 */
const int Num_AEP_texture_buffer = sizeof(AEP_texture_buffer) / sizeof(AEP_texture_buffer[0]);

/**
 * @brief Alternative extension names satisfying the texture cube map array feature requirement.
 */
const char* const AEP_texture_cube_map_array[] = {
    E_GL_EXT_texture_cube_map_array,
    E_GL_OES_texture_cube_map_array};

/**
 * @brief Number of names in the corresponding AEP_texture_cube_map_array extension array.
 */
const int Num_AEP_texture_cube_map_array =
    sizeof(AEP_texture_cube_map_array) / sizeof(AEP_texture_cube_map_array[0]);

/**
 * @brief Alternative extension names satisfying the mesh shader feature requirement.
 */
const char* const AEP_mesh_shader[] = {E_GL_NV_mesh_shader, E_GL_EXT_mesh_shader};

/**
 * @brief Number of names in the corresponding AEP_mesh_shader extension array.
 */
const int Num_AEP_mesh_shader = sizeof(AEP_mesh_shader) / sizeof(AEP_mesh_shader[0]);

}  // namespace XOS::TSCC::PP

#endif
