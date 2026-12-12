/**
 * @file encoding.h
 * @brief Defines the subset of Khronos SPIR-V and GLSL.std.450 wire numbers used here.
 */

#ifndef XOS_GLSL_EMITTER_SPIR_V_ENCODING_H
#define XOS_GLSL_EMITTER_SPIR_V_ENCODING_H

#include <cstdint>

namespace XOS::Glsl::Detail {

using Word = std::uint32_t;

/**
 * @brief Binary header versions used by the supported Vulkan clients.
 */
inline constexpr Word kSpirv10 = 0x00010000u;
inline constexpr Word kSpirv13 = 0x00010300u;
inline constexpr Word kSpirv14 = 0x00010400u;

/**
 * @brief Core instruction opcodes in the SPIR-V binary grammar.
 */
inline constexpr Word kOpExtension                                                        = 10;
inline constexpr Word kOpExtInstImport                                                    = 11;
inline constexpr Word kOpExtInst                                                          = 12;
inline constexpr Word kOpMemoryModel                                                      = 14;
inline constexpr Word kOpEntryPoint                                                       = 15;
inline constexpr Word kOpExecutionMode                                                    = 16;
inline constexpr Word kOpCapability                                                       = 17;
inline constexpr Word kOpTypeVoid                                                         = 19;
inline constexpr Word kOpTypeBool                                                         = 20;
inline constexpr Word kOpTypeInt                                                          = 21;
inline constexpr Word kOpTypeFloat                                                        = 22;
inline constexpr Word kOpTypeVector                                                       = 23;
inline constexpr Word kOpTypeMatrix                                                       = 24;
inline constexpr Word kOpTypeImage                                                        = 25;
inline constexpr Word kOpTypeSampledImage                                                 = 27;
inline constexpr Word kOpTypeArray                                                        = 28;
inline constexpr Word kOpTypeRuntimeArray                                                 = 29;
inline constexpr Word kOpTypeStruct                                                       = 30;
inline constexpr Word kOpTypePointer                                                      = 32;
inline constexpr Word kOpTypeFunction                                                     = 33;
inline constexpr Word kOpConstantTrue                                                     = 41;
inline constexpr Word kOpConstantFalse                                                    = 42;
inline constexpr Word kOpConstant                                                         = 43;
inline constexpr Word kOpConstantComposite                                                = 44;
inline constexpr Word kOpFunction                                                         = 54;
inline constexpr Word kOpFunctionParameter                                                = 55;
inline constexpr Word kOpFunctionEnd                                                      = 56;
inline constexpr Word kOpFunctionCall                                                     = 57;
inline constexpr Word kOpVariable                                                         = 59;
inline constexpr Word kOpLoad                                                             = 61;
inline constexpr Word kOpStore                                                            = 62;
inline constexpr Word kOpAccessChain                                                      = 65;
inline constexpr Word kOpArrayLength                                                      = 68;
inline constexpr Word kOpDecorate                                                         = 71;
inline constexpr Word kOpMemberDecorate                                                   = 72;
inline constexpr Word kOpVectorExtractDynamic                                             = 77;
inline constexpr Word kOpVectorShuffle                                                    = 79;
inline constexpr Word kOpCompositeConstruct                                               = 80;
inline constexpr Word kOpCompositeExtract                                                 = 81;
inline constexpr Word kOpTranspose                                                        = 84;
inline constexpr Word kOpImageSampleImplicitLod                                           = 87;
inline constexpr Word kOpImageSampleExplicitLod                                           = 88;
inline constexpr Word kOpImageFetch                                                       = 95;
inline constexpr Word kOpImageGather                                                      = 96;
inline constexpr Word kOpImageRead                                                        = 98;
inline constexpr Word kOpImageWrite                                                       = 99;
inline constexpr Word kOpImage                                                            = 100;
inline constexpr Word kOpImageQuerySizeLod                                                = 103;
inline constexpr Word kOpImageQuerySize                                                   = 104;
inline constexpr Word kOpImageQueryLod                                                    = 105;
inline constexpr Word kOpImageQueryLevels                                                 = 106;
inline constexpr Word kOpConvertFToU                                                      = 109;
inline constexpr Word kOpConvertFToS                                                      = 110;
inline constexpr Word kOpConvertSToF                                                      = 111;
inline constexpr Word kOpConvertUToF                                                      = 112;
inline constexpr Word kOpFConvert                                                         = 115;
inline constexpr Word kOpBitcast                                                          = 124;
inline constexpr Word kOpSNegate                                                          = 126;
inline constexpr Word kOpFNegate                                                          = 127;
inline constexpr Word kOpIAdd                                                             = 128;
inline constexpr Word kOpFAdd                                                             = 129;
inline constexpr Word kOpISub                                                             = 130;
inline constexpr Word kOpFSub                                                             = 131;
inline constexpr Word kOpIMul                                                             = 132;
inline constexpr Word kOpFMul                                                             = 133;
inline constexpr Word kOpUDiv                                                             = 134;
inline constexpr Word kOpSDiv                                                             = 135;
inline constexpr Word kOpFDiv                                                             = 136;
inline constexpr Word kOpUMod                                                             = 137;
inline constexpr Word kOpSRem                                                             = 138;
inline constexpr Word kOpFMod                                                             = 141;
inline constexpr Word kOpMatrixTimesScalar                                                = 143;
inline constexpr Word kOpVectorTimesMatrix                                                = 144;
inline constexpr Word kOpMatrixTimesVector                                                = 145;
inline constexpr Word kOpMatrixTimesMatrix                                                = 146;
inline constexpr Word kOpOuterProduct                                                     = 147;
inline constexpr Word kOpDot                                                              = 148;
inline constexpr Word kOpAny                                                              = 154;
inline constexpr Word kOpAll                                                              = 155;
inline constexpr Word kOpIsNan                                                            = 156;
inline constexpr Word kOpIsInf                                                            = 157;
inline constexpr Word kOpLogicalEqual                                                     = 164;
inline constexpr Word kOpLogicalNotEqual                                                  = 165;
inline constexpr Word kOpLogicalNot                                                       = 168;
inline constexpr Word kOpSelect                                                           = 169;
inline constexpr Word kOpIEqual                                                           = 170;
inline constexpr Word kOpINotEqual                                                        = 171;
inline constexpr Word kOpUGreaterThan                                                     = 172;
inline constexpr Word kOpSGreaterThan                                                     = 173;
inline constexpr Word kOpUGreaterThanEqual                                                = 174;
inline constexpr Word kOpSGreaterThanEqual                                                = 175;
inline constexpr Word kOpULessThan                                                        = 176;
inline constexpr Word kOpSLessThan                                                        = 177;
inline constexpr Word kOpULessThanEqual                                                   = 178;
inline constexpr Word kOpSLessThanEqual                                                   = 179;
inline constexpr Word kOpFOrdEqual                                                        = 180;
inline constexpr Word kOpFUnordNotEqual                                                   = 183;
inline constexpr Word kOpFOrdLessThan                                                     = 184;
inline constexpr Word kOpFOrdGreaterThan                                                  = 186;
inline constexpr Word kOpFOrdLessThanEqual                                                = 188;
inline constexpr Word kOpFOrdGreaterThanEqual                                             = 190;
inline constexpr Word kOpShiftRightLogical                                                = 194;
inline constexpr Word kOpShiftRightArithmetic                                             = 195;
inline constexpr Word kOpShiftLeftLogical                                                 = 196;
inline constexpr Word kOpBitwiseOr                                                        = 197;
inline constexpr Word kOpBitwiseXor                                                       = 198;
inline constexpr Word kOpBitwiseAnd                                                       = 199;
inline constexpr Word kOpNot                                                              = 200;
inline constexpr Word kOpBitFieldInsert                                                   = 201;
inline constexpr Word kOpBitFieldSExtract                                                 = 202;
inline constexpr Word kOpBitFieldUExtract                                                 = 203;
inline constexpr Word kOpBitReverse                                                       = 204;
inline constexpr Word kOpBitCount                                                         = 205;
inline constexpr Word kOpDPdx                                                             = 207;
inline constexpr Word kOpDPdy                                                             = 208;
inline constexpr Word kOpFwidth                                                           = 209;
inline constexpr Word kOpDPdxFine                                                         = 210;
inline constexpr Word kOpDPdyFine                                                         = 211;
inline constexpr Word kOpFwidthFine                                                       = 212;
inline constexpr Word kOpDPdxCoarse                                                       = 213;
inline constexpr Word kOpDPdyCoarse                                                       = 214;
inline constexpr Word kOpFwidthCoarse                                                     = 215;
inline constexpr Word kOpEmitVertex                                                       = 218;
inline constexpr Word kOpEndPrimitive                                                     = 219;
inline constexpr Word kOpControlBarrier                                                   = 224;
inline constexpr Word kOpMemoryBarrier                                                    = 225;
inline constexpr Word kOpAtomicExchange                                                   = 229;
inline constexpr Word kOpAtomicCompareExchange                                            = 230;
inline constexpr Word kOpAtomicIAdd                                                       = 234;
inline constexpr Word kOpAtomicSMin                                                       = 236;
inline constexpr Word kOpAtomicUMin                                                       = 237;
inline constexpr Word kOpAtomicSMax                                                       = 238;
inline constexpr Word kOpAtomicUMax                                                       = 239;
inline constexpr Word kOpAtomicAnd                                                        = 240;
inline constexpr Word kOpAtomicOr                                                         = 241;
inline constexpr Word kOpAtomicXor                                                        = 242;
inline constexpr Word kOpPhi                                                              = 245;
inline constexpr Word kOpLoopMerge                                                        = 246;
inline constexpr Word kOpSelectionMerge                                                   = 247;
inline constexpr Word kOpLabel                                                            = 248;
inline constexpr Word kOpBranch                                                           = 249;
inline constexpr Word kOpBranchConditional                                                = 250;
inline constexpr Word kOpSwitch                                                           = 251;
inline constexpr Word kOpKill                                                             = 252;
inline constexpr Word kOpReturn                                                           = 253;
inline constexpr Word kOpReturnValue                                                      = 254;
inline constexpr Word kOpUnreachable                                                      = 255;
inline constexpr Word kOpTerminateInvocation                                              = 4416;
inline constexpr Word kOpDemoteToHelperInvocation                                         = 5380;
inline constexpr Word kOpIsHelperInvocationEXT                                            = 5381;
inline constexpr Word kOpTraceNV                                                          = 5337;
inline constexpr Word kOpIgnoreIntersectionNV                                             = 5335;
inline constexpr Word kOpTerminateRayNV                                                   = 5336;
inline constexpr Word kOpTraceRayMotionNV                                                 = 5339;
inline constexpr Word kOpExecuteCallableNV                                                = 5344;
inline constexpr Word kOpTypeRayQueryKHR                                                  = 4472;
inline constexpr Word kOpRayQueryInitializeKHR                                            = 4473;
inline constexpr Word kOpRayQueryTerminateKHR                                             = 4474;
inline constexpr Word kOpRayQueryGenerateIntersectionKHR                                  = 4475;
inline constexpr Word kOpRayQueryConfirmIntersectionKHR                                   = 4476;
inline constexpr Word kOpRayQueryProceedKHR                                               = 4477;
inline constexpr Word kOpRayQueryGetIntersectionTypeKHR                                   = 4479;
inline constexpr Word kOpRayQueryGetRayTMinKHR                                            = 6016;
inline constexpr Word kOpRayQueryGetRayFlagsKHR                                           = 6017;
inline constexpr Word kOpRayQueryGetIntersectionTKHR                                      = 6018;
inline constexpr Word kOpRayQueryGetIntersectionInstanceCustomIndexKHR                    = 6019;
inline constexpr Word kOpRayQueryGetIntersectionInstanceIdKHR                             = 6020;
inline constexpr Word kOpRayQueryGetIntersectionInstanceShaderBindingTableRecordOffsetKHR = 6021;
inline constexpr Word kOpRayQueryGetIntersectionGeometryIndexKHR                          = 6022;
inline constexpr Word kOpRayQueryGetIntersectionPrimitiveIndexKHR                         = 6023;
inline constexpr Word kOpRayQueryGetIntersectionBarycentricsKHR                           = 6024;
inline constexpr Word kOpRayQueryGetIntersectionFrontFaceKHR                              = 6025;
inline constexpr Word kOpRayQueryGetIntersectionCandidateAABBOpaqueKHR                    = 6026;
inline constexpr Word kOpRayQueryGetIntersectionObjectRayDirectionKHR                     = 6027;
inline constexpr Word kOpRayQueryGetIntersectionObjectRayOriginKHR                        = 6028;
inline constexpr Word kOpRayQueryGetWorldRayDirectionKHR                                  = 6029;
inline constexpr Word kOpRayQueryGetWorldRayOriginKHR                                     = 6030;
inline constexpr Word kOpRayQueryGetIntersectionObjectToWorldKHR                          = 6031;
inline constexpr Word kOpRayQueryGetIntersectionWorldToObjectKHR                          = 6032;
inline constexpr Word kOpRayQueryGetIntersectionTriangleVertexPositionsKHR                = 5340;
inline constexpr Word kOpConvertUToAccelerationStructureKHR                               = 4447;
inline constexpr Word kOpUConvert                                                         = 113;
inline constexpr Word kOpSConvert                                                         = 114;
inline constexpr Word kOpWritePackedPrimitiveIndices4x8NV                                 = 5299;
inline constexpr Word kOpSpecConstantTrue                                                 = 48;
inline constexpr Word kOpSpecConstantFalse                                                = 49;
inline constexpr Word kOpSpecConstant                                                     = 50;
inline constexpr Word kOpTraceRayKHR                                                      = 4445;
inline constexpr Word kOpExecuteCallableKHR                                               = 4446;
inline constexpr Word kOpIgnoreIntersectionKHR                                            = 4448;
inline constexpr Word kOpTerminateRayKHR                                                  = 4449;
inline constexpr Word kOpEmitMeshTasksEXT                                                 = 5294;
inline constexpr Word kOpSetMeshOutputsEXT                                                = 5295;
inline constexpr Word kOpReportIntersectionKHR                                            = 5334;
inline constexpr Word kOpTypeAccelerationStructureKHR                                     = 5341;

/**
 * @brief GLSL.std.450 instruction numbers in the SPIR-V binary grammar.
 */
inline constexpr Word kExtRound           = 1;
inline constexpr Word kExtRoundEven       = 2;
inline constexpr Word kExtTrunc           = 3;
inline constexpr Word kExtFAbs            = 4;
inline constexpr Word kExtSAbs            = 5;
inline constexpr Word kExtFSign           = 6;
inline constexpr Word kExtSSign           = 7;
inline constexpr Word kExtFloor           = 8;
inline constexpr Word kExtCeil            = 9;
inline constexpr Word kExtFract           = 10;
inline constexpr Word kExtRadians         = 11;
inline constexpr Word kExtDegrees         = 12;
inline constexpr Word kExtSin             = 13;
inline constexpr Word kExtCos             = 14;
inline constexpr Word kExtTan             = 15;
inline constexpr Word kExtAsin            = 16;
inline constexpr Word kExtAcos            = 17;
inline constexpr Word kExtAtan            = 18;
inline constexpr Word kExtSinh            = 19;
inline constexpr Word kExtCosh            = 20;
inline constexpr Word kExtTanh            = 21;
inline constexpr Word kExtAsinh           = 22;
inline constexpr Word kExtAcosh           = 23;
inline constexpr Word kExtAtanh           = 24;
inline constexpr Word kExtAtan2           = 25;
inline constexpr Word kExtPow             = 26;
inline constexpr Word kExtExp             = 27;
inline constexpr Word kExtLog             = 28;
inline constexpr Word kExtExp2            = 29;
inline constexpr Word kExtLog2            = 30;
inline constexpr Word kExtSqrt            = 31;
inline constexpr Word kExtInverseSqrt     = 32;
inline constexpr Word kExtDeterminant     = 33;
inline constexpr Word kExtMatrixInverse   = 34;
inline constexpr Word kExtModfStruct      = 36;
inline constexpr Word kExtFMin            = 37;
inline constexpr Word kExtUMin            = 38;
inline constexpr Word kExtSMin            = 39;
inline constexpr Word kExtFMax            = 40;
inline constexpr Word kExtUMax            = 41;
inline constexpr Word kExtSMax            = 42;
inline constexpr Word kExtFClamp          = 43;
inline constexpr Word kExtUClamp          = 44;
inline constexpr Word kExtSClamp          = 45;
inline constexpr Word kExtFMix            = 46;
inline constexpr Word kExtStep            = 48;
inline constexpr Word kExtSmoothStep      = 49;
inline constexpr Word kExtFma             = 50;
inline constexpr Word kExtFrexpStruct     = 52;
inline constexpr Word kExtLdexp           = 53;
inline constexpr Word kExtPackSnorm4x8    = 54;
inline constexpr Word kExtPackUnorm4x8    = 55;
inline constexpr Word kExtPackSnorm2x16   = 56;
inline constexpr Word kExtPackUnorm2x16   = 57;
inline constexpr Word kExtPackHalf2x16    = 58;
inline constexpr Word kExtUnpackSnorm2x16 = 60;
inline constexpr Word kExtUnpackUnorm2x16 = 61;
inline constexpr Word kExtUnpackHalf2x16  = 62;
inline constexpr Word kExtUnpackSnorm4x8  = 63;
inline constexpr Word kExtUnpackUnorm4x8  = 64;
inline constexpr Word kExtLength          = 66;
inline constexpr Word kExtDistance        = 67;
inline constexpr Word kExtCross           = 68;
inline constexpr Word kExtNormalize       = 69;
inline constexpr Word kExtFaceForward     = 70;
inline constexpr Word kExtReflect         = 71;
inline constexpr Word kExtRefract         = 72;
inline constexpr Word kExtFindILsb        = 73;
inline constexpr Word kExtFindSMsb        = 74;
inline constexpr Word kExtFindUMsb        = 75;

/**
 * @brief Entry point execution models in the SPIR-V binary grammar.
 */
inline constexpr Word kModelVertex                 = 0;
inline constexpr Word kModelTessellationControl    = 1;
inline constexpr Word kModelTessellationEvaluation = 2;
inline constexpr Word kModelGeometry               = 3;
inline constexpr Word kModelFragment               = 4;
inline constexpr Word kModelGLCompute              = 5;
inline constexpr Word kModelRayGenerationKHR       = 5313;
inline constexpr Word kModelIntersectionKHR        = 5314;
inline constexpr Word kModelAnyHitKHR              = 5315;
inline constexpr Word kModelClosestHitKHR          = 5316;
inline constexpr Word kModelMissKHR                = 5317;
inline constexpr Word kModelCallableKHR            = 5318;
inline constexpr Word kModelTaskEXT                = 5364;
inline constexpr Word kModelMeshNV                 = 5268;
inline constexpr Word kModelMeshEXT                = 5365;

/**
 * @brief Execution modes in the SPIR-V binary grammar.
 */
inline constexpr Word kModeInvocations             = 0;
inline constexpr Word kModeSpacingEqual            = 1;
inline constexpr Word kModeSpacingFractionalEven   = 2;
inline constexpr Word kModeSpacingFractionalOdd    = 3;
inline constexpr Word kModeVertexOrderCw           = 4;
inline constexpr Word kModeVertexOrderCcw          = 5;
inline constexpr Word kModeOriginUpperLeft         = 7;
inline constexpr Word kModeEarlyFragmentTests      = 9;
inline constexpr Word kModePointMode               = 10;
inline constexpr Word kModeXfb                     = 11;
inline constexpr Word kModeDepthReplacing          = 12;
inline constexpr Word kModeLocalSize               = 17;
inline constexpr Word kModeInputPoints             = 19;
inline constexpr Word kModeInputLines              = 20;
inline constexpr Word kModeInputLinesAdjacency     = 21;
inline constexpr Word kModeTriangles               = 22;
inline constexpr Word kModeInputTrianglesAdjacency = 23;
inline constexpr Word kModeQuads                   = 24;
inline constexpr Word kModeIsolines                = 25;
inline constexpr Word kModeOutputVertices          = 26;
inline constexpr Word kModeOutputPoints            = 27;
inline constexpr Word kModeOutputLineStrip         = 28;
inline constexpr Word kModeOutputTriangleStrip     = 29;
inline constexpr Word kModeOutputLinesEXT          = 5269;
inline constexpr Word kModeOutputPrimitivesEXT     = 5270;
inline constexpr Word kModeOutputTrianglesEXT      = 5298;

/**
 * @brief Module capabilities in the SPIR-V binary grammar.
 */
inline constexpr Word kCapabilityTransformFeedback               = 53;
inline constexpr Word kCapabilityDerivativeControl               = 51;
inline constexpr Word kCapabilityFloat16                         = 9;
inline constexpr Word kCapabilityStorageBuffer16                 = 4433;
inline constexpr Word kCapabilityUniformBuffer16                 = 4434;
inline constexpr Word kCapabilityPushConstant16                  = 4435;
inline constexpr Word kCapabilityInputOutput16                   = 4436;
inline constexpr Word kCapabilityImageCubeArray                  = 34;
inline constexpr Word kCapabilitySampled1D                       = 43;
inline constexpr Word kCapabilityImage1D                         = 44;
inline constexpr Word kCapabilitySampledCubeArray                = 45;
inline constexpr Word kCapabilityStorageImageExtendedFormats     = 49;
inline constexpr Word kCapabilityImageQuery                      = 50;
inline constexpr Word kCapabilityShader                          = 1;
inline constexpr Word kCapabilityGeometry                        = 2;
inline constexpr Word kCapabilityTessellation                    = 3;
inline constexpr Word kCapabilityRayTracingNV                    = 5340;
inline constexpr Word kCapabilityRayTracingPositionFetchKHR      = 5336;
inline constexpr Word kCapabilityRayTracingMotionBlurNV          = 5341;
inline constexpr Word kCapabilityRayCullMaskKHR                  = 6020;
inline constexpr Word kCapabilityRayQueryPositionFetchKHR        = 5391;
inline constexpr Word kCapabilityInt64                           = 11;
inline constexpr Word kCapabilityFloat64                         = 10;
inline constexpr Word kCapabilityInt8                            = 39;
inline constexpr Word kCapabilityInt16                           = 22;
inline constexpr Word kCapabilityStorageBuffer8                  = 4448;
inline constexpr Word kCapabilityUniformBuffer8                  = 4449;
inline constexpr Word kCapabilityPushConstant8                   = 4450;
inline constexpr Word kCapabilityRayQueryKHR                     = 4472;
inline constexpr Word kCapabilityRayTraversalPrimitiveCullingKHR = 4478;
inline constexpr Word kCapabilityDemoteToHelperInvocation        = 5379;
inline constexpr Word kCapabilityGroupNonUniform                 = 61;
inline constexpr Word kCapabilitySampleRateShading               = 35;
inline constexpr Word kCapabilityRayTracingKHR                   = 4479;
inline constexpr Word kCapabilityMeshShadingNV                   = 5266;
inline constexpr Word kCapabilityClipDistance                    = 32;
inline constexpr Word kCapabilityCullDistance                    = 33;
inline constexpr Word kCapabilityFragmentShadingRateKHR          = 4422;
inline constexpr Word kCapabilityDrawParameters                  = 4427;
inline constexpr Word kCapabilityMultiView                       = 4439;
inline constexpr Word kCapabilityShaderViewportMaskNV            = 5255;
inline constexpr Word kCapabilityMeshShadingEXT                  = 5283;

/**
 * @brief Pointer storage classes in the SPIR-V binary grammar.
 */
inline constexpr Word kStorageUniformConstant         = 0;
inline constexpr Word kStorageInput                   = 1;
inline constexpr Word kStorageUniform                 = 2;
inline constexpr Word kStorageOutput                  = 3;
inline constexpr Word kStorageWorkgroup               = 4;
inline constexpr Word kStoragePrivate                 = 6;
inline constexpr Word kStorageFunction                = 7;
inline constexpr Word kStoragePushConstant            = 9;
inline constexpr Word kStorageStorageBuffer           = 12;
inline constexpr Word kStorageCallableDataKHR         = 5328;
inline constexpr Word kStorageIncomingCallableDataKHR = 5329;
inline constexpr Word kStorageShaderRecordBufferKHR   = 5343;
inline constexpr Word kStorageRayPayloadKHR           = 5338;
inline constexpr Word kStorageHitAttributeKHR         = 5339;
inline constexpr Word kStorageIncomingRayPayloadKHR   = 5342;

/**
 * @brief Variable and member decorations in the SPIR-V binary grammar.
 */
inline constexpr Word kDecorationBlock           = 2;
inline constexpr Word kDecorationBufferBlock     = 3;
inline constexpr Word kDecorationRowMajor        = 4;
inline constexpr Word kDecorationColMajor        = 5;
inline constexpr Word kDecorationArrayStride     = 6;
inline constexpr Word kDecorationMatrixStride    = 7;
inline constexpr Word kDecorationBuiltIn         = 11;
inline constexpr Word kDecorationNoPerspective   = 13;
inline constexpr Word kDecorationVolatile        = 21;
inline constexpr Word kDecorationPerPrimitiveEXT = 5271;
inline constexpr Word kDecorationSpecId          = 1;
inline constexpr Word kDecorationFlat            = 14;
inline constexpr Word kDecorationPatch           = 15;
inline constexpr Word kDecorationCentroid        = 16;
inline constexpr Word kDecorationInvariant       = 18;
inline constexpr Word kDecorationNonWritable     = 24;
inline constexpr Word kDecorationNonReadable     = 25;
inline constexpr Word kDecorationLocation        = 30;
inline constexpr Word kDecorationComponent       = 31;
inline constexpr Word kDecorationIndex           = 32;
inline constexpr Word kDecorationBinding         = 33;
inline constexpr Word kDecorationDescriptorSet   = 34;
inline constexpr Word kDecorationXfbBuffer       = 36;
inline constexpr Word kDecorationXfbStride       = 37;
inline constexpr Word kDecorationOffset          = 35;

/**
 * @brief Explicit level of detail operand mask for texture instructions.
 */
inline constexpr Word kImageOperandLod = 2;

/**
 * @brief Built-in interface semantics in the SPIR-V binary grammar.
 */
inline constexpr Word kBuiltInClipDistance                  = 3;
inline constexpr Word kBuiltInCullDistance                  = 4;
inline constexpr Word kBuiltInLayer                         = 9;
inline constexpr Word kBuiltInViewportIndex                 = 10;
inline constexpr Word kBuiltInCullPrimitiveEXT              = 5299;
inline constexpr Word kBuiltInPrimitiveShadingRateKHR       = 4432;
inline constexpr Word kBuiltInDrawIndex                     = 4426;
inline constexpr Word kBuiltInViewIndex                     = 4440;
inline constexpr Word kBuiltInPrimitiveCountNV              = 5275;
inline constexpr Word kBuiltInPrimitiveIndicesNV            = 5276;
inline constexpr Word kBuiltInViewportMaskNV                = 5253;
inline constexpr Word kBuiltInPosition                      = 0;
inline constexpr Word kBuiltInPointSize                     = 1;
inline constexpr Word kBuiltInInvocationId                  = 8;
inline constexpr Word kBuiltInTessLevelOuter                = 11;
inline constexpr Word kBuiltInTessLevelInner                = 12;
inline constexpr Word kBuiltInTessCoord                     = 13;
inline constexpr Word kBuiltInFragCoord                     = 15;
inline constexpr Word kBuiltInPointCoord                    = 16;
inline constexpr Word kBuiltInFrontFacing                   = 17;
inline constexpr Word kBuiltInFragDepth                     = 22;
inline constexpr Word kBuiltInNumWorkgroups                 = 24;
inline constexpr Word kBuiltInWorkgroupId                   = 26;
inline constexpr Word kBuiltInLocalInvocationId             = 27;
inline constexpr Word kBuiltInGlobalInvocationId            = 28;
inline constexpr Word kBuiltInLocalInvocationIndex          = 29;
inline constexpr Word kBuiltInVertexIndex                   = 42;
inline constexpr Word kBuiltInInstanceIndex                 = 43;
inline constexpr Word kBuiltInPrimitivePointIndicesEXT      = 5294;
inline constexpr Word kBuiltInPrimitiveLineIndicesEXT       = 5295;
inline constexpr Word kBuiltInPrimitiveTriangleIndicesEXT   = 5296;
inline constexpr Word kBuiltInInstanceId                    = 6;
inline constexpr Word kBuiltInPrimitiveId                   = 7;
inline constexpr Word kBuiltInSampleId                      = 18;
inline constexpr Word kBuiltInSamplePosition                = 19;
inline constexpr Word kBuiltInSampleMask                    = 20;
inline constexpr Word kBuiltInHelperInvocation              = 23;
inline constexpr Word kBuiltInSubgroupSize                  = 36;
inline constexpr Word kBuiltInSubgroupLocalInvocationId     = 41;
inline constexpr Word kBuiltInObjectRayOriginKHR            = 5323;
inline constexpr Word kBuiltInObjectRayDirectionKHR         = 5324;
inline constexpr Word kBuiltInInstanceCustomIndexKHR        = 5327;
inline constexpr Word kBuiltInObjectToWorldKHR              = 5330;
inline constexpr Word kBuiltInWorldToObjectKHR              = 5331;
inline constexpr Word kBuiltInCurrentRayTimeNV              = 5334;
inline constexpr Word kBuiltInHitTriangleVertexPositionsKHR = 5335;
inline constexpr Word kBuiltInIncomingRayFlagsKHR           = 5351;
inline constexpr Word kBuiltInRayGeometryIndexKHR           = 5352;
inline constexpr Word kBuiltInCullMaskKHR                   = 6021;
inline constexpr Word kBuiltInLaunchIdKHR                   = 5319;
inline constexpr Word kBuiltInLaunchSizeKHR                 = 5320;
inline constexpr Word kBuiltInWorldRayOriginKHR             = 5321;
inline constexpr Word kBuiltInWorldRayDirectionKHR          = 5322;
inline constexpr Word kBuiltInRayTminKHR                    = 5325;
inline constexpr Word kBuiltInRayTmaxKHR                    = 5326;
inline constexpr Word kBuiltInHitKindKHR                    = 5333;

/**
 * @brief Addressing models in the SPIR-V binary grammar.
 */
inline constexpr Word kAddressingLogical = 0;

/**
 * @brief Memory models in the SPIR-V binary grammar.
 */
inline constexpr Word kMemoryGLSL450 = 1;

}

#endif
