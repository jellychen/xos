/**
 * @file ir-semantic-kind.h
 * @brief Preserves upstream type, storage, layout, precision and linkage domains.
 */

#ifndef GLSL_IR_SEMANTIC_KIND_H
#define GLSL_IR_SEMANTIC_KIND_H

namespace GLSL {

/**
 * @brief Preserves glslang 16.0.0 TBasicType enumerators and numeric values; see ir-LICENSE.txt.
 */
enum class IrBasicType {
    /**
     * @brief Upstream EbtVoid semantic value.
     */
    EbtVoid,

    /**
     * @brief Upstream EbtFloat semantic value.
     */
    EbtFloat,

    /**
     * @brief Upstream EbtDouble semantic value.
     */
    EbtDouble,

    /**
     * @brief Upstream EbtFloat16 semantic value.
     */
    EbtFloat16,

    /**
     * @brief Upstream EbtBFloat16 semantic value.
     */
    EbtBFloat16,

    /**
     * @brief Upstream EbtFloatE5M2 semantic value.
     */
    EbtFloatE5M2,

    /**
     * @brief Upstream EbtFloatE4M3 semantic value.
     */
    EbtFloatE4M3,

    /**
     * @brief Upstream EbtInt8 semantic value.
     */
    EbtInt8,

    /**
     * @brief Upstream EbtUint8 semantic value.
     */
    EbtUint8,

    /**
     * @brief Upstream EbtInt16 semantic value.
     */
    EbtInt16,

    /**
     * @brief Upstream EbtUint16 semantic value.
     */
    EbtUint16,

    /**
     * @brief Upstream EbtInt semantic value.
     */
    EbtInt,

    /**
     * @brief Upstream EbtUint semantic value.
     */
    EbtUint,

    /**
     * @brief Upstream EbtInt64 semantic value.
     */
    EbtInt64,

    /**
     * @brief Upstream EbtUint64 semantic value.
     */
    EbtUint64,

    /**
     * @brief Upstream EbtBool semantic value.
     */
    EbtBool,

    /**
     * @brief Upstream EbtAtomicUint semantic value.
     */
    EbtAtomicUint,

    /**
     * @brief Upstream EbtSampler semantic value.
     */
    EbtSampler,

    /**
     * @brief Upstream EbtStruct semantic value.
     */
    EbtStruct,

    /**
     * @brief Upstream EbtBlock semantic value.
     */
    EbtBlock,

    /**
     * @brief Upstream EbtAccStruct semantic value.
     */
    EbtAccStruct,

    /**
     * @brief Upstream EbtReference semantic value.
     */
    EbtReference,

    /**
     * @brief Upstream EbtRayQuery semantic value.
     */
    EbtRayQuery,

    /**
     * @brief Upstream EbtHitObjectNV semantic value.
     */
    EbtHitObjectNV,

    /**
     * @brief Upstream EbtCoopmat semantic value.
     */
    EbtCoopmat,

    /**
     * @brief Upstream EbtFunction semantic value.
     */
    EbtFunction,

    /**
     * @brief Upstream EbtTensorLayoutNV semantic value.
     */
    EbtTensorLayoutNV,

    /**
     * @brief Upstream EbtTensorViewNV semantic value.
     */
    EbtTensorViewNV,

    /**
     * @brief Upstream EbtCoopvecNV semantic value.
     */
    EbtCoopvecNV,

    /**
     * @brief Upstream EbtTensorARM semantic value.
     */
    EbtTensorARM,

    /**
     * @brief Upstream EbtSpirvType semantic value.
     */
    EbtSpirvType,

    /**
     * @brief Upstream EbtString semantic value.
     */
    EbtString,

    /**
     * @brief Upstream EbtNumTypes semantic value.
     */
    EbtNumTypes,
};

/**
 * @brief Preserves glslang 16.0.0 TStorageQualifier enumerators and numeric values; see
 * ir-LICENSE.txt.
 */
enum class IrStorageQualifier {
    /**
     * @brief Upstream EvqTemporary semantic value.
     */
    EvqTemporary,

    /**
     * @brief Upstream EvqGlobal semantic value.
     */
    EvqGlobal,

    /**
     * @brief Upstream EvqConst semantic value.
     */
    EvqConst,

    /**
     * @brief Upstream EvqVaryingIn semantic value.
     */
    EvqVaryingIn,

    /**
     * @brief Upstream EvqVaryingOut semantic value.
     */
    EvqVaryingOut,

    /**
     * @brief Upstream EvqUniform semantic value.
     */
    EvqUniform,

    /**
     * @brief Upstream EvqBuffer semantic value.
     */
    EvqBuffer,

    /**
     * @brief Upstream EvqShared semantic value.
     */
    EvqShared,

    /**
     * @brief Upstream EvqSpirvStorageClass semantic value.
     */
    EvqSpirvStorageClass,

    /**
     * @brief Upstream EvqPayload semantic value.
     */
    EvqPayload,

    /**
     * @brief Upstream EvqPayloadIn semantic value.
     */
    EvqPayloadIn,

    /**
     * @brief Upstream EvqHitAttr semantic value.
     */
    EvqHitAttr,

    /**
     * @brief Upstream EvqCallableData semantic value.
     */
    EvqCallableData,

    /**
     * @brief Upstream EvqCallableDataIn semantic value.
     */
    EvqCallableDataIn,

    /**
     * @brief Upstream EvqHitObjectAttrNV semantic value.
     */
    EvqHitObjectAttrNV,

    /**
     * @brief Upstream EvqtaskPayloadSharedEXT semantic value.
     */
    EvqtaskPayloadSharedEXT,

    /**
     * @brief Upstream EvqIn semantic value.
     */
    EvqIn,

    /**
     * @brief Upstream EvqOut semantic value.
     */
    EvqOut,

    /**
     * @brief Upstream EvqInOut semantic value.
     */
    EvqInOut,

    /**
     * @brief Upstream EvqConstReadOnly semantic value.
     */
    EvqConstReadOnly,

    /**
     * @brief Upstream EvqVertexId semantic value.
     */
    EvqVertexId,

    /**
     * @brief Upstream EvqInstanceId semantic value.
     */
    EvqInstanceId,

    /**
     * @brief Upstream EvqPosition semantic value.
     */
    EvqPosition,

    /**
     * @brief Upstream EvqPointSize semantic value.
     */
    EvqPointSize,

    /**
     * @brief Upstream EvqClipVertex semantic value.
     */
    EvqClipVertex,

    /**
     * @brief Upstream EvqFace semantic value.
     */
    EvqFace,

    /**
     * @brief Upstream EvqFragCoord semantic value.
     */
    EvqFragCoord,

    /**
     * @brief Upstream EvqPointCoord semantic value.
     */
    EvqPointCoord,

    /**
     * @brief Upstream EvqFragColor semantic value.
     */
    EvqFragColor,

    /**
     * @brief Upstream EvqFragDepth semantic value.
     */
    EvqFragDepth,

    /**
     * @brief Upstream EvqFragStencil semantic value.
     */
    EvqFragStencil,

    /**
     * @brief Upstream EvqTileImageEXT semantic value.
     */
    EvqTileImageEXT,

    /**
     * @brief Upstream EvqLast semantic value.
     */
    EvqLast,
};

/**
 * @brief Preserves glslang 16.0.0 TBuiltInVariable enumerators and numeric values; see
 * ir-LICENSE.txt.
 */
enum class IrBuiltInVariable {
    /**
     * @brief Upstream EbvNone semantic value.
     */
    EbvNone,

    /**
     * @brief Upstream EbvNumWorkGroups semantic value.
     */
    EbvNumWorkGroups,

    /**
     * @brief Upstream EbvWorkGroupSize semantic value.
     */
    EbvWorkGroupSize,

    /**
     * @brief Upstream EbvWorkGroupId semantic value.
     */
    EbvWorkGroupId,

    /**
     * @brief Upstream EbvLocalInvocationId semantic value.
     */
    EbvLocalInvocationId,

    /**
     * @brief Upstream EbvGlobalInvocationId semantic value.
     */
    EbvGlobalInvocationId,

    /**
     * @brief Upstream EbvLocalInvocationIndex semantic value.
     */
    EbvLocalInvocationIndex,

    /**
     * @brief Upstream EbvNumSubgroups semantic value.
     */
    EbvNumSubgroups,

    /**
     * @brief Upstream EbvSubgroupID semantic value.
     */
    EbvSubgroupID,

    /**
     * @brief Upstream EbvSubGroupSize semantic value.
     */
    EbvSubGroupSize,

    /**
     * @brief Upstream EbvSubGroupInvocation semantic value.
     */
    EbvSubGroupInvocation,

    /**
     * @brief Upstream EbvSubGroupEqMask semantic value.
     */
    EbvSubGroupEqMask,

    /**
     * @brief Upstream EbvSubGroupGeMask semantic value.
     */
    EbvSubGroupGeMask,

    /**
     * @brief Upstream EbvSubGroupGtMask semantic value.
     */
    EbvSubGroupGtMask,

    /**
     * @brief Upstream EbvSubGroupLeMask semantic value.
     */
    EbvSubGroupLeMask,

    /**
     * @brief Upstream EbvSubGroupLtMask semantic value.
     */
    EbvSubGroupLtMask,

    /**
     * @brief Upstream EbvSubgroupSize2 semantic value.
     */
    EbvSubgroupSize2,

    /**
     * @brief Upstream EbvSubgroupInvocation2 semantic value.
     */
    EbvSubgroupInvocation2,

    /**
     * @brief Upstream EbvSubgroupEqMask2 semantic value.
     */
    EbvSubgroupEqMask2,

    /**
     * @brief Upstream EbvSubgroupGeMask2 semantic value.
     */
    EbvSubgroupGeMask2,

    /**
     * @brief Upstream EbvSubgroupGtMask2 semantic value.
     */
    EbvSubgroupGtMask2,

    /**
     * @brief Upstream EbvSubgroupLeMask2 semantic value.
     */
    EbvSubgroupLeMask2,

    /**
     * @brief Upstream EbvSubgroupLtMask2 semantic value.
     */
    EbvSubgroupLtMask2,

    /**
     * @brief Upstream EbvVertexId semantic value.
     */
    EbvVertexId,

    /**
     * @brief Upstream EbvInstanceId semantic value.
     */
    EbvInstanceId,

    /**
     * @brief Upstream EbvVertexIndex semantic value.
     */
    EbvVertexIndex,

    /**
     * @brief Upstream EbvInstanceIndex semantic value.
     */
    EbvInstanceIndex,

    /**
     * @brief Upstream EbvBaseVertex semantic value.
     */
    EbvBaseVertex,

    /**
     * @brief Upstream EbvBaseInstance semantic value.
     */
    EbvBaseInstance,

    /**
     * @brief Upstream EbvDrawId semantic value.
     */
    EbvDrawId,

    /**
     * @brief Upstream EbvPosition semantic value.
     */
    EbvPosition,

    /**
     * @brief Upstream EbvPointSize semantic value.
     */
    EbvPointSize,

    /**
     * @brief Upstream EbvClipVertex semantic value.
     */
    EbvClipVertex,

    /**
     * @brief Upstream EbvClipDistance semantic value.
     */
    EbvClipDistance,

    /**
     * @brief Upstream EbvCullDistance semantic value.
     */
    EbvCullDistance,

    /**
     * @brief Upstream EbvNormal semantic value.
     */
    EbvNormal,

    /**
     * @brief Upstream EbvVertex semantic value.
     */
    EbvVertex,

    /**
     * @brief Upstream EbvMultiTexCoord0 semantic value.
     */
    EbvMultiTexCoord0,

    /**
     * @brief Upstream EbvMultiTexCoord1 semantic value.
     */
    EbvMultiTexCoord1,

    /**
     * @brief Upstream EbvMultiTexCoord2 semantic value.
     */
    EbvMultiTexCoord2,

    /**
     * @brief Upstream EbvMultiTexCoord3 semantic value.
     */
    EbvMultiTexCoord3,

    /**
     * @brief Upstream EbvMultiTexCoord4 semantic value.
     */
    EbvMultiTexCoord4,

    /**
     * @brief Upstream EbvMultiTexCoord5 semantic value.
     */
    EbvMultiTexCoord5,

    /**
     * @brief Upstream EbvMultiTexCoord6 semantic value.
     */
    EbvMultiTexCoord6,

    /**
     * @brief Upstream EbvMultiTexCoord7 semantic value.
     */
    EbvMultiTexCoord7,

    /**
     * @brief Upstream EbvFrontColor semantic value.
     */
    EbvFrontColor,

    /**
     * @brief Upstream EbvBackColor semantic value.
     */
    EbvBackColor,

    /**
     * @brief Upstream EbvFrontSecondaryColor semantic value.
     */
    EbvFrontSecondaryColor,

    /**
     * @brief Upstream EbvBackSecondaryColor semantic value.
     */
    EbvBackSecondaryColor,

    /**
     * @brief Upstream EbvTexCoord semantic value.
     */
    EbvTexCoord,

    /**
     * @brief Upstream EbvFogFragCoord semantic value.
     */
    EbvFogFragCoord,

    /**
     * @brief Upstream EbvInvocationId semantic value.
     */
    EbvInvocationId,

    /**
     * @brief Upstream EbvPrimitiveId semantic value.
     */
    EbvPrimitiveId,

    /**
     * @brief Upstream EbvLayer semantic value.
     */
    EbvLayer,

    /**
     * @brief Upstream EbvViewportIndex semantic value.
     */
    EbvViewportIndex,

    /**
     * @brief Upstream EbvPatchVertices semantic value.
     */
    EbvPatchVertices,

    /**
     * @brief Upstream EbvTessLevelOuter semantic value.
     */
    EbvTessLevelOuter,

    /**
     * @brief Upstream EbvTessLevelInner semantic value.
     */
    EbvTessLevelInner,

    /**
     * @brief Upstream EbvBoundingBox semantic value.
     */
    EbvBoundingBox,

    /**
     * @brief Upstream EbvTessCoord semantic value.
     */
    EbvTessCoord,

    /**
     * @brief Upstream EbvColor semantic value.
     */
    EbvColor,

    /**
     * @brief Upstream EbvSecondaryColor semantic value.
     */
    EbvSecondaryColor,

    /**
     * @brief Upstream EbvFace semantic value.
     */
    EbvFace,

    /**
     * @brief Upstream EbvFragCoord semantic value.
     */
    EbvFragCoord,

    /**
     * @brief Upstream EbvPointCoord semantic value.
     */
    EbvPointCoord,

    /**
     * @brief Upstream EbvFragColor semantic value.
     */
    EbvFragColor,

    /**
     * @brief Upstream EbvFragData semantic value.
     */
    EbvFragData,

    /**
     * @brief Upstream EbvFragDepth semantic value.
     */
    EbvFragDepth,

    /**
     * @brief Upstream EbvFragStencilRef semantic value.
     */
    EbvFragStencilRef,

    /**
     * @brief Upstream EbvSampleId semantic value.
     */
    EbvSampleId,

    /**
     * @brief Upstream EbvSamplePosition semantic value.
     */
    EbvSamplePosition,

    /**
     * @brief Upstream EbvSampleMask semantic value.
     */
    EbvSampleMask,

    /**
     * @brief Upstream EbvHelperInvocation semantic value.
     */
    EbvHelperInvocation,

    /**
     * @brief Upstream EbvBaryCoordNoPersp semantic value.
     */
    EbvBaryCoordNoPersp,

    /**
     * @brief Upstream EbvBaryCoordNoPerspCentroid semantic value.
     */
    EbvBaryCoordNoPerspCentroid,

    /**
     * @brief Upstream EbvBaryCoordNoPerspSample semantic value.
     */
    EbvBaryCoordNoPerspSample,

    /**
     * @brief Upstream EbvBaryCoordSmooth semantic value.
     */
    EbvBaryCoordSmooth,

    /**
     * @brief Upstream EbvBaryCoordSmoothCentroid semantic value.
     */
    EbvBaryCoordSmoothCentroid,

    /**
     * @brief Upstream EbvBaryCoordSmoothSample semantic value.
     */
    EbvBaryCoordSmoothSample,

    /**
     * @brief Upstream EbvBaryCoordPullModel semantic value.
     */
    EbvBaryCoordPullModel,

    /**
     * @brief Upstream EbvViewIndex semantic value.
     */
    EbvViewIndex,

    /**
     * @brief Upstream EbvDeviceIndex semantic value.
     */
    EbvDeviceIndex,

    /**
     * @brief Upstream EbvShadingRateKHR semantic value.
     */
    EbvShadingRateKHR,

    /**
     * @brief Upstream EbvPrimitiveShadingRateKHR semantic value.
     */
    EbvPrimitiveShadingRateKHR,

    /**
     * @brief Upstream EbvFragSizeEXT semantic value.
     */
    EbvFragSizeEXT,

    /**
     * @brief Upstream EbvFragInvocationCountEXT semantic value.
     */
    EbvFragInvocationCountEXT,

    /**
     * @brief Upstream EbvSecondaryFragDataEXT semantic value.
     */
    EbvSecondaryFragDataEXT,

    /**
     * @brief Upstream EbvSecondaryFragColorEXT semantic value.
     */
    EbvSecondaryFragColorEXT,

    /**
     * @brief Upstream EbvViewportMaskNV semantic value.
     */
    EbvViewportMaskNV,

    /**
     * @brief Upstream EbvSecondaryPositionNV semantic value.
     */
    EbvSecondaryPositionNV,

    /**
     * @brief Upstream EbvSecondaryViewportMaskNV semantic value.
     */
    EbvSecondaryViewportMaskNV,

    /**
     * @brief Upstream EbvPositionPerViewNV semantic value.
     */
    EbvPositionPerViewNV,

    /**
     * @brief Upstream EbvViewportMaskPerViewNV semantic value.
     */
    EbvViewportMaskPerViewNV,

    /**
     * @brief Upstream EbvFragFullyCoveredNV semantic value.
     */
    EbvFragFullyCoveredNV,

    /**
     * @brief Upstream EbvFragmentSizeNV semantic value.
     */
    EbvFragmentSizeNV,

    /**
     * @brief Upstream EbvInvocationsPerPixelNV semantic value.
     */
    EbvInvocationsPerPixelNV,

    /**
     * @brief Upstream EbvLaunchId semantic value.
     */
    EbvLaunchId,

    /**
     * @brief Upstream EbvLaunchSize semantic value.
     */
    EbvLaunchSize,

    /**
     * @brief Upstream EbvInstanceCustomIndex semantic value.
     */
    EbvInstanceCustomIndex,

    /**
     * @brief Upstream EbvGeometryIndex semantic value.
     */
    EbvGeometryIndex,

    /**
     * @brief Upstream EbvWorldRayOrigin semantic value.
     */
    EbvWorldRayOrigin,

    /**
     * @brief Upstream EbvWorldRayDirection semantic value.
     */
    EbvWorldRayDirection,

    /**
     * @brief Upstream EbvObjectRayOrigin semantic value.
     */
    EbvObjectRayOrigin,

    /**
     * @brief Upstream EbvObjectRayDirection semantic value.
     */
    EbvObjectRayDirection,

    /**
     * @brief Upstream EbvRayTmin semantic value.
     */
    EbvRayTmin,

    /**
     * @brief Upstream EbvRayTmax semantic value.
     */
    EbvRayTmax,

    /**
     * @brief Upstream EbvCullMask semantic value.
     */
    EbvCullMask,

    /**
     * @brief Upstream EbvHitKind semantic value.
     */
    EbvHitKind,

    /**
     * @brief Upstream EbvObjectToWorld semantic value.
     */
    EbvObjectToWorld,

    /**
     * @brief Upstream EbvObjectToWorld3x4 semantic value.
     */
    EbvObjectToWorld3x4,

    /**
     * @brief Upstream EbvWorldToObject semantic value.
     */
    EbvWorldToObject,

    /**
     * @brief Upstream EbvWorldToObject3x4 semantic value.
     */
    EbvWorldToObject3x4,

    /**
     * @brief Upstream EbvIncomingRayFlags semantic value.
     */
    EbvIncomingRayFlags,

    /**
     * @brief Upstream EbvCurrentRayTimeNV semantic value.
     */
    EbvCurrentRayTimeNV,

    /**
     * @brief Upstream EbvClusterIDNV semantic value.
     */
    EbvClusterIDNV,

    /**
     * @brief Upstream EbvBaryCoordNV semantic value.
     */
    EbvBaryCoordNV,

    /**
     * @brief Upstream EbvBaryCoordNoPerspNV semantic value.
     */
    EbvBaryCoordNoPerspNV,

    /**
     * @brief Upstream EbvBaryCoordEXT semantic value.
     */
    EbvBaryCoordEXT,

    /**
     * @brief Upstream EbvBaryCoordNoPerspEXT semantic value.
     */
    EbvBaryCoordNoPerspEXT,

    /**
     * @brief Upstream EbvTaskCountNV semantic value.
     */
    EbvTaskCountNV,

    /**
     * @brief Upstream EbvPrimitiveCountNV semantic value.
     */
    EbvPrimitiveCountNV,

    /**
     * @brief Upstream EbvPrimitiveIndicesNV semantic value.
     */
    EbvPrimitiveIndicesNV,

    /**
     * @brief Upstream EbvClipDistancePerViewNV semantic value.
     */
    EbvClipDistancePerViewNV,

    /**
     * @brief Upstream EbvCullDistancePerViewNV semantic value.
     */
    EbvCullDistancePerViewNV,

    /**
     * @brief Upstream EbvLayerPerViewNV semantic value.
     */
    EbvLayerPerViewNV,

    /**
     * @brief Upstream EbvMeshViewCountNV semantic value.
     */
    EbvMeshViewCountNV,

    /**
     * @brief Upstream EbvMeshViewIndicesNV semantic value.
     */
    EbvMeshViewIndicesNV,

    /**
     * @brief Upstream EbvMicroTrianglePositionNV semantic value.
     */
    EbvMicroTrianglePositionNV,

    /**
     * @brief Upstream EbvMicroTriangleBaryNV semantic value.
     */
    EbvMicroTriangleBaryNV,

    /**
     * @brief Upstream EbvHitKindFrontFacingMicroTriangleNV semantic value.
     */
    EbvHitKindFrontFacingMicroTriangleNV,

    /**
     * @brief Upstream EbvHitKindBackFacingMicroTriangleNV semantic value.
     */
    EbvHitKindBackFacingMicroTriangleNV,

    /**
     * @brief Upstream EbvHitIsSphereNV semantic value.
     */
    EbvHitIsSphereNV,

    /**
     * @brief Upstream EbvHitIsLSSNV semantic value.
     */
    EbvHitIsLSSNV,

    /**
     * @brief Upstream EbvHitSpherePositionNV semantic value.
     */
    EbvHitSpherePositionNV,

    /**
     * @brief Upstream EbvHitSphereRadiusNV semantic value.
     */
    EbvHitSphereRadiusNV,

    /**
     * @brief Upstream EbvHitLSSPositionsNV semantic value.
     */
    EbvHitLSSPositionsNV,

    /**
     * @brief Upstream EbvHitLSSRadiiNV semantic value.
     */
    EbvHitLSSRadiiNV,

    /**
     * @brief Upstream EbvPrimitivePointIndicesEXT semantic value.
     */
    EbvPrimitivePointIndicesEXT,

    /**
     * @brief Upstream EbvPrimitiveLineIndicesEXT semantic value.
     */
    EbvPrimitiveLineIndicesEXT,

    /**
     * @brief Upstream EbvPrimitiveTriangleIndicesEXT semantic value.
     */
    EbvPrimitiveTriangleIndicesEXT,

    /**
     * @brief Upstream EbvCullPrimitiveEXT semantic value.
     */
    EbvCullPrimitiveEXT,

    /**
     * @brief Upstream EbvWarpsPerSM semantic value.
     */
    EbvWarpsPerSM,

    /**
     * @brief Upstream EbvSMCount semantic value.
     */
    EbvSMCount,

    /**
     * @brief Upstream EbvWarpID semantic value.
     */
    EbvWarpID,

    /**
     * @brief Upstream EbvSMID semantic value.
     */
    EbvSMID,

    /**
     * @brief Upstream EbvFragDepthGreater semantic value.
     */
    EbvFragDepthGreater,

    /**
     * @brief Upstream EbvFragDepthLesser semantic value.
     */
    EbvFragDepthLesser,

    /**
     * @brief Upstream EbvGsOutputStream semantic value.
     */
    EbvGsOutputStream,

    /**
     * @brief Upstream EbvOutputPatch semantic value.
     */
    EbvOutputPatch,

    /**
     * @brief Upstream EbvInputPatch semantic value.
     */
    EbvInputPatch,

    /**
     * @brief Upstream EbvAppendConsume semantic value.
     */
    EbvAppendConsume,

    /**
     * @brief Upstream EbvRWStructuredBuffer semantic value.
     */
    EbvRWStructuredBuffer,

    /**
     * @brief Upstream EbvStructuredBuffer semantic value.
     */
    EbvStructuredBuffer,

    /**
     * @brief Upstream EbvByteAddressBuffer semantic value.
     */
    EbvByteAddressBuffer,

    /**
     * @brief Upstream EbvRWByteAddressBuffer semantic value.
     */
    EbvRWByteAddressBuffer,

    /**
     * @brief Upstream EbvCoreCountARM semantic value.
     */
    EbvCoreCountARM,

    /**
     * @brief Upstream EbvCoreIDARM semantic value.
     */
    EbvCoreIDARM,

    /**
     * @brief Upstream EbvCoreMaxIDARM semantic value.
     */
    EbvCoreMaxIDARM,

    /**
     * @brief Upstream EbvWarpIDARM semantic value.
     */
    EbvWarpIDARM,

    /**
     * @brief Upstream EbvWarpMaxIDARM semantic value.
     */
    EbvWarpMaxIDARM,

    /**
     * @brief Upstream EbvPositionFetch semantic value.
     */
    EbvPositionFetch,

    /**
     * @brief Upstream EbvTileOffsetQCOM semantic value.
     */
    EbvTileOffsetQCOM,

    /**
     * @brief Upstream EbvTileDimensionQCOM semantic value.
     */
    EbvTileDimensionQCOM,

    /**
     * @brief Upstream EbvTileApronSizeQCOM semantic value.
     */
    EbvTileApronSizeQCOM,

    /**
     * @brief Upstream EbvLast semantic value.
     */
    EbvLast,
};

/**
 * @brief Preserves glslang 16.0.0 TPrecisionQualifier enumerators and numeric values; see
 * ir-LICENSE.txt.
 */
enum class IrPrecisionQualifier {
    /**
     * @brief Upstream EpqNone semantic value.
     */
    EpqNone = 0,

    /**
     * @brief Upstream EpqLow semantic value.
     */
    EpqLow,

    /**
     * @brief Upstream EpqMedium semantic value.
     */
    EpqMedium,

    /**
     * @brief Upstream EpqHigh semantic value.
     */
    EpqHigh,
};

/**
 * @brief Preserves glslang 16.0.0 TSamplerDim enumerators and numeric values; see ir-LICENSE.txt.
 */
enum class IrSamplerDim {
    /**
     * @brief Upstream EsdNone semantic value.
     */
    EsdNone,

    /**
     * @brief Upstream Esd1D semantic value.
     */
    Esd1D,

    /**
     * @brief Upstream Esd2D semantic value.
     */
    Esd2D,

    /**
     * @brief Upstream Esd3D semantic value.
     */
    Esd3D,

    /**
     * @brief Upstream EsdCube semantic value.
     */
    EsdCube,

    /**
     * @brief Upstream EsdRect semantic value.
     */
    EsdRect,

    /**
     * @brief Upstream EsdBuffer semantic value.
     */
    EsdBuffer,

    /**
     * @brief Upstream EsdSubpass semantic value.
     */
    EsdSubpass,

    /**
     * @brief Upstream EsdAttachmentEXT semantic value.
     */
    EsdAttachmentEXT,

    /**
     * @brief Upstream EsdNumDims semantic value.
     */
    EsdNumDims,
};

/**
 * @brief Preserves glslang 16.0.0 TLayoutMatrix enumerators and numeric values; see
 * ir-LICENSE.txt.
 */
enum class IrLayoutMatrix {
    /**
     * @brief Upstream ElmNone semantic value.
     */
    ElmNone,

    /**
     * @brief Upstream ElmRowMajor semantic value.
     */
    ElmRowMajor,

    /**
     * @brief Upstream ElmColumnMajor semantic value.
     */
    ElmColumnMajor,

    /**
     * @brief Upstream ElmCount semantic value.
     */
    ElmCount,
};

/**
 * @brief Preserves glslang 16.0.0 TLayoutGeometry enumerators and numeric values; see
 * ir-LICENSE.txt.
 */
enum class IrLayoutGeometry {
    /**
     * @brief Upstream ElgNone semantic value.
     */
    ElgNone,

    /**
     * @brief Upstream ElgPoints semantic value.
     */
    ElgPoints,

    /**
     * @brief Upstream ElgLines semantic value.
     */
    ElgLines,

    /**
     * @brief Upstream ElgLinesAdjacency semantic value.
     */
    ElgLinesAdjacency,

    /**
     * @brief Upstream ElgLineStrip semantic value.
     */
    ElgLineStrip,

    /**
     * @brief Upstream ElgTriangles semantic value.
     */
    ElgTriangles,

    /**
     * @brief Upstream ElgTrianglesAdjacency semantic value.
     */
    ElgTrianglesAdjacency,

    /**
     * @brief Upstream ElgTriangleStrip semantic value.
     */
    ElgTriangleStrip,

    /**
     * @brief Upstream ElgQuads semantic value.
     */
    ElgQuads,

    /**
     * @brief Upstream ElgIsolines semantic value.
     */
    ElgIsolines,
};

/**
 * @brief Preserves glslang 16.0.0 TVertexSpacing enumerators and numeric values; see
 * ir-LICENSE.txt.
 */
enum class IrVertexSpacing {
    /**
     * @brief Upstream EvsNone semantic value.
     */
    EvsNone,

    /**
     * @brief Upstream EvsEqual semantic value.
     */
    EvsEqual,

    /**
     * @brief Upstream EvsFractionalEven semantic value.
     */
    EvsFractionalEven,

    /**
     * @brief Upstream EvsFractionalOdd semantic value.
     */
    EvsFractionalOdd,
};

/**
 * @brief Preserves glslang 16.0.0 TVertexOrder enumerators and numeric values; see ir-LICENSE.txt.
 */
enum class IrVertexOrder {
    /**
     * @brief Upstream EvoNone semantic value.
     */
    EvoNone,

    /**
     * @brief Upstream EvoCw semantic value.
     */
    EvoCw,

    /**
     * @brief Upstream EvoCcw semantic value.
     */
    EvoCcw,
};

/**
 * @brief Preserves glslang 16.0.0 TLayoutFormat enumerators and numeric values; see
 * ir-LICENSE.txt.
 */
enum class IrLayoutFormat {
    /**
     * @brief Upstream ElfNone semantic value.
     */
    ElfNone,

    /**
     * @brief Upstream ElfRgba32f semantic value.
     */
    ElfRgba32f,

    /**
     * @brief Upstream ElfRgba16f semantic value.
     */
    ElfRgba16f,

    /**
     * @brief Upstream ElfR32f semantic value.
     */
    ElfR32f,

    /**
     * @brief Upstream ElfRgba8 semantic value.
     */
    ElfRgba8,

    /**
     * @brief Upstream ElfRgba8Snorm semantic value.
     */
    ElfRgba8Snorm,

    /**
     * @brief Upstream ElfEsFloatGuard semantic value.
     */
    ElfEsFloatGuard,

    /**
     * @brief Upstream ElfRg32f semantic value.
     */
    ElfRg32f,

    /**
     * @brief Upstream ElfRg16f semantic value.
     */
    ElfRg16f,

    /**
     * @brief Upstream ElfR11fG11fB10f semantic value.
     */
    ElfR11fG11fB10f,

    /**
     * @brief Upstream ElfR16f semantic value.
     */
    ElfR16f,

    /**
     * @brief Upstream ElfRgba16 semantic value.
     */
    ElfRgba16,

    /**
     * @brief Upstream ElfRgb10A2 semantic value.
     */
    ElfRgb10A2,

    /**
     * @brief Upstream ElfRg16 semantic value.
     */
    ElfRg16,

    /**
     * @brief Upstream ElfRg8 semantic value.
     */
    ElfRg8,

    /**
     * @brief Upstream ElfR16 semantic value.
     */
    ElfR16,

    /**
     * @brief Upstream ElfR8 semantic value.
     */
    ElfR8,

    /**
     * @brief Upstream ElfRgba16Snorm semantic value.
     */
    ElfRgba16Snorm,

    /**
     * @brief Upstream ElfRg16Snorm semantic value.
     */
    ElfRg16Snorm,

    /**
     * @brief Upstream ElfRg8Snorm semantic value.
     */
    ElfRg8Snorm,

    /**
     * @brief Upstream ElfR16Snorm semantic value.
     */
    ElfR16Snorm,

    /**
     * @brief Upstream ElfR8Snorm semantic value.
     */
    ElfR8Snorm,

    /**
     * @brief Upstream ElfFloatGuard semantic value.
     */
    ElfFloatGuard,

    /**
     * @brief Upstream ElfRgba32i semantic value.
     */
    ElfRgba32i,

    /**
     * @brief Upstream ElfRgba16i semantic value.
     */
    ElfRgba16i,

    /**
     * @brief Upstream ElfRgba8i semantic value.
     */
    ElfRgba8i,

    /**
     * @brief Upstream ElfR32i semantic value.
     */
    ElfR32i,

    /**
     * @brief Upstream ElfEsIntGuard semantic value.
     */
    ElfEsIntGuard,

    /**
     * @brief Upstream ElfRg32i semantic value.
     */
    ElfRg32i,

    /**
     * @brief Upstream ElfRg16i semantic value.
     */
    ElfRg16i,

    /**
     * @brief Upstream ElfRg8i semantic value.
     */
    ElfRg8i,

    /**
     * @brief Upstream ElfR16i semantic value.
     */
    ElfR16i,

    /**
     * @brief Upstream ElfR8i semantic value.
     */
    ElfR8i,

    /**
     * @brief Upstream ElfR64i semantic value.
     */
    ElfR64i,

    /**
     * @brief Upstream ElfIntGuard semantic value.
     */
    ElfIntGuard,

    /**
     * @brief Upstream ElfRgba32ui semantic value.
     */
    ElfRgba32ui,

    /**
     * @brief Upstream ElfRgba16ui semantic value.
     */
    ElfRgba16ui,

    /**
     * @brief Upstream ElfRgba8ui semantic value.
     */
    ElfRgba8ui,

    /**
     * @brief Upstream ElfR32ui semantic value.
     */
    ElfR32ui,

    /**
     * @brief Upstream ElfEsUintGuard semantic value.
     */
    ElfEsUintGuard,

    /**
     * @brief Upstream ElfRg32ui semantic value.
     */
    ElfRg32ui,

    /**
     * @brief Upstream ElfRg16ui semantic value.
     */
    ElfRg16ui,

    /**
     * @brief Upstream ElfRgb10a2ui semantic value.
     */
    ElfRgb10a2ui,

    /**
     * @brief Upstream ElfRg8ui semantic value.
     */
    ElfRg8ui,

    /**
     * @brief Upstream ElfR16ui semantic value.
     */
    ElfR16ui,

    /**
     * @brief Upstream ElfR8ui semantic value.
     */
    ElfR8ui,

    /**
     * @brief Upstream ElfR64ui semantic value.
     */
    ElfR64ui,

    /**
     * @brief Upstream ElfExtSizeGuard semantic value.
     */
    ElfExtSizeGuard,

    /**
     * @brief Upstream ElfSize1x8 semantic value.
     */
    ElfSize1x8,

    /**
     * @brief Upstream ElfSize1x16 semantic value.
     */
    ElfSize1x16,

    /**
     * @brief Upstream ElfSize1x32 semantic value.
     */
    ElfSize1x32,

    /**
     * @brief Upstream ElfSize2x32 semantic value.
     */
    ElfSize2x32,

    /**
     * @brief Upstream ElfSize4x32 semantic value.
     */
    ElfSize4x32,

    /**
     * @brief Upstream ElfCount semantic value.
     */
    ElfCount,
};

/**
 * @brief Preserves glslang 16.0.0 TLayoutDepth enumerators and numeric values; see ir-LICENSE.txt.
 */
enum class IrLayoutDepth {
    /**
     * @brief Upstream EldNone semantic value.
     */
    EldNone,

    /**
     * @brief Upstream EldAny semantic value.
     */
    EldAny,

    /**
     * @brief Upstream EldGreater semantic value.
     */
    EldGreater,

    /**
     * @brief Upstream EldLess semantic value.
     */
    EldLess,

    /**
     * @brief Upstream EldUnchanged semantic value.
     */
    EldUnchanged,

    /**
     * @brief Upstream EldCount semantic value.
     */
    EldCount,
};

/**
 * @brief Preserves glslang 16.0.0 TLayoutStencil enumerators and numeric values; see
 * ir-LICENSE.txt.
 */
enum class IrLayoutStencil : unsigned char {
    /**
     * @brief Upstream ElsNone semantic value.
     */
    ElsNone,

    /**
     * @brief Upstream ElsRefUnchangedFrontAMD semantic value.
     */
    ElsRefUnchangedFrontAMD,

    /**
     * @brief Upstream ElsRefGreaterFrontAMD semantic value.
     */
    ElsRefGreaterFrontAMD,

    /**
     * @brief Upstream ElsRefLessFrontAMD semantic value.
     */
    ElsRefLessFrontAMD,

    /**
     * @brief Upstream ElsRefUnchangedBackAMD semantic value.
     */
    ElsRefUnchangedBackAMD,

    /**
     * @brief Upstream ElsRefGreaterBackAMD semantic value.
     */
    ElsRefGreaterBackAMD,

    /**
     * @brief Upstream ElsRefLessBackAMD semantic value.
     */
    ElsRefLessBackAMD,

    /**
     * @brief Upstream ElsCount semantic value.
     */
    ElsCount,
};

/**
 * @brief Preserves glslang 16.0.0 TBlendEquationShift enumerators and numeric values; see
 * ir-LICENSE.txt.
 */
enum class IrBlendEquationShift {
    /**
     * @brief Upstream EBlendMultiply semantic value.
     */
    EBlendMultiply,

    /**
     * @brief Upstream EBlendScreen semantic value.
     */
    EBlendScreen,

    /**
     * @brief Upstream EBlendOverlay semantic value.
     */
    EBlendOverlay,

    /**
     * @brief Upstream EBlendDarken semantic value.
     */
    EBlendDarken,

    /**
     * @brief Upstream EBlendLighten semantic value.
     */
    EBlendLighten,

    /**
     * @brief Upstream EBlendColordodge semantic value.
     */
    EBlendColordodge,

    /**
     * @brief Upstream EBlendColorburn semantic value.
     */
    EBlendColorburn,

    /**
     * @brief Upstream EBlendHardlight semantic value.
     */
    EBlendHardlight,

    /**
     * @brief Upstream EBlendSoftlight semantic value.
     */
    EBlendSoftlight,

    /**
     * @brief Upstream EBlendDifference semantic value.
     */
    EBlendDifference,

    /**
     * @brief Upstream EBlendExclusion semantic value.
     */
    EBlendExclusion,

    /**
     * @brief Upstream EBlendHslHue semantic value.
     */
    EBlendHslHue,

    /**
     * @brief Upstream EBlendHslSaturation semantic value.
     */
    EBlendHslSaturation,

    /**
     * @brief Upstream EBlendHslColor semantic value.
     */
    EBlendHslColor,

    /**
     * @brief Upstream EBlendHslLuminosity semantic value.
     */
    EBlendHslLuminosity,

    /**
     * @brief Upstream EBlendAllEquations semantic value.
     */
    EBlendAllEquations,

    /**
     * @brief Upstream EBlendCount semantic value.
     */
    EBlendCount,
};

/**
 * @brief Preserves glslang 16.0.0 TInterlockOrdering enumerators and numeric values; see
 * ir-LICENSE.txt.
 */
enum class IrInterlockOrdering {
    /**
     * @brief Upstream EioNone semantic value.
     */
    EioNone,

    /**
     * @brief Upstream EioPixelInterlockOrdered semantic value.
     */
    EioPixelInterlockOrdered,

    /**
     * @brief Upstream EioPixelInterlockUnordered semantic value.
     */
    EioPixelInterlockUnordered,

    /**
     * @brief Upstream EioSampleInterlockOrdered semantic value.
     */
    EioSampleInterlockOrdered,

    /**
     * @brief Upstream EioSampleInterlockUnordered semantic value.
     */
    EioSampleInterlockUnordered,

    /**
     * @brief Upstream EioShadingRateInterlockOrdered semantic value.
     */
    EioShadingRateInterlockOrdered,

    /**
     * @brief Upstream EioShadingRateInterlockUnordered semantic value.
     */
    EioShadingRateInterlockUnordered,

    /**
     * @brief Upstream EioCount semantic value.
     */
    EioCount,
};

/**
 * @brief Preserves glslang 16.0.0 TShaderInterface enumerators and numeric values; see
 * ir-LICENSE.txt.
 */
enum class IrShaderInterface {
    /**
     * @brief Upstream EsiUniform semantic value.
     */
    EsiUniform = 0,

    /**
     * @brief Upstream EsiInput semantic value.
     */
    EsiInput,

    /**
     * @brief Upstream EsiOutput semantic value.
     */
    EsiOutput,

    /**
     * @brief Upstream EsiNone semantic value.
     */
    EsiNone,

    /**
     * @brief Upstream EsiCount semantic value.
     */
    EsiCount,
};

/**
 * @brief Preserves glslang 16.0.0 TLayoutPacking enumerators and numeric values; see
 * ir-LICENSE.txt.
 */
enum class IrLayoutPacking {
    /**
     * @brief Upstream ElpNone semantic value.
     */
    ElpNone,

    /**
     * @brief Upstream ElpShared semantic value.
     */
    ElpShared,

    /**
     * @brief Upstream ElpStd140 semantic value.
     */
    ElpStd140,

    /**
     * @brief Upstream ElpStd430 semantic value.
     */
    ElpStd430,

    /**
     * @brief Upstream ElpPacked semantic value.
     */
    ElpPacked,

    /**
     * @brief Upstream ElpScalar semantic value.
     */
    ElpScalar,

    /**
     * @brief Upstream ElpCount semantic value.
     */
    ElpCount,
};

/**
 * @brief Preserves glslang 16.0.0 TLinkType enumerators and numeric values; see ir-LICENSE.txt.
 */
enum class IrLinkType {
    /**
     * @brief Upstream ELinkNone semantic value.
     */
    ELinkNone,

    /**
     * @brief Upstream ELinkExport semantic value.
     */
    ELinkExport,
};

}  // namespace GLSL

#endif
