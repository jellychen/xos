/**
 * @file pp-compatibility-policy.cc
 * @brief Provides immutable pinned capability metadata without linking glslang.
 */

#include "pp-extensions.h"
#include "pp-strings.h"

#include "pp-compatibility-policy.h"
#include "pp-capability-rule.h"
#include "pp-parse-context.h"

#include <algorithm>
#include <iterator>

namespace XOS::TSCC::PP {

namespace {

/**
 * @brief Sorted names recognized by the pinned upstream extension registry.
 */
constexpr std::string_view kCapabilities[] = {
    Extension::k3dlArrayObjects,
    Extension::kAmdGcnShader,
    Extension::kAmdGpuShaderHalfFloat,
    Extension::kAmdGpuShaderHalfFloatFetch,
    Extension::kAmdGpuShaderInt16,
    Extension::kAmdShaderBallot,
    Extension::kAmdShaderEarlyAndLateFragmentTests,
    Extension::kAmdShaderExplicitVertexParameter,
    Extension::kAmdShaderFragmentMask,
    Extension::kAmdShaderImageLoadStoreLod,
    Extension::kAmdShaderTrinaryMinmax,
    Extension::kAmdTextureGatherBiasLod,
    Extension::kAndroidExtensionPackEs31a,
    Extension::kArbBindlessTexture,
    Extension::kArbComputeShader,
    Extension::kArbCullDistance,
    Extension::kArbDerivativeControl,
    Extension::kArbDrawInstanced,
    Extension::kArbEnhancedLayouts,
    Extension::kArbExplicitAttribLocation,
    Extension::kArbExplicitUniformLocation,
    Extension::kArbFragmentCoordConventions,
    Extension::kArbFragmentShaderInterlock,
    Extension::kArbGpuShader5,
    Extension::kArbGpuShaderFp64,
    Extension::kArbGpuShaderInt64,
    Extension::kArbPostDepthCoverage,
    Extension::kArbSampleShading,
    Extension::kArbSeparateShaderObjects,
    Extension::kArbShaderAtomicCounterOps,
    Extension::kArbShaderAtomicCounters,
    Extension::kArbShaderBallot,
    Extension::kArbShaderBitEncoding,
    Extension::kArbShaderClock,
    Extension::kArbShaderDrawParameters,
    Extension::kArbShaderGroupVote,
    Extension::kArbShaderImageLoadStore,
    Extension::kArbShaderImageSize,
    Extension::kArbShaderStencilExport,
    Extension::kArbShaderStorageBufferObject,
    Extension::kArbShaderTextureImageSamples,
    Extension::kArbShaderTextureLod,
    Extension::kArbShaderViewportLayerArray,
    Extension::kArbShadingLanguage420pack,
    Extension::kArbShadingLanguageInclude,
    Extension::kArbShadingLanguagePacking,
    Extension::kArbSparseTexture2,
    Extension::kArbSparseTextureClamp,
    Extension::kArbTessellationShader,
    Extension::kArbTextureCubeMapArray,
    Extension::kArbTextureGather,
    Extension::kArbTextureMultisample,
    Extension::kArbTextureQueryLod,
    Extension::kArbTextureRectangle,
    Extension::kArbUniformBufferObject,
    Extension::kArbVertexAttrib64bit,
    Extension::kArbViewportArray,
    Extension::kArmShaderCoreBuiltins,
    Extension::kArmTensors,
    Extension::kExtYuvTarget,
    Extension::kExtBfloat16,
    Extension::kExtBlendFuncExtended,
    Extension::kExtBufferReference,
    Extension::kExtBufferReference2,
    Extension::kExtBufferReferenceUvec2,
    Extension::kExtControlFlowAttributes,
    Extension::kExtControlFlowAttributes2,
    Extension::kExtDebugPrintf,
    Extension::kExtDemoteToHelperInvocation,
    Extension::kExtDeviceGroup,
    Extension::kExtDrawInstanced,
    Extension::kExtExpectAssume,
    Extension::kExtFloatE4m3,
    Extension::kExtFloatE5m2,
    Extension::kExtFragDepth,
    Extension::kExtFragmentInvocationDensity,
    Extension::kExtFragmentShaderBarycentric,
    Extension::kExtFragmentShadingRate,
    Extension::kExtGeometryPointSize,
    Extension::kExtGeometryShader,
    Extension::kExtGpuShader5,
    Extension::kExtIntegerDotProduct,
    Extension::kExtMaximalReconvergence,
    Extension::kExtMeshShader,
    Extension::kExtMultiview,
    Extension::kExtNontemporalKeyword,
    Extension::kExtNonuniformQualifier,
    Extension::kExtNullInitializer,
    Extension::kExtOpacityMicromap,
    Extension::kExtPostDepthCoverage,
    Extension::kExtPrimitiveBoundingBox,
    Extension::kExtRayCullMask,
    Extension::kExtRayFlagsPrimitiveCulling,
    Extension::kExtRayQuery,
    Extension::kExtRayTracing,
    Extension::kExtRayTracingPositionFetch,
    Extension::kExtSamplerlessTextureFunctions,
    Extension::kExtScalarBlockLayout,
    Extension::kExtShader16bitStorage,
    Extension::kExtShader8bitStorage,
    Extension::kExtShaderAtomicFloat,
    Extension::kExtShaderAtomicFloat2,
    Extension::kExtShaderAtomicInt64,
    Extension::kExtShaderExplicitArithmeticTypes,
    Extension::kExtShaderExplicitArithmeticTypesFloat16,
    Extension::kExtShaderExplicitArithmeticTypesFloat32,
    Extension::kExtShaderExplicitArithmeticTypesFloat64,
    Extension::kExtShaderExplicitArithmeticTypesInt16,
    Extension::kExtShaderExplicitArithmeticTypesInt32,
    Extension::kExtShaderExplicitArithmeticTypesInt64,
    Extension::kExtShaderExplicitArithmeticTypesInt8,
    Extension::kExtShaderImageInt64,
    Extension::kExtShaderImageLoadFormatted,
    Extension::kExtShaderImplicitConversions,
    Extension::kExtShaderIntegerMix,
    Extension::kExtShaderIoBlocks,
    Extension::kExtShaderNonConstantGlobalInitializers,
    Extension::kExtShaderQuadControl,
    Extension::kExtShaderRealtimeClock,
    Extension::kExtShaderSubgroupExtendedTypesFloat16,
    Extension::kExtShaderSubgroupExtendedTypesInt16,
    Extension::kExtShaderSubgroupExtendedTypesInt64,
    Extension::kExtShaderSubgroupExtendedTypesInt8,
    Extension::kExtShaderTextureLod,
    Extension::kExtShaderTileImage,
    Extension::kExtShadowSamplers,
    Extension::kExtSharedMemoryBlock,
    Extension::kExtSpecConstantComposites,
    Extension::kExtSpirvIntrinsics,
    Extension::kExtSubgroupUniformControlFlow,
    Extension::kExtTerminateInvocation,
    Extension::kExtTessellationPointSize,
    Extension::kExtTessellationShader,
    Extension::kExtTextureArray,
    Extension::kExtTextureBuffer,
    Extension::kExtTextureCubeMapArray,
    Extension::kExtTextureOffsetNonConst,
    Extension::kExtTextureShadowLod,
    Extension::kGoogleCppStyleLineDirective,
    Extension::kGoogleIncludeDirective,
    Extension::kIntelShaderIntegerFunctions2,
    Extension::kKhrBlendEquationAdvanced,
    Extension::kKhrCooperativeMatrix,
    Extension::kKhrMemoryScopeSemantics,
    Extension::kKhrShaderSubgroupArithmetic,
    Extension::kKhrShaderSubgroupBallot,
    Extension::kKhrShaderSubgroupBasic,
    Extension::kKhrShaderSubgroupClustered,
    Extension::kKhrShaderSubgroupQuad,
    Extension::kKhrShaderSubgroupRotate,
    Extension::kKhrShaderSubgroupShuffle,
    Extension::kKhrShaderSubgroupShuffleRelative,
    Extension::kKhrShaderSubgroupVote,
    Extension::kNvxMultiviewPerViewAttributes,
    Extension::kNvClusterAccelerationStructure,
    Extension::kNvComputeShaderDerivatives,
    Extension::kNvConservativeRasterUnderestimation,
    Extension::kNvCooperativeMatrix,
    Extension::kNvCooperativeMatrix2,
    Extension::kNvCooperativeVector,
    Extension::kNvDisplacementMicromap,
    Extension::kNvFragmentShaderBarycentric,
    Extension::kNvGeometryShaderPassthrough,
    Extension::kNvGpuShader5,
    Extension::kNvIntegerCooperativeMatrix,
    Extension::kNvLinearSweptSpheres,
    Extension::kNvMeshShader,
    Extension::kNvRayTracing,
    Extension::kNvRayTracingMotionBlur,
    Extension::kNvSampleMaskOverrideCoverage,
    Extension::kNvShaderAtomicFp16Vector,
    Extension::kNvShaderAtomicInt64,
    Extension::kNvShaderInvocationReorder,
    Extension::kNvShaderNoperspectiveInterpolation,
    Extension::kNvShaderSmBuiltins,
    Extension::kNvShaderSubgroupPartitioned,
    Extension::kNvShaderTextureFootprint,
    Extension::kNvShadingRateImage,
    Extension::kNvStereoViewRendering,
    Extension::kNvViewportArray2,
    Extension::kOesEglImageExternal,
    Extension::kOesEglImageExternalEssl3,
    Extension::kOesGeometryPointSize,
    Extension::kOesGeometryShader,
    Extension::kOesGpuShader5,
    Extension::kOesPrimitiveBoundingBox,
    Extension::kOesSampleVariables,
    Extension::kOesShaderImageAtomic,
    Extension::kOesShaderIoBlocks,
    Extension::kOesShaderMultisampleInterpolation,
    Extension::kOesStandardDerivatives,
    Extension::kOesTessellationPointSize,
    Extension::kOesTessellationShader,
    Extension::kOesTexture3d,
    Extension::kOesTextureBuffer,
    Extension::kOesTextureCubeMapArray,
    Extension::kOesTextureStorageMultisample2dArray,
    Extension::kOvrMultiview,
    Extension::kOvrMultiview2,
    Extension::kQcomCooperativeMatrixConversion,
    Extension::kQcomImageProcessing,
    Extension::kQcomImageProcessing2,
    Extension::kQcomTileShading,
};

/**
 * @brief Macro spelling, desktop-version mask and ESSL-version mask share one aligned row.
 */
constexpr PpCapabilityRule kMacroRules[] = {
    {                           Extension::kAmdGcnShader, 8191,  0},
    {                  Extension::kAmdGpuShaderHalfFloat, 8191,  0},
    {             Extension::kAmdGpuShaderHalfFloatFetch, 8191,  0},
    {                      Extension::kAmdGpuShaderInt16, 8191,  0},
    {                        Extension::kAmdShaderBallot, 8191,  0},
    {       Extension::kAmdShaderExplicitVertexParameter, 8191,  0},
    {                  Extension::kAmdShaderFragmentMask, 8191,  0},
    {             Extension::kAmdShaderImageLoadStoreLod, 8191,  0},
    {                 Extension::kAmdShaderTrinaryMinmax, 8191,  0},
    {                Extension::kAmdTextureGatherBiasLod, 8191,  0},
    {              Extension::kAndroidExtensionPackEs31a,    0, 15},
    {                     Extension::kArbBindlessTexture, 8191,  0},
    {                       Extension::kArbComputeShader, 8191,  0},
    {                   Extension::kArbDerivativeControl, 8191,  0},
    {                       Extension::kArbDrawInstanced, 8191,  0},
    {                     Extension::kArbEnhancedLayouts, 8191,  0},
    {              Extension::kArbExplicitAttribLocation, 8191,  0},
    {             Extension::kArbExplicitUniformLocation, 8191,  0},
    {            Extension::kArbFragmentCoordConventions, 8191,  0},
    {             Extension::kArbFragmentShaderInterlock, 8191,  0},
    {                          Extension::kArbGpuShader5, 8191,  0},
    {                       Extension::kArbGpuShaderFp64, 8191,  0},
    {                      Extension::kArbGpuShaderInt64, 8191,  0},
    {                   Extension::kArbPostDepthCoverage, 8191,  0},
    {                       Extension::kArbSampleShading, 8191,  0},
    {               Extension::kArbSeparateShaderObjects, 8191,  0},
    {                Extension::kArbShaderAtomicCounters, 8191,  0},
    {                        Extension::kArbShaderBallot, 8191,  0},
    {                   Extension::kArbShaderBitEncoding, 8191,  0},
    {                Extension::kArbShaderDrawParameters, 8191,  0},
    {                     Extension::kArbShaderGroupVote, 8191,  0},
    {                Extension::kArbShaderImageLoadStore, 8191,  0},
    {                     Extension::kArbShaderImageSize, 8191,  0},
    {                 Extension::kArbShaderStencilExport, 8191,  0},
    {           Extension::kArbShaderStorageBufferObject, 8191,  0},
    {           Extension::kArbShaderTextureImageSamples, 8191,  0},
    {                    Extension::kArbShaderTextureLod, 8191,  0},
    {              Extension::kArbShadingLanguage420pack, 8191,  0},
    {              Extension::kArbShadingLanguagePacking, 8191,  0},
    {                      Extension::kArbSparseTexture2, 8191,  0},
    {                  Extension::kArbSparseTextureClamp, 8191,  0},
    {                  Extension::kArbTessellationShader, 8191,  0},
    {                 Extension::kArbTextureCubeMapArray, 8191,  0},
    {                       Extension::kArbTextureGather, 8191,  0},
    {                  Extension::kArbTextureMultisample, 8191,  0},
    {                     Extension::kArbTextureQueryLod, 8191,  0},
    {                    Extension::kArbTextureRectangle, 8191,  0},
    {                 Extension::kArbUniformBufferObject, 8191,  0},
    {                   Extension::kArbVertexAttrib64bit, 8191,  0},
    {                       Extension::kArbViewportArray, 8191,  0},
    {                           Extension::kExtYuvTarget,    0, 15},
    {                            Extension::kExtBfloat16, 8191,  0},
    {                   Extension::kExtBlendFuncExtended,    0, 15},
    {                     Extension::kExtBufferReference, 8191,  0},
    {                    Extension::kExtBufferReference2, 8191,  0},
    {                Extension::kExtBufferReferenceUvec2, 8191,  0},
    {               Extension::kExtControlFlowAttributes, 8191,  0},
    {              Extension::kExtControlFlowAttributes2, 8191,  0},
    {                         Extension::kExtDebugPrintf, 8191,  0},
    {            Extension::kExtDemoteToHelperInvocation, 8191,  0},
    {                         Extension::kExtDeviceGroup, 8184, 12},
    {                           Extension::kExtFloatE4m3, 8191,  0},
    {                           Extension::kExtFloatE5m2, 8191,  0},
    {                           Extension::kExtFragDepth,    0, 15},
    {           Extension::kExtFragmentInvocationDensity, 8191,  0},
    {           Extension::kExtFragmentShaderBarycentric, 8191,  0},
    {                 Extension::kExtFragmentShadingRate, 8191, 15},
    {                   Extension::kExtGeometryPointSize,    0, 15},
    {                      Extension::kExtGeometryShader,    0, 15},
    {                          Extension::kExtGpuShader5,    0, 15},
    {                   Extension::kExtIntegerDotProduct, 8191,  0},
    {                Extension::kExtMaximalReconvergence, 8184, 12},
    {                          Extension::kExtMeshShader, 8191,  0},
    {                           Extension::kExtMultiview, 8184, 12},
    {                 Extension::kExtNonuniformQualifier, 8191,  0},
    {                     Extension::kExtNullInitializer, 8184, 12},
    {                   Extension::kExtPostDepthCoverage, 8191,  0},
    {                Extension::kExtPrimitiveBoundingBox,    0, 15},
    {                         Extension::kExtRayCullMask, 8191,  0},
    {            Extension::kExtRayFlagsPrimitiveCulling, 8191,  0},
    {                            Extension::kExtRayQuery, 8191,  0},
    {                          Extension::kExtRayTracing, 8191,  0},
    {             Extension::kExtRayTracingPositionFetch, 8191,  0},
    {         Extension::kExtSamplerlessTextureFunctions, 8191,  0},
    {                   Extension::kExtScalarBlockLayout, 8191,  0},
    {                  Extension::kExtShader16bitStorage, 8191,  0},
    {                   Extension::kExtShader8bitStorage, 8191,  0},
    {                   Extension::kExtShaderAtomicFloat, 8191,  0},
    {                  Extension::kExtShaderAtomicFloat2, 8191,  0},
    {                   Extension::kExtShaderAtomicInt64, 8191,  0},
    {       Extension::kExtShaderExplicitArithmeticTypes, 8191,  0},
    {Extension::kExtShaderExplicitArithmeticTypesFloat16, 8191,  0},
    {Extension::kExtShaderExplicitArithmeticTypesFloat32, 8191,  0},
    {Extension::kExtShaderExplicitArithmeticTypesFloat64, 8191,  0},
    {  Extension::kExtShaderExplicitArithmeticTypesInt16, 8191,  0},
    {  Extension::kExtShaderExplicitArithmeticTypesInt32, 8191,  0},
    {  Extension::kExtShaderExplicitArithmeticTypesInt64, 8191,  0},
    {   Extension::kExtShaderExplicitArithmeticTypesInt8, 8191,  0},
    {                    Extension::kExtShaderImageInt64, 8191,  0},
    {            Extension::kExtShaderImageLoadFormatted, 8191,  0},
    {           Extension::kExtShaderImplicitConversions,    0, 15},
    {                    Extension::kExtShaderIntegerMix, 8191, 15},
    {                      Extension::kExtShaderIoBlocks,    0, 15},
    { Extension::kExtShaderNonConstantGlobalInitializers, 8191, 15},
    {                   Extension::kExtShaderQuadControl, 8191,  0},
    {                 Extension::kExtShaderRealtimeClock, 8191,  0},
    {  Extension::kExtShaderSubgroupExtendedTypesFloat16, 8191,  0},
    {    Extension::kExtShaderSubgroupExtendedTypesInt16, 8191,  0},
    {    Extension::kExtShaderSubgroupExtendedTypesInt64, 8191,  0},
    {     Extension::kExtShaderSubgroupExtendedTypesInt8, 8191,  0},
    {                    Extension::kExtShaderTextureLod,    0, 15},
    {                      Extension::kExtShadowSamplers,    0, 15},
    {                   Extension::kExtSharedMemoryBlock, 8191,  0},
    {              Extension::kExtSpecConstantComposites, 8191,  0},
    {                     Extension::kExtSpirvIntrinsics, 8191,  0},
    {          Extension::kExtSubgroupUniformControlFlow, 8184, 12},
    {                 Extension::kExtTerminateInvocation, 8191, 15},
    {               Extension::kExtTessellationPointSize,    0, 15},
    {                  Extension::kExtTessellationShader,    0, 15},
    {                        Extension::kExtTextureArray, 8191,  0},
    {                       Extension::kExtTextureBuffer,    0, 15},
    {                 Extension::kExtTextureCubeMapArray,    0, 15},
    {               Extension::kExtTextureOffsetNonConst, 8188, 14},
    {           Extension::kIntelShaderIntegerFunctions2, 8191,  0},
    {               Extension::kKhrBlendEquationAdvanced, 8191, 15},
    {                   Extension::kKhrCooperativeMatrix, 8191,  0},
    {            Extension::kKhrShaderSubgroupArithmetic, 8191,  0},
    {                Extension::kKhrShaderSubgroupBallot, 8191,  0},
    {                 Extension::kKhrShaderSubgroupBasic, 8191,  0},
    {             Extension::kKhrShaderSubgroupClustered, 8191,  0},
    {                  Extension::kKhrShaderSubgroupQuad, 8191,  0},
    {               Extension::kKhrShaderSubgroupShuffle, 8191,  0},
    {       Extension::kKhrShaderSubgroupShuffleRelative, 8191,  0},
    {                  Extension::kKhrShaderSubgroupVote, 8191,  0},
    {             Extension::kNvComputeShaderDerivatives, 8191,  0},
    {    Extension::kNvConservativeRasterUnderestimation, 8191,  0},
    {                    Extension::kNvCooperativeMatrix, 8191,  0},
    {                   Extension::kNvCooperativeMatrix2, 8191,  0},
    {            Extension::kNvFragmentShaderBarycentric, 8191,  0},
    {            Extension::kNvGeometryShaderPassthrough, 8191,  0},
    {                           Extension::kNvGpuShader5, 8191,  0},
    {             Extension::kNvIntegerCooperativeMatrix, 8191,  0},
    {                           Extension::kNvMeshShader, 8191,  0},
    {                           Extension::kNvRayTracing, 8191,  0},
    {                 Extension::kNvRayTracingMotionBlur, 8191,  0},
    {           Extension::kNvSampleMaskOverrideCoverage, 8191,  0},
    {                    Extension::kNvShaderAtomicInt64, 8191,  0},
    {              Extension::kNvShaderInvocationReorder, 8191,  0},
    {     Extension::kNvShaderNoperspectiveInterpolation,    0, 14},
    {                     Extension::kNvShaderSmBuiltins, 8184, 12},
    {            Extension::kNvShaderSubgroupPartitioned, 8191,  0},
    {               Extension::kNvShaderTextureFootprint, 8191,  0},
    {                     Extension::kNvShadingRateImage, 8191,  0},
    {                       Extension::kNvViewportArray2, 8191,  0},
    {                    Extension::kOesEglImageExternal,    0, 15},
    {               Extension::kOesEglImageExternalEssl3,    0, 15},
    {                   Extension::kOesGeometryPointSize,    0, 15},
    {                      Extension::kOesGeometryShader,    0, 15},
    {                          Extension::kOesGpuShader5,    0, 15},
    {                Extension::kOesPrimitiveBoundingBox,    0, 15},
    {                     Extension::kOesSampleVariables,    0, 15},
    {                   Extension::kOesShaderImageAtomic,    0, 15},
    {                      Extension::kOesShaderIoBlocks,    0, 15},
    {      Extension::kOesShaderMultisampleInterpolation,    0, 15},
    {                 Extension::kOesStandardDerivatives,    0, 15},
    {               Extension::kOesTessellationPointSize,    0, 15},
    {                  Extension::kOesTessellationShader,    0, 15},
    {                           Extension::kOesTexture3d,    0, 15},
    {                       Extension::kOesTextureBuffer,    0, 15},
    {                 Extension::kOesTextureCubeMapArray,    0, 15},
    {    Extension::kOesTextureStorageMultisample2dArray,    0, 15},
    {                           Extension::kOvrMultiview, 8160, 14},
    {                          Extension::kOvrMultiview2, 8160, 14},
    {        Extension::kQcomCooperativeMatrixConversion, 8191, 15},
    {                    Extension::kQcomImageProcessing, 8191, 15},
    {                   Extension::kQcomImageProcessing2, 8191, 15},
    {                        Extension::kQcomTileShading, 8191, 15},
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
            preamble += Text::kDefinePrefix;
            preamble += rule.name_;
            preamble += Text::kEnabledSuffix;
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
    if (name == Extension::kAndroidExtensionPackEs31a) {
        context.UpdateExtensionBehavior(line, Extension::kKhrBlendEquationAdvanced, behavior);
        context.UpdateExtensionBehavior(line, Extension::kOesSampleVariables, behavior);
        context.UpdateExtensionBehavior(line, Extension::kOesShaderImageAtomic, behavior);
        context.UpdateExtensionBehavior(
            line, Extension::kOesShaderMultisampleInterpolation, behavior);
        context.UpdateExtensionBehavior(
            line, Extension::kOesTextureStorageMultisample2dArray, behavior);
        context.UpdateExtensionBehavior(line, Extension::kExtGeometryShader, behavior);
        context.UpdateExtensionBehavior(line, Extension::kExtGpuShader5, behavior);
        context.UpdateExtensionBehavior(line, Extension::kExtPrimitiveBoundingBox, behavior);
        context.UpdateExtensionBehavior(line, Extension::kExtShaderIoBlocks, behavior);
        context.UpdateExtensionBehavior(line, Extension::kExtTessellationShader, behavior);
        context.UpdateExtensionBehavior(line, Extension::kExtTextureBuffer, behavior);
        context.UpdateExtensionBehavior(line, Extension::kExtTextureCubeMapArray, behavior);
        return;
    }

    if (name == Extension::kExtGeometryShader) {
        context.UpdateExtensionBehavior(line, Extension::kExtShaderIoBlocks, behavior);
        return;
    }

    if (name == Extension::kOesGeometryShader) {
        context.UpdateExtensionBehavior(line, Extension::kOesShaderIoBlocks, behavior);
        return;
    }

    if (name == Extension::kExtTessellationShader) {
        context.UpdateExtensionBehavior(line, Extension::kExtShaderIoBlocks, behavior);
        return;
    }

    if (name == Extension::kOesTessellationShader) {
        context.UpdateExtensionBehavior(line, Extension::kOesShaderIoBlocks, behavior);
        return;
    }

    if (name == Extension::kGoogleIncludeDirective) {
        context.UpdateExtensionBehavior(line, Extension::kGoogleCppStyleLineDirective, behavior);
        return;
    }

    if (name == Extension::kArbShadingLanguageInclude) {
        context.UpdateExtensionBehavior(line, Extension::kGoogleCppStyleLineDirective, behavior);
        return;
    }

    if (name == Extension::kKhrShaderSubgroupVote) {
        context.UpdateExtensionBehavior(line, Extension::kKhrShaderSubgroupBasic, behavior);
        return;
    }

    if (name == Extension::kKhrShaderSubgroupArithmetic) {
        context.UpdateExtensionBehavior(line, Extension::kKhrShaderSubgroupBasic, behavior);
        return;
    }

    if (name == Extension::kKhrShaderSubgroupBallot) {
        context.UpdateExtensionBehavior(line, Extension::kKhrShaderSubgroupBasic, behavior);
        return;
    }

    if (name == Extension::kKhrShaderSubgroupShuffle) {
        context.UpdateExtensionBehavior(line, Extension::kKhrShaderSubgroupBasic, behavior);
        return;
    }

    if (name == Extension::kKhrShaderSubgroupShuffleRelative) {
        context.UpdateExtensionBehavior(line, Extension::kKhrShaderSubgroupBasic, behavior);
        return;
    }

    if (name == Extension::kKhrShaderSubgroupClustered) {
        context.UpdateExtensionBehavior(line, Extension::kKhrShaderSubgroupBasic, behavior);
        return;
    }

    if (name == Extension::kKhrShaderSubgroupQuad) {
        context.UpdateExtensionBehavior(line, Extension::kKhrShaderSubgroupBasic, behavior);
        return;
    }

    if (name == Extension::kNvShaderSubgroupPartitioned) {
        context.UpdateExtensionBehavior(line, Extension::kKhrShaderSubgroupBasic, behavior);
        return;
    }

    if (name == Extension::kExtBufferReference2) {
        context.UpdateExtensionBehavior(line, Extension::kExtBufferReference, behavior);
        return;
    }

    if (name == Extension::kExtBufferReferenceUvec2) {
        context.UpdateExtensionBehavior(line, Extension::kExtBufferReference, behavior);
        return;
    }

    if (name == Extension::kNvIntegerCooperativeMatrix) {
        context.UpdateExtensionBehavior(line, Extension::kNvCooperativeMatrix, behavior);
        return;
    }

    if (name == Extension::kNvCooperativeMatrix2) {
        context.UpdateExtensionBehavior(line, Extension::kKhrCooperativeMatrix, behavior);
        return;
    }

    if (name == Extension::kExtShaderSubgroupExtendedTypesInt8) {
        context.UpdateExtensionBehavior(
            line, Extension::kExtShaderExplicitArithmeticTypesInt8, behavior);
        return;
    }

    if (name == Extension::kExtShaderSubgroupExtendedTypesInt16) {
        context.UpdateExtensionBehavior(
            line, Extension::kExtShaderExplicitArithmeticTypesInt16, behavior);
        return;
    }

    if (name == Extension::kExtShaderSubgroupExtendedTypesInt64) {
        context.UpdateExtensionBehavior(
            line, Extension::kExtShaderExplicitArithmeticTypesInt64, behavior);
        return;
    }

    if (name == Extension::kExtShaderSubgroupExtendedTypesFloat16) {
        context.UpdateExtensionBehavior(
            line, Extension::kExtShaderExplicitArithmeticTypesFloat16, behavior);
        return;
    }
}
}
