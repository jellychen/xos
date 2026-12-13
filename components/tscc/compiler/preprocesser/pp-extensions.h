/**
 * @file pp-extensions.h
 * @brief Compatibility extension registry.
 */

#ifndef TSCC_PP_EXTENSIONS_H
#define TSCC_PP_EXTENSIONS_H

namespace XOS::TSCC::PP::Extension {

/**
 * @brief Null-terminated constants shared by the scanner and directive handlers.
 */
inline constexpr char kReservedPrefix[]             = "GL_";
inline constexpr char k3dlArrayObjects[]            = "GL_3DL_array_objects";
inline constexpr char kAmdGcnShader[]               = "GL_AMD_gcn_shader";
inline constexpr char kAmdGpuShaderHalfFloat[]      = "GL_AMD_gpu_shader_half_float";
inline constexpr char kAmdGpuShaderHalfFloatFetch[] = "GL_AMD_gpu_shader_half_float_fetch";
inline constexpr char kAmdGpuShaderInt16[]          = "GL_AMD_gpu_shader_int16";
inline constexpr char kAmdShaderBallot[]            = "GL_AMD_shader_ballot";
inline constexpr char kAmdShaderEarlyAndLateFragmentTests[] =
    "GL_AMD_shader_early_and_late_fragment_tests";
inline constexpr char kAmdShaderExplicitVertexParameter[] =
    "GL_AMD_shader_explicit_vertex_parameter";
inline constexpr char kAmdShaderFragmentMask[]          = "GL_AMD_shader_fragment_mask";
inline constexpr char kAmdShaderImageLoadStoreLod[]     = "GL_AMD_shader_image_load_store_lod";
inline constexpr char kAmdShaderTrinaryMinmax[]         = "GL_AMD_shader_trinary_minmax";
inline constexpr char kAmdTextureGatherBiasLod[]        = "GL_AMD_texture_gather_bias_lod";
inline constexpr char kAndroidExtensionPackEs31a[]      = "GL_ANDROID_extension_pack_es31a";
inline constexpr char kArbBindlessTexture[]             = "GL_ARB_bindless_texture";
inline constexpr char kArbComputeShader[]               = "GL_ARB_compute_shader";
inline constexpr char kArbCullDistance[]                = "GL_ARB_cull_distance";
inline constexpr char kArbDerivativeControl[]           = "GL_ARB_derivative_control";
inline constexpr char kArbDrawInstanced[]               = "GL_ARB_draw_instanced";
inline constexpr char kArbEnhancedLayouts[]             = "GL_ARB_enhanced_layouts";
inline constexpr char kArbExplicitAttribLocation[]      = "GL_ARB_explicit_attrib_location";
inline constexpr char kArbExplicitUniformLocation[]     = "GL_ARB_explicit_uniform_location";
inline constexpr char kArbFragmentCoordConventions[]    = "GL_ARB_fragment_coord_conventions";
inline constexpr char kArbFragmentShaderInterlock[]     = "GL_ARB_fragment_shader_interlock";
inline constexpr char kArbGpuShader5[]                  = "GL_ARB_gpu_shader5";
inline constexpr char kArbGpuShaderFp64[]               = "GL_ARB_gpu_shader_fp64";
inline constexpr char kArbGpuShaderInt64[]              = "GL_ARB_gpu_shader_int64";
inline constexpr char kArbPostDepthCoverage[]           = "GL_ARB_post_depth_coverage";
inline constexpr char kArbSampleShading[]               = "GL_ARB_sample_shading";
inline constexpr char kArbSeparateShaderObjects[]       = "GL_ARB_separate_shader_objects";
inline constexpr char kArbShaderAtomicCounterOps[]      = "GL_ARB_shader_atomic_counter_ops";
inline constexpr char kArbShaderAtomicCounters[]        = "GL_ARB_shader_atomic_counters";
inline constexpr char kArbShaderBallot[]                = "GL_ARB_shader_ballot";
inline constexpr char kArbShaderBitEncoding[]           = "GL_ARB_shader_bit_encoding";
inline constexpr char kArbShaderClock[]                 = "GL_ARB_shader_clock";
inline constexpr char kArbShaderDrawParameters[]        = "GL_ARB_shader_draw_parameters";
inline constexpr char kArbShaderGroupVote[]             = "GL_ARB_shader_group_vote";
inline constexpr char kArbShaderImageLoadStore[]        = "GL_ARB_shader_image_load_store";
inline constexpr char kArbShaderImageSize[]             = "GL_ARB_shader_image_size";
inline constexpr char kArbShaderStencilExport[]         = "GL_ARB_shader_stencil_export";
inline constexpr char kArbShaderStorageBufferObject[]   = "GL_ARB_shader_storage_buffer_object";
inline constexpr char kArbShaderTextureImageSamples[]   = "GL_ARB_shader_texture_image_samples";
inline constexpr char kArbShaderTextureLod[]            = "GL_ARB_shader_texture_lod";
inline constexpr char kArbShaderViewportLayerArray[]    = "GL_ARB_shader_viewport_layer_array";
inline constexpr char kArbShadingLanguage420pack[]      = "GL_ARB_shading_language_420pack";
inline constexpr char kArbShadingLanguageInclude[]      = "GL_ARB_shading_language_include";
inline constexpr char kArbShadingLanguagePacking[]      = "GL_ARB_shading_language_packing";
inline constexpr char kArbSparseTexture2[]              = "GL_ARB_sparse_texture2";
inline constexpr char kArbSparseTextureClamp[]          = "GL_ARB_sparse_texture_clamp";
inline constexpr char kArbTessellationShader[]          = "GL_ARB_tessellation_shader";
inline constexpr char kArbTextureCubeMapArray[]         = "GL_ARB_texture_cube_map_array";
inline constexpr char kArbTextureGather[]               = "GL_ARB_texture_gather";
inline constexpr char kArbTextureMultisample[]          = "GL_ARB_texture_multisample";
inline constexpr char kArbTextureQueryLod[]             = "GL_ARB_texture_query_lod";
inline constexpr char kArbTextureRectangle[]            = "GL_ARB_texture_rectangle";
inline constexpr char kArbUniformBufferObject[]         = "GL_ARB_uniform_buffer_object";
inline constexpr char kArbVertexAttrib64bit[]           = "GL_ARB_vertex_attrib_64bit";
inline constexpr char kArbViewportArray[]               = "GL_ARB_viewport_array";
inline constexpr char kArmShaderCoreBuiltins[]          = "GL_ARM_shader_core_builtins";
inline constexpr char kArmTensors[]                     = "GL_ARM_tensors";
inline constexpr char kEs[]                             = "GL_ES";
inline constexpr char kExtYuvTarget[]                   = "GL_EXT_YUV_target";
inline constexpr char kExtBfloat16[]                    = "GL_EXT_bfloat16";
inline constexpr char kExtBlendFuncExtended[]           = "GL_EXT_blend_func_extended";
inline constexpr char kExtBufferReference[]             = "GL_EXT_buffer_reference";
inline constexpr char kExtBufferReference2[]            = "GL_EXT_buffer_reference2";
inline constexpr char kExtBufferReferenceUvec2[]        = "GL_EXT_buffer_reference_uvec2";
inline constexpr char kExtControlFlowAttributes[]       = "GL_EXT_control_flow_attributes";
inline constexpr char kExtControlFlowAttributes2[]      = "GL_EXT_control_flow_attributes2";
inline constexpr char kExtDebugPrintf[]                 = "GL_EXT_debug_printf";
inline constexpr char kExtDemoteToHelperInvocation[]    = "GL_EXT_demote_to_helper_invocation";
inline constexpr char kExtDeviceGroup[]                 = "GL_EXT_device_group";
inline constexpr char kExtDrawInstanced[]               = "GL_EXT_draw_instanced";
inline constexpr char kExtExpectAssume[]                = "GL_EXT_expect_assume";
inline constexpr char kExtFloatE4m3[]                   = "GL_EXT_float_e4m3";
inline constexpr char kExtFloatE5m2[]                   = "GL_EXT_float_e5m2";
inline constexpr char kExtFragDepth[]                   = "GL_EXT_frag_depth";
inline constexpr char kExtFragmentInvocationDensity[]   = "GL_EXT_fragment_invocation_density";
inline constexpr char kExtFragmentShaderBarycentric[]   = "GL_EXT_fragment_shader_barycentric";
inline constexpr char kExtFragmentShadingRate[]         = "GL_EXT_fragment_shading_rate";
inline constexpr char kExtGeometryPointSize[]           = "GL_EXT_geometry_point_size";
inline constexpr char kExtGeometryShader[]              = "GL_EXT_geometry_shader";
inline constexpr char kExtGpuShader5[]                  = "GL_EXT_gpu_shader5";
inline constexpr char kExtIntegerDotProduct[]           = "GL_EXT_integer_dot_product";
inline constexpr char kExtMaximalReconvergence[]        = "GL_EXT_maximal_reconvergence";
inline constexpr char kExtMeshShader[]                  = "GL_EXT_mesh_shader";
inline constexpr char kExtMultiview[]                   = "GL_EXT_multiview";
inline constexpr char kExtNontemporalKeyword[]          = "GL_EXT_nontemporal_keyword";
inline constexpr char kExtNonuniformQualifier[]         = "GL_EXT_nonuniform_qualifier";
inline constexpr char kExtNullInitializer[]             = "GL_EXT_null_initializer";
inline constexpr char kExtOpacityMicromap[]             = "GL_EXT_opacity_micromap";
inline constexpr char kExtPostDepthCoverage[]           = "GL_EXT_post_depth_coverage";
inline constexpr char kExtPrimitiveBoundingBox[]        = "GL_EXT_primitive_bounding_box";
inline constexpr char kExtRayCullMask[]                 = "GL_EXT_ray_cull_mask";
inline constexpr char kExtRayFlagsPrimitiveCulling[]    = "GL_EXT_ray_flags_primitive_culling";
inline constexpr char kExtRayQuery[]                    = "GL_EXT_ray_query";
inline constexpr char kExtRayTracing[]                  = "GL_EXT_ray_tracing";
inline constexpr char kExtRayTracingPositionFetch[]     = "GL_EXT_ray_tracing_position_fetch";
inline constexpr char kExtSamplerlessTextureFunctions[] = "GL_EXT_samplerless_texture_functions";
inline constexpr char kExtScalarBlockLayout[]           = "GL_EXT_scalar_block_layout";
inline constexpr char kExtShader16bitStorage[]          = "GL_EXT_shader_16bit_storage";
inline constexpr char kExtShader8bitStorage[]           = "GL_EXT_shader_8bit_storage";
inline constexpr char kExtShaderAtomicFloat[]           = "GL_EXT_shader_atomic_float";
inline constexpr char kExtShaderAtomicFloat2[]          = "GL_EXT_shader_atomic_float2";
inline constexpr char kExtShaderAtomicInt64[]           = "GL_EXT_shader_atomic_int64";
inline constexpr char kExtShaderExplicitArithmeticTypes[] =
    "GL_EXT_shader_explicit_arithmetic_types";
inline constexpr char kExtShaderExplicitArithmeticTypesFloat16[] =
    "GL_EXT_shader_explicit_arithmetic_types_float16";
inline constexpr char kExtShaderExplicitArithmeticTypesFloat32[] =
    "GL_EXT_shader_explicit_arithmetic_types_float32";
inline constexpr char kExtShaderExplicitArithmeticTypesFloat64[] =
    "GL_EXT_shader_explicit_arithmetic_types_float64";
inline constexpr char kExtShaderExplicitArithmeticTypesInt16[] =
    "GL_EXT_shader_explicit_arithmetic_types_int16";
inline constexpr char kExtShaderExplicitArithmeticTypesInt32[] =
    "GL_EXT_shader_explicit_arithmetic_types_int32";
inline constexpr char kExtShaderExplicitArithmeticTypesInt64[] =
    "GL_EXT_shader_explicit_arithmetic_types_int64";
inline constexpr char kExtShaderExplicitArithmeticTypesInt8[] =
    "GL_EXT_shader_explicit_arithmetic_types_int8";
inline constexpr char kExtShaderImageInt64[]          = "GL_EXT_shader_image_int64";
inline constexpr char kExtShaderImageLoadFormatted[]  = "GL_EXT_shader_image_load_formatted";
inline constexpr char kExtShaderImplicitConversions[] = "GL_EXT_shader_implicit_conversions";
inline constexpr char kExtShaderIntegerMix[]          = "GL_EXT_shader_integer_mix";
inline constexpr char kExtShaderIoBlocks[]            = "GL_EXT_shader_io_blocks";
inline constexpr char kExtShaderNonConstantGlobalInitializers[] =
    "GL_EXT_shader_non_constant_global_initializers";
inline constexpr char kExtShaderQuadControl[]   = "GL_EXT_shader_quad_control";
inline constexpr char kExtShaderRealtimeClock[] = "GL_EXT_shader_realtime_clock";
inline constexpr char kExtShaderSubgroupExtendedTypesFloat16[] =
    "GL_EXT_shader_subgroup_extended_types_float16";
inline constexpr char kExtShaderSubgroupExtendedTypesInt16[] =
    "GL_EXT_shader_subgroup_extended_types_int16";
inline constexpr char kExtShaderSubgroupExtendedTypesInt64[] =
    "GL_EXT_shader_subgroup_extended_types_int64";
inline constexpr char kExtShaderSubgroupExtendedTypesInt8[] =
    "GL_EXT_shader_subgroup_extended_types_int8";
inline constexpr char kExtShaderTextureLod[]           = "GL_EXT_shader_texture_lod";
inline constexpr char kExtShaderTileImage[]            = "GL_EXT_shader_tile_image";
inline constexpr char kExtShadowSamplers[]             = "GL_EXT_shadow_samplers";
inline constexpr char kExtSharedMemoryBlock[]          = "GL_EXT_shared_memory_block";
inline constexpr char kExtSpecConstantComposites[]     = "GL_EXT_spec_constant_composites";
inline constexpr char kExtSpirvIntrinsics[]            = "GL_EXT_spirv_intrinsics";
inline constexpr char kExtSubgroupUniformControlFlow[] = "GL_EXT_subgroup_uniform_control_flow";
inline constexpr char kExtTerminateInvocation[]        = "GL_EXT_terminate_invocation";
inline constexpr char kExtTessellationPointSize[]      = "GL_EXT_tessellation_point_size";
inline constexpr char kExtTessellationShader[]         = "GL_EXT_tessellation_shader";
inline constexpr char kExtTextureArray[]               = "GL_EXT_texture_array";
inline constexpr char kExtTextureBuffer[]              = "GL_EXT_texture_buffer";
inline constexpr char kExtTextureCubeMapArray[]        = "GL_EXT_texture_cube_map_array";
inline constexpr char kExtTextureOffsetNonConst[]      = "GL_EXT_texture_offset_non_const";
inline constexpr char kExtTextureShadowLod[]           = "GL_EXT_texture_shadow_lod";
inline constexpr char kFragmentPrecisionHigh[]         = "GL_FRAGMENT_PRECISION_HIGH";
inline constexpr char kGoogleCppStyleLineDirective[]   = "GL_GOOGLE_cpp_style_line_directive";
inline constexpr char kGoogleIncludeDirective[]        = "GL_GOOGLE_include_directive";
inline constexpr char kIntelShaderIntegerFunctions2[]  = "GL_INTEL_shader_integer_functions2";
inline constexpr char kKhrBlendEquationAdvanced[]      = "GL_KHR_blend_equation_advanced";
inline constexpr char kKhrCooperativeMatrix[]          = "GL_KHR_cooperative_matrix";
inline constexpr char kKhrMemoryScopeSemantics[]       = "GL_KHR_memory_scope_semantics";
inline constexpr char kKhrShaderSubgroupArithmetic[]   = "GL_KHR_shader_subgroup_arithmetic";
inline constexpr char kKhrShaderSubgroupBallot[]       = "GL_KHR_shader_subgroup_ballot";
inline constexpr char kKhrShaderSubgroupBasic[]        = "GL_KHR_shader_subgroup_basic";
inline constexpr char kKhrShaderSubgroupClustered[]    = "GL_KHR_shader_subgroup_clustered";
inline constexpr char kKhrShaderSubgroupQuad[]         = "GL_KHR_shader_subgroup_quad";
inline constexpr char kKhrShaderSubgroupRotate[]       = "GL_KHR_shader_subgroup_rotate";
inline constexpr char kKhrShaderSubgroupShuffle[]      = "GL_KHR_shader_subgroup_shuffle";
inline constexpr char kKhrShaderSubgroupShuffleRelative[] =
    "GL_KHR_shader_subgroup_shuffle_relative";
inline constexpr char kKhrShaderSubgroupVote[]          = "GL_KHR_shader_subgroup_vote";
inline constexpr char kNvxMultiviewPerViewAttributes[]  = "GL_NVX_multiview_per_view_attributes";
inline constexpr char kNvClusterAccelerationStructure[] = "GL_NV_cluster_acceleration_structure";
inline constexpr char kNvComputeShaderDerivatives[]     = "GL_NV_compute_shader_derivatives";
inline constexpr char kNvConservativeRasterUnderestimation[] =
    "GL_NV_conservative_raster_underestimation";
inline constexpr char kNvCooperativeMatrix[]          = "GL_NV_cooperative_matrix";
inline constexpr char kNvCooperativeMatrix2[]         = "GL_NV_cooperative_matrix2";
inline constexpr char kNvCooperativeVector[]          = "GL_NV_cooperative_vector";
inline constexpr char kNvDisplacementMicromap[]       = "GL_NV_displacement_micromap";
inline constexpr char kNvFragmentShaderBarycentric[]  = "GL_NV_fragment_shader_barycentric";
inline constexpr char kNvGeometryShaderPassthrough[]  = "GL_NV_geometry_shader_passthrough";
inline constexpr char kNvGpuShader5[]                 = "GL_NV_gpu_shader5";
inline constexpr char kNvIntegerCooperativeMatrix[]   = "GL_NV_integer_cooperative_matrix";
inline constexpr char kNvLinearSweptSpheres[]         = "GL_NV_linear_swept_spheres";
inline constexpr char kNvMeshShader[]                 = "GL_NV_mesh_shader";
inline constexpr char kNvRayTracing[]                 = "GL_NV_ray_tracing";
inline constexpr char kNvRayTracingMotionBlur[]       = "GL_NV_ray_tracing_motion_blur";
inline constexpr char kNvSampleMaskOverrideCoverage[] = "GL_NV_sample_mask_override_coverage";
inline constexpr char kNvShaderAtomicFp16Vector[]     = "GL_NV_shader_atomic_fp16_vector";
inline constexpr char kNvShaderAtomicInt64[]          = "GL_NV_shader_atomic_int64";
inline constexpr char kNvShaderInvocationReorder[]    = "GL_NV_shader_invocation_reorder";
inline constexpr char kNvShaderNoperspectiveInterpolation[] =
    "GL_NV_shader_noperspective_interpolation";
inline constexpr char kNvShaderSmBuiltins[]          = "GL_NV_shader_sm_builtins";
inline constexpr char kNvShaderSubgroupPartitioned[] = "GL_NV_shader_subgroup_partitioned";
inline constexpr char kNvShaderTextureFootprint[]    = "GL_NV_shader_texture_footprint";
inline constexpr char kNvShadingRateImage[]          = "GL_NV_shading_rate_image";
inline constexpr char kNvStereoViewRendering[]       = "GL_NV_stereo_view_rendering";
inline constexpr char kNvViewportArray2[]            = "GL_NV_viewport_array2";
inline constexpr char kOesEglImageExternal[]         = "GL_OES_EGL_image_external";
inline constexpr char kOesEglImageExternalEssl3[]    = "GL_OES_EGL_image_external_essl3";
inline constexpr char kOesGeometryPointSize[]        = "GL_OES_geometry_point_size";
inline constexpr char kOesGeometryShader[]           = "GL_OES_geometry_shader";
inline constexpr char kOesGpuShader5[]               = "GL_OES_gpu_shader5";
inline constexpr char kOesPrimitiveBoundingBox[]     = "GL_OES_primitive_bounding_box";
inline constexpr char kOesSampleVariables[]          = "GL_OES_sample_variables";
inline constexpr char kOesShaderImageAtomic[]        = "GL_OES_shader_image_atomic";
inline constexpr char kOesShaderIoBlocks[]           = "GL_OES_shader_io_blocks";
inline constexpr char kOesShaderMultisampleInterpolation[] =
    "GL_OES_shader_multisample_interpolation";
inline constexpr char kOesStandardDerivatives[]   = "GL_OES_standard_derivatives";
inline constexpr char kOesTessellationPointSize[] = "GL_OES_tessellation_point_size";
inline constexpr char kOesTessellationShader[]    = "GL_OES_tessellation_shader";
inline constexpr char kOesTexture3d[]             = "GL_OES_texture_3D";
inline constexpr char kOesTextureBuffer[]         = "GL_OES_texture_buffer";
inline constexpr char kOesTextureCubeMapArray[]   = "GL_OES_texture_cube_map_array";
inline constexpr char kOesTextureStorageMultisample2dArray[] =
    "GL_OES_texture_storage_multisample_2d_array";
inline constexpr char kOvrMultiview[]                    = "GL_OVR_multiview";
inline constexpr char kOvrMultiview2[]                   = "GL_OVR_multiview2";
inline constexpr char kQcomCooperativeMatrixConversion[] = "GL_QCOM_cooperative_matrix_conversion";
inline constexpr char kQcomImageProcessing[]             = "GL_QCOM_image_processing";
inline constexpr char kQcomImageProcessing2[]            = "GL_QCOM_image_processing2";
inline constexpr char kQcomTileShading[]                 = "GL_QCOM_tile_shading";
inline constexpr char kCompatibilityProfile[]            = "GL_compatibility_profile";
inline constexpr char kCoreProfile[]                     = "GL_core_profile";

}

#endif
