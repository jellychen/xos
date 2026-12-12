/**
 * @file ir-operator-kind.h
 * @brief Preserves the complete glslang 16.0.0 operator domain.
 */

#ifndef GLSL_IR_OPERATOR_KIND_H
#define GLSL_IR_OPERATOR_KIND_H

namespace GLSL {

/**
 * @brief Preserves glslang 16.0.0 TOperator enumerators and numeric values; see ir-LICENSE.txt.
 */
enum class IrOperatorKind {
    /**
     * @brief Upstream EOpNull semantic value.
     */
    EOpNull,

    /**
     * @brief Upstream EOpSequence semantic value.
     */
    EOpSequence,

    /**
     * @brief Upstream EOpScope semantic value.
     */
    EOpScope,

    /**
     * @brief Upstream EOpLinkerObjects semantic value.
     */
    EOpLinkerObjects,

    /**
     * @brief Upstream EOpFunctionCall semantic value.
     */
    EOpFunctionCall,

    /**
     * @brief Upstream EOpFunction semantic value.
     */
    EOpFunction,

    /**
     * @brief Upstream EOpParameters semantic value.
     */
    EOpParameters,

    /**
     * @brief Upstream EOpSpirvInst semantic value.
     */
    EOpSpirvInst,

    /**
     * @brief Upstream EOpNegative semantic value.
     */
    EOpNegative,

    /**
     * @brief Upstream EOpLogicalNot semantic value.
     */
    EOpLogicalNot,

    /**
     * @brief Upstream EOpVectorLogicalNot semantic value.
     */
    EOpVectorLogicalNot,

    /**
     * @brief Upstream EOpBitwiseNot semantic value.
     */
    EOpBitwiseNot,

    /**
     * @brief Upstream EOpPostIncrement semantic value.
     */
    EOpPostIncrement,

    /**
     * @brief Upstream EOpPostDecrement semantic value.
     */
    EOpPostDecrement,

    /**
     * @brief Upstream EOpPreIncrement semantic value.
     */
    EOpPreIncrement,

    /**
     * @brief Upstream EOpPreDecrement semantic value.
     */
    EOpPreDecrement,

    /**
     * @brief Upstream EOpCopyObject semantic value.
     */
    EOpCopyObject,

    /**
     * @brief Upstream EOpDeclare semantic value.
     */
    EOpDeclare,

    /**
     * @brief Upstream EOpConvNumeric semantic value.
     */
    EOpConvNumeric,

    /**
     * @brief Upstream EOpConvUint64ToPtr semantic value.
     */
    EOpConvUint64ToPtr,

    /**
     * @brief Upstream EOpConvPtrToUint64 semantic value.
     */
    EOpConvPtrToUint64,

    /**
     * @brief Upstream EOpConvUvec2ToPtr semantic value.
     */
    EOpConvUvec2ToPtr,

    /**
     * @brief Upstream EOpConvPtrToUvec2 semantic value.
     */
    EOpConvPtrToUvec2,

    /**
     * @brief Upstream EOpConvUint64ToAccStruct semantic value.
     */
    EOpConvUint64ToAccStruct,

    /**
     * @brief Upstream EOpConvUvec2ToAccStruct semantic value.
     */
    EOpConvUvec2ToAccStruct,

    /**
     * @brief Upstream EOpAdd semantic value.
     */
    EOpAdd,

    /**
     * @brief Upstream EOpSub semantic value.
     */
    EOpSub,

    /**
     * @brief Upstream EOpMul semantic value.
     */
    EOpMul,

    /**
     * @brief Upstream EOpDiv semantic value.
     */
    EOpDiv,

    /**
     * @brief Upstream EOpMod semantic value.
     */
    EOpMod,

    /**
     * @brief Upstream EOpRightShift semantic value.
     */
    EOpRightShift,

    /**
     * @brief Upstream EOpLeftShift semantic value.
     */
    EOpLeftShift,

    /**
     * @brief Upstream EOpAnd semantic value.
     */
    EOpAnd,

    /**
     * @brief Upstream EOpInclusiveOr semantic value.
     */
    EOpInclusiveOr,

    /**
     * @brief Upstream EOpExclusiveOr semantic value.
     */
    EOpExclusiveOr,

    /**
     * @brief Upstream EOpEqual semantic value.
     */
    EOpEqual,

    /**
     * @brief Upstream EOpNotEqual semantic value.
     */
    EOpNotEqual,

    /**
     * @brief Upstream EOpVectorEqual semantic value.
     */
    EOpVectorEqual,

    /**
     * @brief Upstream EOpVectorNotEqual semantic value.
     */
    EOpVectorNotEqual,

    /**
     * @brief Upstream EOpLessThan semantic value.
     */
    EOpLessThan,

    /**
     * @brief Upstream EOpGreaterThan semantic value.
     */
    EOpGreaterThan,

    /**
     * @brief Upstream EOpLessThanEqual semantic value.
     */
    EOpLessThanEqual,

    /**
     * @brief Upstream EOpGreaterThanEqual semantic value.
     */
    EOpGreaterThanEqual,

    /**
     * @brief Upstream EOpComma semantic value.
     */
    EOpComma,

    /**
     * @brief Upstream EOpVectorTimesScalar semantic value.
     */
    EOpVectorTimesScalar,

    /**
     * @brief Upstream EOpVectorTimesMatrix semantic value.
     */
    EOpVectorTimesMatrix,

    /**
     * @brief Upstream EOpMatrixTimesVector semantic value.
     */
    EOpMatrixTimesVector,

    /**
     * @brief Upstream EOpMatrixTimesScalar semantic value.
     */
    EOpMatrixTimesScalar,

    /**
     * @brief Upstream EOpLogicalOr semantic value.
     */
    EOpLogicalOr,

    /**
     * @brief Upstream EOpLogicalXor semantic value.
     */
    EOpLogicalXor,

    /**
     * @brief Upstream EOpLogicalAnd semantic value.
     */
    EOpLogicalAnd,

    /**
     * @brief Upstream EOpIndexDirect semantic value.
     */
    EOpIndexDirect,

    /**
     * @brief Upstream EOpIndexIndirect semantic value.
     */
    EOpIndexIndirect,

    /**
     * @brief Upstream EOpIndexDirectStruct semantic value.
     */
    EOpIndexDirectStruct,

    /**
     * @brief Upstream EOpVectorSwizzle semantic value.
     */
    EOpVectorSwizzle,

    /**
     * @brief Upstream EOpMethod semantic value.
     */
    EOpMethod,

    /**
     * @brief Upstream EOpScoping semantic value.
     */
    EOpScoping,

    /**
     * @brief Upstream EOpRadians semantic value.
     */
    EOpRadians,

    /**
     * @brief Upstream EOpDegrees semantic value.
     */
    EOpDegrees,

    /**
     * @brief Upstream EOpSin semantic value.
     */
    EOpSin,

    /**
     * @brief Upstream EOpCos semantic value.
     */
    EOpCos,

    /**
     * @brief Upstream EOpTan semantic value.
     */
    EOpTan,

    /**
     * @brief Upstream EOpAsin semantic value.
     */
    EOpAsin,

    /**
     * @brief Upstream EOpAcos semantic value.
     */
    EOpAcos,

    /**
     * @brief Upstream EOpAtan semantic value.
     */
    EOpAtan,

    /**
     * @brief Upstream EOpSinh semantic value.
     */
    EOpSinh,

    /**
     * @brief Upstream EOpCosh semantic value.
     */
    EOpCosh,

    /**
     * @brief Upstream EOpTanh semantic value.
     */
    EOpTanh,

    /**
     * @brief Upstream EOpAsinh semantic value.
     */
    EOpAsinh,

    /**
     * @brief Upstream EOpAcosh semantic value.
     */
    EOpAcosh,

    /**
     * @brief Upstream EOpAtanh semantic value.
     */
    EOpAtanh,

    /**
     * @brief Upstream EOpPow semantic value.
     */
    EOpPow,

    /**
     * @brief Upstream EOpExp semantic value.
     */
    EOpExp,

    /**
     * @brief Upstream EOpLog semantic value.
     */
    EOpLog,

    /**
     * @brief Upstream EOpExp2 semantic value.
     */
    EOpExp2,

    /**
     * @brief Upstream EOpLog2 semantic value.
     */
    EOpLog2,

    /**
     * @brief Upstream EOpSqrt semantic value.
     */
    EOpSqrt,

    /**
     * @brief Upstream EOpInverseSqrt semantic value.
     */
    EOpInverseSqrt,

    /**
     * @brief Upstream EOpAbs semantic value.
     */
    EOpAbs,

    /**
     * @brief Upstream EOpSign semantic value.
     */
    EOpSign,

    /**
     * @brief Upstream EOpFloor semantic value.
     */
    EOpFloor,

    /**
     * @brief Upstream EOpTrunc semantic value.
     */
    EOpTrunc,

    /**
     * @brief Upstream EOpRound semantic value.
     */
    EOpRound,

    /**
     * @brief Upstream EOpRoundEven semantic value.
     */
    EOpRoundEven,

    /**
     * @brief Upstream EOpCeil semantic value.
     */
    EOpCeil,

    /**
     * @brief Upstream EOpFract semantic value.
     */
    EOpFract,

    /**
     * @brief Upstream EOpModf semantic value.
     */
    EOpModf,

    /**
     * @brief Upstream EOpMin semantic value.
     */
    EOpMin,

    /**
     * @brief Upstream EOpMax semantic value.
     */
    EOpMax,

    /**
     * @brief Upstream EOpClamp semantic value.
     */
    EOpClamp,

    /**
     * @brief Upstream EOpMix semantic value.
     */
    EOpMix,

    /**
     * @brief Upstream EOpStep semantic value.
     */
    EOpStep,

    /**
     * @brief Upstream EOpSmoothStep semantic value.
     */
    EOpSmoothStep,

    /**
     * @brief Upstream EOpIsNan semantic value.
     */
    EOpIsNan,

    /**
     * @brief Upstream EOpIsInf semantic value.
     */
    EOpIsInf,

    /**
     * @brief Upstream EOpFma semantic value.
     */
    EOpFma,

    /**
     * @brief Upstream EOpFrexp semantic value.
     */
    EOpFrexp,

    /**
     * @brief Upstream EOpLdexp semantic value.
     */
    EOpLdexp,

    /**
     * @brief Upstream EOpFloatBitsToInt semantic value.
     */
    EOpFloatBitsToInt,

    /**
     * @brief Upstream EOpFloatBitsToUint semantic value.
     */
    EOpFloatBitsToUint,

    /**
     * @brief Upstream EOpIntBitsToFloat semantic value.
     */
    EOpIntBitsToFloat,

    /**
     * @brief Upstream EOpUintBitsToFloat semantic value.
     */
    EOpUintBitsToFloat,

    /**
     * @brief Upstream EOpDoubleBitsToInt64 semantic value.
     */
    EOpDoubleBitsToInt64,

    /**
     * @brief Upstream EOpDoubleBitsToUint64 semantic value.
     */
    EOpDoubleBitsToUint64,

    /**
     * @brief Upstream EOpInt64BitsToDouble semantic value.
     */
    EOpInt64BitsToDouble,

    /**
     * @brief Upstream EOpUint64BitsToDouble semantic value.
     */
    EOpUint64BitsToDouble,

    /**
     * @brief Upstream EOpFloat16BitsToInt16 semantic value.
     */
    EOpFloat16BitsToInt16,

    /**
     * @brief Upstream EOpFloat16BitsToUint16 semantic value.
     */
    EOpFloat16BitsToUint16,

    /**
     * @brief Upstream EOpInt16BitsToFloat16 semantic value.
     */
    EOpInt16BitsToFloat16,

    /**
     * @brief Upstream EOpUint16BitsToFloat16 semantic value.
     */
    EOpUint16BitsToFloat16,

    /**
     * @brief Upstream EOpPackSnorm2x16 semantic value.
     */
    EOpPackSnorm2x16,

    /**
     * @brief Upstream EOpUnpackSnorm2x16 semantic value.
     */
    EOpUnpackSnorm2x16,

    /**
     * @brief Upstream EOpPackUnorm2x16 semantic value.
     */
    EOpPackUnorm2x16,

    /**
     * @brief Upstream EOpUnpackUnorm2x16 semantic value.
     */
    EOpUnpackUnorm2x16,

    /**
     * @brief Upstream EOpPackSnorm4x8 semantic value.
     */
    EOpPackSnorm4x8,

    /**
     * @brief Upstream EOpUnpackSnorm4x8 semantic value.
     */
    EOpUnpackSnorm4x8,

    /**
     * @brief Upstream EOpPackUnorm4x8 semantic value.
     */
    EOpPackUnorm4x8,

    /**
     * @brief Upstream EOpUnpackUnorm4x8 semantic value.
     */
    EOpUnpackUnorm4x8,

    /**
     * @brief Upstream EOpPackHalf2x16 semantic value.
     */
    EOpPackHalf2x16,

    /**
     * @brief Upstream EOpUnpackHalf2x16 semantic value.
     */
    EOpUnpackHalf2x16,

    /**
     * @brief Upstream EOpPackDouble2x32 semantic value.
     */
    EOpPackDouble2x32,

    /**
     * @brief Upstream EOpUnpackDouble2x32 semantic value.
     */
    EOpUnpackDouble2x32,

    /**
     * @brief Upstream EOpPackInt2x32 semantic value.
     */
    EOpPackInt2x32,

    /**
     * @brief Upstream EOpUnpackInt2x32 semantic value.
     */
    EOpUnpackInt2x32,

    /**
     * @brief Upstream EOpPackUint2x32 semantic value.
     */
    EOpPackUint2x32,

    /**
     * @brief Upstream EOpUnpackUint2x32 semantic value.
     */
    EOpUnpackUint2x32,

    /**
     * @brief Upstream EOpPackFloat2x16 semantic value.
     */
    EOpPackFloat2x16,

    /**
     * @brief Upstream EOpUnpackFloat2x16 semantic value.
     */
    EOpUnpackFloat2x16,

    /**
     * @brief Upstream EOpPackInt2x16 semantic value.
     */
    EOpPackInt2x16,

    /**
     * @brief Upstream EOpUnpackInt2x16 semantic value.
     */
    EOpUnpackInt2x16,

    /**
     * @brief Upstream EOpPackUint2x16 semantic value.
     */
    EOpPackUint2x16,

    /**
     * @brief Upstream EOpUnpackUint2x16 semantic value.
     */
    EOpUnpackUint2x16,

    /**
     * @brief Upstream EOpPackInt4x16 semantic value.
     */
    EOpPackInt4x16,

    /**
     * @brief Upstream EOpUnpackInt4x16 semantic value.
     */
    EOpUnpackInt4x16,

    /**
     * @brief Upstream EOpPackUint4x16 semantic value.
     */
    EOpPackUint4x16,

    /**
     * @brief Upstream EOpUnpackUint4x16 semantic value.
     */
    EOpUnpackUint4x16,

    /**
     * @brief Upstream EOpPack16 semantic value.
     */
    EOpPack16,

    /**
     * @brief Upstream EOpPack32 semantic value.
     */
    EOpPack32,

    /**
     * @brief Upstream EOpPack64 semantic value.
     */
    EOpPack64,

    /**
     * @brief Upstream EOpUnpack32 semantic value.
     */
    EOpUnpack32,

    /**
     * @brief Upstream EOpUnpack16 semantic value.
     */
    EOpUnpack16,

    /**
     * @brief Upstream EOpUnpack8 semantic value.
     */
    EOpUnpack8,

    /**
     * @brief Upstream EOpLength semantic value.
     */
    EOpLength,

    /**
     * @brief Upstream EOpDistance semantic value.
     */
    EOpDistance,

    /**
     * @brief Upstream EOpDot semantic value.
     */
    EOpDot,

    /**
     * @brief Upstream EOpCross semantic value.
     */
    EOpCross,

    /**
     * @brief Upstream EOpNormalize semantic value.
     */
    EOpNormalize,

    /**
     * @brief Upstream EOpFaceForward semantic value.
     */
    EOpFaceForward,

    /**
     * @brief Upstream EOpReflect semantic value.
     */
    EOpReflect,

    /**
     * @brief Upstream EOpRefract semantic value.
     */
    EOpRefract,

    /**
     * @brief Upstream EOpMin3 semantic value.
     */
    EOpMin3,

    /**
     * @brief Upstream EOpMax3 semantic value.
     */
    EOpMax3,

    /**
     * @brief Upstream EOpMid3 semantic value.
     */
    EOpMid3,

    /**
     * @brief Upstream EOpDPdx semantic value.
     */
    EOpDPdx,

    /**
     * @brief Upstream EOpDPdy semantic value.
     */
    EOpDPdy,

    /**
     * @brief Upstream EOpFwidth semantic value.
     */
    EOpFwidth,

    /**
     * @brief Upstream EOpDPdxFine semantic value.
     */
    EOpDPdxFine,

    /**
     * @brief Upstream EOpDPdyFine semantic value.
     */
    EOpDPdyFine,

    /**
     * @brief Upstream EOpFwidthFine semantic value.
     */
    EOpFwidthFine,

    /**
     * @brief Upstream EOpDPdxCoarse semantic value.
     */
    EOpDPdxCoarse,

    /**
     * @brief Upstream EOpDPdyCoarse semantic value.
     */
    EOpDPdyCoarse,

    /**
     * @brief Upstream EOpFwidthCoarse semantic value.
     */
    EOpFwidthCoarse,

    /**
     * @brief Upstream EOpInterpolateAtCentroid semantic value.
     */
    EOpInterpolateAtCentroid,

    /**
     * @brief Upstream EOpInterpolateAtSample semantic value.
     */
    EOpInterpolateAtSample,

    /**
     * @brief Upstream EOpInterpolateAtOffset semantic value.
     */
    EOpInterpolateAtOffset,

    /**
     * @brief Upstream EOpInterpolateAtVertex semantic value.
     */
    EOpInterpolateAtVertex,

    /**
     * @brief Upstream EOpMatrixTimesMatrix semantic value.
     */
    EOpMatrixTimesMatrix,

    /**
     * @brief Upstream EOpOuterProduct semantic value.
     */
    EOpOuterProduct,

    /**
     * @brief Upstream EOpDeterminant semantic value.
     */
    EOpDeterminant,

    /**
     * @brief Upstream EOpMatrixInverse semantic value.
     */
    EOpMatrixInverse,

    /**
     * @brief Upstream EOpTranspose semantic value.
     */
    EOpTranspose,

    /**
     * @brief Upstream EOpFtransform semantic value.
     */
    EOpFtransform,

    /**
     * @brief Upstream EOpNoise semantic value.
     */
    EOpNoise,

    /**
     * @brief Upstream EOpEmitVertex semantic value.
     */
    EOpEmitVertex,

    /**
     * @brief Upstream EOpEndPrimitive semantic value.
     */
    EOpEndPrimitive,

    /**
     * @brief Upstream EOpEmitStreamVertex semantic value.
     */
    EOpEmitStreamVertex,

    /**
     * @brief Upstream EOpEndStreamPrimitive semantic value.
     */
    EOpEndStreamPrimitive,

    /**
     * @brief Upstream EOpBarrier semantic value.
     */
    EOpBarrier,

    /**
     * @brief Upstream EOpMemoryBarrier semantic value.
     */
    EOpMemoryBarrier,

    /**
     * @brief Upstream EOpMemoryBarrierAtomicCounter semantic value.
     */
    EOpMemoryBarrierAtomicCounter,

    /**
     * @brief Upstream EOpMemoryBarrierBuffer semantic value.
     */
    EOpMemoryBarrierBuffer,

    /**
     * @brief Upstream EOpMemoryBarrierImage semantic value.
     */
    EOpMemoryBarrierImage,

    /**
     * @brief Upstream EOpMemoryBarrierShared semantic value.
     */
    EOpMemoryBarrierShared,

    /**
     * @brief Upstream EOpGroupMemoryBarrier semantic value.
     */
    EOpGroupMemoryBarrier,

    /**
     * @brief Upstream EOpBallot semantic value.
     */
    EOpBallot,

    /**
     * @brief Upstream EOpReadInvocation semantic value.
     */
    EOpReadInvocation,

    /**
     * @brief Upstream EOpReadFirstInvocation semantic value.
     */
    EOpReadFirstInvocation,

    /**
     * @brief Upstream EOpAnyInvocation semantic value.
     */
    EOpAnyInvocation,

    /**
     * @brief Upstream EOpAllInvocations semantic value.
     */
    EOpAllInvocations,

    /**
     * @brief Upstream EOpAllInvocationsEqual semantic value.
     */
    EOpAllInvocationsEqual,

    /**
     * @brief Upstream EOpSubgroupGuardStart semantic value.
     */
    EOpSubgroupGuardStart,

    /**
     * @brief Upstream EOpSubgroupBarrier semantic value.
     */
    EOpSubgroupBarrier,

    /**
     * @brief Upstream EOpSubgroupMemoryBarrier semantic value.
     */
    EOpSubgroupMemoryBarrier,

    /**
     * @brief Upstream EOpSubgroupMemoryBarrierBuffer semantic value.
     */
    EOpSubgroupMemoryBarrierBuffer,

    /**
     * @brief Upstream EOpSubgroupMemoryBarrierImage semantic value.
     */
    EOpSubgroupMemoryBarrierImage,

    /**
     * @brief Upstream EOpSubgroupMemoryBarrierShared semantic value.
     */
    EOpSubgroupMemoryBarrierShared,

    /**
     * @brief Upstream EOpSubgroupElect semantic value.
     */
    EOpSubgroupElect,

    /**
     * @brief Upstream EOpSubgroupAll semantic value.
     */
    EOpSubgroupAll,

    /**
     * @brief Upstream EOpSubgroupAny semantic value.
     */
    EOpSubgroupAny,

    /**
     * @brief Upstream EOpSubgroupAllEqual semantic value.
     */
    EOpSubgroupAllEqual,

    /**
     * @brief Upstream EOpSubgroupBroadcast semantic value.
     */
    EOpSubgroupBroadcast,

    /**
     * @brief Upstream EOpSubgroupBroadcastFirst semantic value.
     */
    EOpSubgroupBroadcastFirst,

    /**
     * @brief Upstream EOpSubgroupBallot semantic value.
     */
    EOpSubgroupBallot,

    /**
     * @brief Upstream EOpSubgroupInverseBallot semantic value.
     */
    EOpSubgroupInverseBallot,

    /**
     * @brief Upstream EOpSubgroupBallotBitExtract semantic value.
     */
    EOpSubgroupBallotBitExtract,

    /**
     * @brief Upstream EOpSubgroupBallotBitCount semantic value.
     */
    EOpSubgroupBallotBitCount,

    /**
     * @brief Upstream EOpSubgroupBallotInclusiveBitCount semantic value.
     */
    EOpSubgroupBallotInclusiveBitCount,

    /**
     * @brief Upstream EOpSubgroupBallotExclusiveBitCount semantic value.
     */
    EOpSubgroupBallotExclusiveBitCount,

    /**
     * @brief Upstream EOpSubgroupBallotFindLSB semantic value.
     */
    EOpSubgroupBallotFindLSB,

    /**
     * @brief Upstream EOpSubgroupBallotFindMSB semantic value.
     */
    EOpSubgroupBallotFindMSB,

    /**
     * @brief Upstream EOpSubgroupShuffle semantic value.
     */
    EOpSubgroupShuffle,

    /**
     * @brief Upstream EOpSubgroupShuffleXor semantic value.
     */
    EOpSubgroupShuffleXor,

    /**
     * @brief Upstream EOpSubgroupShuffleUp semantic value.
     */
    EOpSubgroupShuffleUp,

    /**
     * @brief Upstream EOpSubgroupShuffleDown semantic value.
     */
    EOpSubgroupShuffleDown,

    /**
     * @brief Upstream EOpSubgroupRotate semantic value.
     */
    EOpSubgroupRotate,

    /**
     * @brief Upstream EOpSubgroupClusteredRotate semantic value.
     */
    EOpSubgroupClusteredRotate,

    /**
     * @brief Upstream EOpSubgroupAdd semantic value.
     */
    EOpSubgroupAdd,

    /**
     * @brief Upstream EOpSubgroupMul semantic value.
     */
    EOpSubgroupMul,

    /**
     * @brief Upstream EOpSubgroupMin semantic value.
     */
    EOpSubgroupMin,

    /**
     * @brief Upstream EOpSubgroupMax semantic value.
     */
    EOpSubgroupMax,

    /**
     * @brief Upstream EOpSubgroupAnd semantic value.
     */
    EOpSubgroupAnd,

    /**
     * @brief Upstream EOpSubgroupOr semantic value.
     */
    EOpSubgroupOr,

    /**
     * @brief Upstream EOpSubgroupXor semantic value.
     */
    EOpSubgroupXor,

    /**
     * @brief Upstream EOpSubgroupInclusiveAdd semantic value.
     */
    EOpSubgroupInclusiveAdd,

    /**
     * @brief Upstream EOpSubgroupInclusiveMul semantic value.
     */
    EOpSubgroupInclusiveMul,

    /**
     * @brief Upstream EOpSubgroupInclusiveMin semantic value.
     */
    EOpSubgroupInclusiveMin,

    /**
     * @brief Upstream EOpSubgroupInclusiveMax semantic value.
     */
    EOpSubgroupInclusiveMax,

    /**
     * @brief Upstream EOpSubgroupInclusiveAnd semantic value.
     */
    EOpSubgroupInclusiveAnd,

    /**
     * @brief Upstream EOpSubgroupInclusiveOr semantic value.
     */
    EOpSubgroupInclusiveOr,

    /**
     * @brief Upstream EOpSubgroupInclusiveXor semantic value.
     */
    EOpSubgroupInclusiveXor,

    /**
     * @brief Upstream EOpSubgroupExclusiveAdd semantic value.
     */
    EOpSubgroupExclusiveAdd,

    /**
     * @brief Upstream EOpSubgroupExclusiveMul semantic value.
     */
    EOpSubgroupExclusiveMul,

    /**
     * @brief Upstream EOpSubgroupExclusiveMin semantic value.
     */
    EOpSubgroupExclusiveMin,

    /**
     * @brief Upstream EOpSubgroupExclusiveMax semantic value.
     */
    EOpSubgroupExclusiveMax,

    /**
     * @brief Upstream EOpSubgroupExclusiveAnd semantic value.
     */
    EOpSubgroupExclusiveAnd,

    /**
     * @brief Upstream EOpSubgroupExclusiveOr semantic value.
     */
    EOpSubgroupExclusiveOr,

    /**
     * @brief Upstream EOpSubgroupExclusiveXor semantic value.
     */
    EOpSubgroupExclusiveXor,

    /**
     * @brief Upstream EOpSubgroupClusteredAdd semantic value.
     */
    EOpSubgroupClusteredAdd,

    /**
     * @brief Upstream EOpSubgroupClusteredMul semantic value.
     */
    EOpSubgroupClusteredMul,

    /**
     * @brief Upstream EOpSubgroupClusteredMin semantic value.
     */
    EOpSubgroupClusteredMin,

    /**
     * @brief Upstream EOpSubgroupClusteredMax semantic value.
     */
    EOpSubgroupClusteredMax,

    /**
     * @brief Upstream EOpSubgroupClusteredAnd semantic value.
     */
    EOpSubgroupClusteredAnd,

    /**
     * @brief Upstream EOpSubgroupClusteredOr semantic value.
     */
    EOpSubgroupClusteredOr,

    /**
     * @brief Upstream EOpSubgroupClusteredXor semantic value.
     */
    EOpSubgroupClusteredXor,

    /**
     * @brief Upstream EOpSubgroupQuadBroadcast semantic value.
     */
    EOpSubgroupQuadBroadcast,

    /**
     * @brief Upstream EOpSubgroupQuadSwapHorizontal semantic value.
     */
    EOpSubgroupQuadSwapHorizontal,

    /**
     * @brief Upstream EOpSubgroupQuadSwapVertical semantic value.
     */
    EOpSubgroupQuadSwapVertical,

    /**
     * @brief Upstream EOpSubgroupQuadSwapDiagonal semantic value.
     */
    EOpSubgroupQuadSwapDiagonal,

    /**
     * @brief Upstream EOpSubgroupQuadAll semantic value.
     */
    EOpSubgroupQuadAll,

    /**
     * @brief Upstream EOpSubgroupQuadAny semantic value.
     */
    EOpSubgroupQuadAny,

    /**
     * @brief Upstream EOpSubgroupPartition semantic value.
     */
    EOpSubgroupPartition,

    /**
     * @brief Upstream EOpSubgroupPartitionedAdd semantic value.
     */
    EOpSubgroupPartitionedAdd,

    /**
     * @brief Upstream EOpSubgroupPartitionedMul semantic value.
     */
    EOpSubgroupPartitionedMul,

    /**
     * @brief Upstream EOpSubgroupPartitionedMin semantic value.
     */
    EOpSubgroupPartitionedMin,

    /**
     * @brief Upstream EOpSubgroupPartitionedMax semantic value.
     */
    EOpSubgroupPartitionedMax,

    /**
     * @brief Upstream EOpSubgroupPartitionedAnd semantic value.
     */
    EOpSubgroupPartitionedAnd,

    /**
     * @brief Upstream EOpSubgroupPartitionedOr semantic value.
     */
    EOpSubgroupPartitionedOr,

    /**
     * @brief Upstream EOpSubgroupPartitionedXor semantic value.
     */
    EOpSubgroupPartitionedXor,

    /**
     * @brief Upstream EOpSubgroupPartitionedInclusiveAdd semantic value.
     */
    EOpSubgroupPartitionedInclusiveAdd,

    /**
     * @brief Upstream EOpSubgroupPartitionedInclusiveMul semantic value.
     */
    EOpSubgroupPartitionedInclusiveMul,

    /**
     * @brief Upstream EOpSubgroupPartitionedInclusiveMin semantic value.
     */
    EOpSubgroupPartitionedInclusiveMin,

    /**
     * @brief Upstream EOpSubgroupPartitionedInclusiveMax semantic value.
     */
    EOpSubgroupPartitionedInclusiveMax,

    /**
     * @brief Upstream EOpSubgroupPartitionedInclusiveAnd semantic value.
     */
    EOpSubgroupPartitionedInclusiveAnd,

    /**
     * @brief Upstream EOpSubgroupPartitionedInclusiveOr semantic value.
     */
    EOpSubgroupPartitionedInclusiveOr,

    /**
     * @brief Upstream EOpSubgroupPartitionedInclusiveXor semantic value.
     */
    EOpSubgroupPartitionedInclusiveXor,

    /**
     * @brief Upstream EOpSubgroupPartitionedExclusiveAdd semantic value.
     */
    EOpSubgroupPartitionedExclusiveAdd,

    /**
     * @brief Upstream EOpSubgroupPartitionedExclusiveMul semantic value.
     */
    EOpSubgroupPartitionedExclusiveMul,

    /**
     * @brief Upstream EOpSubgroupPartitionedExclusiveMin semantic value.
     */
    EOpSubgroupPartitionedExclusiveMin,

    /**
     * @brief Upstream EOpSubgroupPartitionedExclusiveMax semantic value.
     */
    EOpSubgroupPartitionedExclusiveMax,

    /**
     * @brief Upstream EOpSubgroupPartitionedExclusiveAnd semantic value.
     */
    EOpSubgroupPartitionedExclusiveAnd,

    /**
     * @brief Upstream EOpSubgroupPartitionedExclusiveOr semantic value.
     */
    EOpSubgroupPartitionedExclusiveOr,

    /**
     * @brief Upstream EOpSubgroupPartitionedExclusiveXor semantic value.
     */
    EOpSubgroupPartitionedExclusiveXor,

    /**
     * @brief Upstream EOpSubgroupGuardStop semantic value.
     */
    EOpSubgroupGuardStop,

    /**
     * @brief Upstream EOpDotPackedEXT semantic value.
     */
    EOpDotPackedEXT,

    /**
     * @brief Upstream EOpDotAccSatEXT semantic value.
     */
    EOpDotAccSatEXT,

    /**
     * @brief Upstream EOpDotPackedAccSatEXT semantic value.
     */
    EOpDotPackedAccSatEXT,

    /**
     * @brief Upstream EOpMinInvocations semantic value.
     */
    EOpMinInvocations,

    /**
     * @brief Upstream EOpMaxInvocations semantic value.
     */
    EOpMaxInvocations,

    /**
     * @brief Upstream EOpAddInvocations semantic value.
     */
    EOpAddInvocations,

    /**
     * @brief Upstream EOpMinInvocationsNonUniform semantic value.
     */
    EOpMinInvocationsNonUniform,

    /**
     * @brief Upstream EOpMaxInvocationsNonUniform semantic value.
     */
    EOpMaxInvocationsNonUniform,

    /**
     * @brief Upstream EOpAddInvocationsNonUniform semantic value.
     */
    EOpAddInvocationsNonUniform,

    /**
     * @brief Upstream EOpMinInvocationsInclusiveScan semantic value.
     */
    EOpMinInvocationsInclusiveScan,

    /**
     * @brief Upstream EOpMaxInvocationsInclusiveScan semantic value.
     */
    EOpMaxInvocationsInclusiveScan,

    /**
     * @brief Upstream EOpAddInvocationsInclusiveScan semantic value.
     */
    EOpAddInvocationsInclusiveScan,

    /**
     * @brief Upstream EOpMinInvocationsInclusiveScanNonUniform semantic value.
     */
    EOpMinInvocationsInclusiveScanNonUniform,

    /**
     * @brief Upstream EOpMaxInvocationsInclusiveScanNonUniform semantic value.
     */
    EOpMaxInvocationsInclusiveScanNonUniform,

    /**
     * @brief Upstream EOpAddInvocationsInclusiveScanNonUniform semantic value.
     */
    EOpAddInvocationsInclusiveScanNonUniform,

    /**
     * @brief Upstream EOpMinInvocationsExclusiveScan semantic value.
     */
    EOpMinInvocationsExclusiveScan,

    /**
     * @brief Upstream EOpMaxInvocationsExclusiveScan semantic value.
     */
    EOpMaxInvocationsExclusiveScan,

    /**
     * @brief Upstream EOpAddInvocationsExclusiveScan semantic value.
     */
    EOpAddInvocationsExclusiveScan,

    /**
     * @brief Upstream EOpMinInvocationsExclusiveScanNonUniform semantic value.
     */
    EOpMinInvocationsExclusiveScanNonUniform,

    /**
     * @brief Upstream EOpMaxInvocationsExclusiveScanNonUniform semantic value.
     */
    EOpMaxInvocationsExclusiveScanNonUniform,

    /**
     * @brief Upstream EOpAddInvocationsExclusiveScanNonUniform semantic value.
     */
    EOpAddInvocationsExclusiveScanNonUniform,

    /**
     * @brief Upstream EOpSwizzleInvocations semantic value.
     */
    EOpSwizzleInvocations,

    /**
     * @brief Upstream EOpSwizzleInvocationsMasked semantic value.
     */
    EOpSwizzleInvocationsMasked,

    /**
     * @brief Upstream EOpWriteInvocation semantic value.
     */
    EOpWriteInvocation,

    /**
     * @brief Upstream EOpMbcnt semantic value.
     */
    EOpMbcnt,

    /**
     * @brief Upstream EOpCubeFaceIndex semantic value.
     */
    EOpCubeFaceIndex,

    /**
     * @brief Upstream EOpCubeFaceCoord semantic value.
     */
    EOpCubeFaceCoord,

    /**
     * @brief Upstream EOpTime semantic value.
     */
    EOpTime,

    /**
     * @brief Upstream EOpAtomicAdd semantic value.
     */
    EOpAtomicAdd,

    /**
     * @brief Upstream EOpAtomicSubtract semantic value.
     */
    EOpAtomicSubtract,

    /**
     * @brief Upstream EOpAtomicMin semantic value.
     */
    EOpAtomicMin,

    /**
     * @brief Upstream EOpAtomicMax semantic value.
     */
    EOpAtomicMax,

    /**
     * @brief Upstream EOpAtomicAnd semantic value.
     */
    EOpAtomicAnd,

    /**
     * @brief Upstream EOpAtomicOr semantic value.
     */
    EOpAtomicOr,

    /**
     * @brief Upstream EOpAtomicXor semantic value.
     */
    EOpAtomicXor,

    /**
     * @brief Upstream EOpAtomicExchange semantic value.
     */
    EOpAtomicExchange,

    /**
     * @brief Upstream EOpAtomicCompSwap semantic value.
     */
    EOpAtomicCompSwap,

    /**
     * @brief Upstream EOpAtomicLoad semantic value.
     */
    EOpAtomicLoad,

    /**
     * @brief Upstream EOpAtomicStore semantic value.
     */
    EOpAtomicStore,

    /**
     * @brief Upstream EOpAtomicCounterIncrement semantic value.
     */
    EOpAtomicCounterIncrement,

    /**
     * @brief Upstream EOpAtomicCounterDecrement semantic value.
     */
    EOpAtomicCounterDecrement,

    /**
     * @brief Upstream EOpAtomicCounter semantic value.
     */
    EOpAtomicCounter,

    /**
     * @brief Upstream EOpAtomicCounterAdd semantic value.
     */
    EOpAtomicCounterAdd,

    /**
     * @brief Upstream EOpAtomicCounterSubtract semantic value.
     */
    EOpAtomicCounterSubtract,

    /**
     * @brief Upstream EOpAtomicCounterMin semantic value.
     */
    EOpAtomicCounterMin,

    /**
     * @brief Upstream EOpAtomicCounterMax semantic value.
     */
    EOpAtomicCounterMax,

    /**
     * @brief Upstream EOpAtomicCounterAnd semantic value.
     */
    EOpAtomicCounterAnd,

    /**
     * @brief Upstream EOpAtomicCounterOr semantic value.
     */
    EOpAtomicCounterOr,

    /**
     * @brief Upstream EOpAtomicCounterXor semantic value.
     */
    EOpAtomicCounterXor,

    /**
     * @brief Upstream EOpAtomicCounterExchange semantic value.
     */
    EOpAtomicCounterExchange,

    /**
     * @brief Upstream EOpAtomicCounterCompSwap semantic value.
     */
    EOpAtomicCounterCompSwap,

    /**
     * @brief Upstream EOpAny semantic value.
     */
    EOpAny,

    /**
     * @brief Upstream EOpAll semantic value.
     */
    EOpAll,

    /**
     * @brief Upstream EOpCooperativeMatrixLoad semantic value.
     */
    EOpCooperativeMatrixLoad,

    /**
     * @brief Upstream EOpCooperativeMatrixStore semantic value.
     */
    EOpCooperativeMatrixStore,

    /**
     * @brief Upstream EOpCooperativeMatrixMulAdd semantic value.
     */
    EOpCooperativeMatrixMulAdd,

    /**
     * @brief Upstream EOpCooperativeMatrixLoadNV semantic value.
     */
    EOpCooperativeMatrixLoadNV,

    /**
     * @brief Upstream EOpCooperativeMatrixStoreNV semantic value.
     */
    EOpCooperativeMatrixStoreNV,

    /**
     * @brief Upstream EOpCooperativeMatrixLoadTensorNV semantic value.
     */
    EOpCooperativeMatrixLoadTensorNV,

    /**
     * @brief Upstream EOpCooperativeMatrixStoreTensorNV semantic value.
     */
    EOpCooperativeMatrixStoreTensorNV,

    /**
     * @brief Upstream EOpCooperativeMatrixMulAddNV semantic value.
     */
    EOpCooperativeMatrixMulAddNV,

    /**
     * @brief Upstream EOpCooperativeMatrixReduceNV semantic value.
     */
    EOpCooperativeMatrixReduceNV,

    /**
     * @brief Upstream EOpCooperativeMatrixPerElementOpNV semantic value.
     */
    EOpCooperativeMatrixPerElementOpNV,

    /**
     * @brief Upstream EOpCooperativeMatrixTransposeNV semantic value.
     */
    EOpCooperativeMatrixTransposeNV,

    /**
     * @brief Upstream EOpCreateTensorLayoutNV semantic value.
     */
    EOpCreateTensorLayoutNV,

    /**
     * @brief Upstream EOpTensorLayoutSetBlockSizeNV semantic value.
     */
    EOpTensorLayoutSetBlockSizeNV,

    /**
     * @brief Upstream EOpTensorLayoutSetDimensionNV semantic value.
     */
    EOpTensorLayoutSetDimensionNV,

    /**
     * @brief Upstream EOpTensorLayoutSetStrideNV semantic value.
     */
    EOpTensorLayoutSetStrideNV,

    /**
     * @brief Upstream EOpTensorLayoutSliceNV semantic value.
     */
    EOpTensorLayoutSliceNV,

    /**
     * @brief Upstream EOpTensorLayoutSetClampValueNV semantic value.
     */
    EOpTensorLayoutSetClampValueNV,

    /**
     * @brief Upstream EOpCreateTensorViewNV semantic value.
     */
    EOpCreateTensorViewNV,

    /**
     * @brief Upstream EOpTensorViewSetDimensionNV semantic value.
     */
    EOpTensorViewSetDimensionNV,

    /**
     * @brief Upstream EOpTensorViewSetStrideNV semantic value.
     */
    EOpTensorViewSetStrideNV,

    /**
     * @brief Upstream EOpTensorViewSetClipNV semantic value.
     */
    EOpTensorViewSetClipNV,

    /**
     * @brief Upstream EOpCooperativeVectorMatMulNV semantic value.
     */
    EOpCooperativeVectorMatMulNV,

    /**
     * @brief Upstream EOpCooperativeVectorMatMulAddNV semantic value.
     */
    EOpCooperativeVectorMatMulAddNV,

    /**
     * @brief Upstream EOpCooperativeVectorLoadNV semantic value.
     */
    EOpCooperativeVectorLoadNV,

    /**
     * @brief Upstream EOpCooperativeVectorStoreNV semantic value.
     */
    EOpCooperativeVectorStoreNV,

    /**
     * @brief Upstream EOpCooperativeVectorOuterProductAccumulateNV semantic value.
     */
    EOpCooperativeVectorOuterProductAccumulateNV,

    /**
     * @brief Upstream EOpCooperativeVectorReduceSumAccumulateNV semantic value.
     */
    EOpCooperativeVectorReduceSumAccumulateNV,

    /**
     * @brief Upstream EOpTensorReadARM semantic value.
     */
    EOpTensorReadARM,

    /**
     * @brief Upstream EOpTensorWriteARM semantic value.
     */
    EOpTensorWriteARM,

    /**
     * @brief Upstream EOpTensorSizeARM semantic value.
     */
    EOpTensorSizeARM,

    /**
     * @brief Upstream EOpBeginInvocationInterlock semantic value.
     */
    EOpBeginInvocationInterlock,

    /**
     * @brief Upstream EOpEndInvocationInterlock semantic value.
     */
    EOpEndInvocationInterlock,

    /**
     * @brief Upstream EOpIsHelperInvocation semantic value.
     */
    EOpIsHelperInvocation,

    /**
     * @brief Upstream EOpDebugPrintf semantic value.
     */
    EOpDebugPrintf,

    /**
     * @brief Upstream EOpKill semantic value.
     */
    EOpKill,

    /**
     * @brief Upstream EOpTerminateInvocation semantic value.
     */
    EOpTerminateInvocation,

    /**
     * @brief Upstream EOpDemote semantic value.
     */
    EOpDemote,

    /**
     * @brief Upstream EOpTerminateRayKHR semantic value.
     */
    EOpTerminateRayKHR,

    /**
     * @brief Upstream EOpIgnoreIntersectionKHR semantic value.
     */
    EOpIgnoreIntersectionKHR,

    /**
     * @brief Upstream EOpReturn semantic value.
     */
    EOpReturn,

    /**
     * @brief Upstream EOpBreak semantic value.
     */
    EOpBreak,

    /**
     * @brief Upstream EOpContinue semantic value.
     */
    EOpContinue,

    /**
     * @brief Upstream EOpCase semantic value.
     */
    EOpCase,

    /**
     * @brief Upstream EOpDefault semantic value.
     */
    EOpDefault,

    /**
     * @brief Upstream EOpConstructGuardStart semantic value.
     */
    EOpConstructGuardStart,

    /**
     * @brief Upstream EOpConstructInt semantic value.
     */
    EOpConstructInt,

    /**
     * @brief Upstream EOpConstructUint semantic value.
     */
    EOpConstructUint,

    /**
     * @brief Upstream EOpConstructInt8 semantic value.
     */
    EOpConstructInt8,

    /**
     * @brief Upstream EOpConstructUint8 semantic value.
     */
    EOpConstructUint8,

    /**
     * @brief Upstream EOpConstructInt16 semantic value.
     */
    EOpConstructInt16,

    /**
     * @brief Upstream EOpConstructUint16 semantic value.
     */
    EOpConstructUint16,

    /**
     * @brief Upstream EOpConstructInt64 semantic value.
     */
    EOpConstructInt64,

    /**
     * @brief Upstream EOpConstructUint64 semantic value.
     */
    EOpConstructUint64,

    /**
     * @brief Upstream EOpConstructBool semantic value.
     */
    EOpConstructBool,

    /**
     * @brief Upstream EOpConstructFloat semantic value.
     */
    EOpConstructFloat,

    /**
     * @brief Upstream EOpConstructDouble semantic value.
     */
    EOpConstructDouble,

    /**
     * @brief Upstream EOpConstructVec2 semantic value.
     */
    EOpConstructVec2,

    /**
     * @brief Upstream EOpConstructVec3 semantic value.
     */
    EOpConstructVec3,

    /**
     * @brief Upstream EOpConstructVec4 semantic value.
     */
    EOpConstructVec4,

    /**
     * @brief Upstream EOpConstructMat2x2 semantic value.
     */
    EOpConstructMat2x2,

    /**
     * @brief Upstream EOpConstructMat2x3 semantic value.
     */
    EOpConstructMat2x3,

    /**
     * @brief Upstream EOpConstructMat2x4 semantic value.
     */
    EOpConstructMat2x4,

    /**
     * @brief Upstream EOpConstructMat3x2 semantic value.
     */
    EOpConstructMat3x2,

    /**
     * @brief Upstream EOpConstructMat3x3 semantic value.
     */
    EOpConstructMat3x3,

    /**
     * @brief Upstream EOpConstructMat3x4 semantic value.
     */
    EOpConstructMat3x4,

    /**
     * @brief Upstream EOpConstructMat4x2 semantic value.
     */
    EOpConstructMat4x2,

    /**
     * @brief Upstream EOpConstructMat4x3 semantic value.
     */
    EOpConstructMat4x3,

    /**
     * @brief Upstream EOpConstructMat4x4 semantic value.
     */
    EOpConstructMat4x4,

    /**
     * @brief Upstream EOpConstructDVec2 semantic value.
     */
    EOpConstructDVec2,

    /**
     * @brief Upstream EOpConstructDVec3 semantic value.
     */
    EOpConstructDVec3,

    /**
     * @brief Upstream EOpConstructDVec4 semantic value.
     */
    EOpConstructDVec4,

    /**
     * @brief Upstream EOpConstructBVec2 semantic value.
     */
    EOpConstructBVec2,

    /**
     * @brief Upstream EOpConstructBVec3 semantic value.
     */
    EOpConstructBVec3,

    /**
     * @brief Upstream EOpConstructBVec4 semantic value.
     */
    EOpConstructBVec4,

    /**
     * @brief Upstream EOpConstructI8Vec2 semantic value.
     */
    EOpConstructI8Vec2,

    /**
     * @brief Upstream EOpConstructI8Vec3 semantic value.
     */
    EOpConstructI8Vec3,

    /**
     * @brief Upstream EOpConstructI8Vec4 semantic value.
     */
    EOpConstructI8Vec4,

    /**
     * @brief Upstream EOpConstructU8Vec2 semantic value.
     */
    EOpConstructU8Vec2,

    /**
     * @brief Upstream EOpConstructU8Vec3 semantic value.
     */
    EOpConstructU8Vec3,

    /**
     * @brief Upstream EOpConstructU8Vec4 semantic value.
     */
    EOpConstructU8Vec4,

    /**
     * @brief Upstream EOpConstructI16Vec2 semantic value.
     */
    EOpConstructI16Vec2,

    /**
     * @brief Upstream EOpConstructI16Vec3 semantic value.
     */
    EOpConstructI16Vec3,

    /**
     * @brief Upstream EOpConstructI16Vec4 semantic value.
     */
    EOpConstructI16Vec4,

    /**
     * @brief Upstream EOpConstructU16Vec2 semantic value.
     */
    EOpConstructU16Vec2,

    /**
     * @brief Upstream EOpConstructU16Vec3 semantic value.
     */
    EOpConstructU16Vec3,

    /**
     * @brief Upstream EOpConstructU16Vec4 semantic value.
     */
    EOpConstructU16Vec4,

    /**
     * @brief Upstream EOpConstructIVec2 semantic value.
     */
    EOpConstructIVec2,

    /**
     * @brief Upstream EOpConstructIVec3 semantic value.
     */
    EOpConstructIVec3,

    /**
     * @brief Upstream EOpConstructIVec4 semantic value.
     */
    EOpConstructIVec4,

    /**
     * @brief Upstream EOpConstructUVec2 semantic value.
     */
    EOpConstructUVec2,

    /**
     * @brief Upstream EOpConstructUVec3 semantic value.
     */
    EOpConstructUVec3,

    /**
     * @brief Upstream EOpConstructUVec4 semantic value.
     */
    EOpConstructUVec4,

    /**
     * @brief Upstream EOpConstructI64Vec2 semantic value.
     */
    EOpConstructI64Vec2,

    /**
     * @brief Upstream EOpConstructI64Vec3 semantic value.
     */
    EOpConstructI64Vec3,

    /**
     * @brief Upstream EOpConstructI64Vec4 semantic value.
     */
    EOpConstructI64Vec4,

    /**
     * @brief Upstream EOpConstructU64Vec2 semantic value.
     */
    EOpConstructU64Vec2,

    /**
     * @brief Upstream EOpConstructU64Vec3 semantic value.
     */
    EOpConstructU64Vec3,

    /**
     * @brief Upstream EOpConstructU64Vec4 semantic value.
     */
    EOpConstructU64Vec4,

    /**
     * @brief Upstream EOpConstructDMat2x2 semantic value.
     */
    EOpConstructDMat2x2,

    /**
     * @brief Upstream EOpConstructDMat2x3 semantic value.
     */
    EOpConstructDMat2x3,

    /**
     * @brief Upstream EOpConstructDMat2x4 semantic value.
     */
    EOpConstructDMat2x4,

    /**
     * @brief Upstream EOpConstructDMat3x2 semantic value.
     */
    EOpConstructDMat3x2,

    /**
     * @brief Upstream EOpConstructDMat3x3 semantic value.
     */
    EOpConstructDMat3x3,

    /**
     * @brief Upstream EOpConstructDMat3x4 semantic value.
     */
    EOpConstructDMat3x4,

    /**
     * @brief Upstream EOpConstructDMat4x2 semantic value.
     */
    EOpConstructDMat4x2,

    /**
     * @brief Upstream EOpConstructDMat4x3 semantic value.
     */
    EOpConstructDMat4x3,

    /**
     * @brief Upstream EOpConstructDMat4x4 semantic value.
     */
    EOpConstructDMat4x4,

    /**
     * @brief Upstream EOpConstructIMat2x2 semantic value.
     */
    EOpConstructIMat2x2,

    /**
     * @brief Upstream EOpConstructIMat2x3 semantic value.
     */
    EOpConstructIMat2x3,

    /**
     * @brief Upstream EOpConstructIMat2x4 semantic value.
     */
    EOpConstructIMat2x4,

    /**
     * @brief Upstream EOpConstructIMat3x2 semantic value.
     */
    EOpConstructIMat3x2,

    /**
     * @brief Upstream EOpConstructIMat3x3 semantic value.
     */
    EOpConstructIMat3x3,

    /**
     * @brief Upstream EOpConstructIMat3x4 semantic value.
     */
    EOpConstructIMat3x4,

    /**
     * @brief Upstream EOpConstructIMat4x2 semantic value.
     */
    EOpConstructIMat4x2,

    /**
     * @brief Upstream EOpConstructIMat4x3 semantic value.
     */
    EOpConstructIMat4x3,

    /**
     * @brief Upstream EOpConstructIMat4x4 semantic value.
     */
    EOpConstructIMat4x4,

    /**
     * @brief Upstream EOpConstructUMat2x2 semantic value.
     */
    EOpConstructUMat2x2,

    /**
     * @brief Upstream EOpConstructUMat2x3 semantic value.
     */
    EOpConstructUMat2x3,

    /**
     * @brief Upstream EOpConstructUMat2x4 semantic value.
     */
    EOpConstructUMat2x4,

    /**
     * @brief Upstream EOpConstructUMat3x2 semantic value.
     */
    EOpConstructUMat3x2,

    /**
     * @brief Upstream EOpConstructUMat3x3 semantic value.
     */
    EOpConstructUMat3x3,

    /**
     * @brief Upstream EOpConstructUMat3x4 semantic value.
     */
    EOpConstructUMat3x4,

    /**
     * @brief Upstream EOpConstructUMat4x2 semantic value.
     */
    EOpConstructUMat4x2,

    /**
     * @brief Upstream EOpConstructUMat4x3 semantic value.
     */
    EOpConstructUMat4x3,

    /**
     * @brief Upstream EOpConstructUMat4x4 semantic value.
     */
    EOpConstructUMat4x4,

    /**
     * @brief Upstream EOpConstructBMat2x2 semantic value.
     */
    EOpConstructBMat2x2,

    /**
     * @brief Upstream EOpConstructBMat2x3 semantic value.
     */
    EOpConstructBMat2x3,

    /**
     * @brief Upstream EOpConstructBMat2x4 semantic value.
     */
    EOpConstructBMat2x4,

    /**
     * @brief Upstream EOpConstructBMat3x2 semantic value.
     */
    EOpConstructBMat3x2,

    /**
     * @brief Upstream EOpConstructBMat3x3 semantic value.
     */
    EOpConstructBMat3x3,

    /**
     * @brief Upstream EOpConstructBMat3x4 semantic value.
     */
    EOpConstructBMat3x4,

    /**
     * @brief Upstream EOpConstructBMat4x2 semantic value.
     */
    EOpConstructBMat4x2,

    /**
     * @brief Upstream EOpConstructBMat4x3 semantic value.
     */
    EOpConstructBMat4x3,

    /**
     * @brief Upstream EOpConstructBMat4x4 semantic value.
     */
    EOpConstructBMat4x4,

    /**
     * @brief Upstream EOpConstructFloat16 semantic value.
     */
    EOpConstructFloat16,

    /**
     * @brief Upstream EOpConstructF16Vec2 semantic value.
     */
    EOpConstructF16Vec2,

    /**
     * @brief Upstream EOpConstructF16Vec3 semantic value.
     */
    EOpConstructF16Vec3,

    /**
     * @brief Upstream EOpConstructF16Vec4 semantic value.
     */
    EOpConstructF16Vec4,

    /**
     * @brief Upstream EOpConstructF16Mat2x2 semantic value.
     */
    EOpConstructF16Mat2x2,

    /**
     * @brief Upstream EOpConstructF16Mat2x3 semantic value.
     */
    EOpConstructF16Mat2x3,

    /**
     * @brief Upstream EOpConstructF16Mat2x4 semantic value.
     */
    EOpConstructF16Mat2x4,

    /**
     * @brief Upstream EOpConstructF16Mat3x2 semantic value.
     */
    EOpConstructF16Mat3x2,

    /**
     * @brief Upstream EOpConstructF16Mat3x3 semantic value.
     */
    EOpConstructF16Mat3x3,

    /**
     * @brief Upstream EOpConstructF16Mat3x4 semantic value.
     */
    EOpConstructF16Mat3x4,

    /**
     * @brief Upstream EOpConstructF16Mat4x2 semantic value.
     */
    EOpConstructF16Mat4x2,

    /**
     * @brief Upstream EOpConstructF16Mat4x3 semantic value.
     */
    EOpConstructF16Mat4x3,

    /**
     * @brief Upstream EOpConstructF16Mat4x4 semantic value.
     */
    EOpConstructF16Mat4x4,

    /**
     * @brief Upstream EOpConstructBFloat16 semantic value.
     */
    EOpConstructBFloat16,

    /**
     * @brief Upstream EOpConstructBF16Vec2 semantic value.
     */
    EOpConstructBF16Vec2,

    /**
     * @brief Upstream EOpConstructBF16Vec3 semantic value.
     */
    EOpConstructBF16Vec3,

    /**
     * @brief Upstream EOpConstructBF16Vec4 semantic value.
     */
    EOpConstructBF16Vec4,

    /**
     * @brief Upstream EOpConstructFloatE5M2 semantic value.
     */
    EOpConstructFloatE5M2,

    /**
     * @brief Upstream EOpConstructFloatE5M2Vec2 semantic value.
     */
    EOpConstructFloatE5M2Vec2,

    /**
     * @brief Upstream EOpConstructFloatE5M2Vec3 semantic value.
     */
    EOpConstructFloatE5M2Vec3,

    /**
     * @brief Upstream EOpConstructFloatE5M2Vec4 semantic value.
     */
    EOpConstructFloatE5M2Vec4,

    /**
     * @brief Upstream EOpConstructFloatE4M3 semantic value.
     */
    EOpConstructFloatE4M3,

    /**
     * @brief Upstream EOpConstructFloatE4M3Vec2 semantic value.
     */
    EOpConstructFloatE4M3Vec2,

    /**
     * @brief Upstream EOpConstructFloatE4M3Vec3 semantic value.
     */
    EOpConstructFloatE4M3Vec3,

    /**
     * @brief Upstream EOpConstructFloatE4M3Vec4 semantic value.
     */
    EOpConstructFloatE4M3Vec4,

    /**
     * @brief Upstream EOpConstructStruct semantic value.
     */
    EOpConstructStruct,

    /**
     * @brief Upstream EOpConstructTextureSampler semantic value.
     */
    EOpConstructTextureSampler,

    /**
     * @brief Upstream EOpConstructNonuniform semantic value.
     */
    EOpConstructNonuniform,

    /**
     * @brief Upstream EOpConstructReference semantic value.
     */
    EOpConstructReference,

    /**
     * @brief Upstream EOpConstructCooperativeMatrixNV semantic value.
     */
    EOpConstructCooperativeMatrixNV,

    /**
     * @brief Upstream EOpConstructCooperativeMatrixKHR semantic value.
     */
    EOpConstructCooperativeMatrixKHR,

    /**
     * @brief Upstream EOpConstructCooperativeVectorNV semantic value.
     */
    EOpConstructCooperativeVectorNV,

    /**
     * @brief Upstream EOpConstructAccStruct semantic value.
     */
    EOpConstructAccStruct,

    /**
     * @brief Upstream EOpConstructSaturated semantic value.
     */
    EOpConstructSaturated,

    /**
     * @brief Upstream EOpConstructGuardEnd semantic value.
     */
    EOpConstructGuardEnd,

    /**
     * @brief Upstream EOpAssign semantic value.
     */
    EOpAssign,

    /**
     * @brief Upstream EOpAddAssign semantic value.
     */
    EOpAddAssign,

    /**
     * @brief Upstream EOpSubAssign semantic value.
     */
    EOpSubAssign,

    /**
     * @brief Upstream EOpMulAssign semantic value.
     */
    EOpMulAssign,

    /**
     * @brief Upstream EOpVectorTimesMatrixAssign semantic value.
     */
    EOpVectorTimesMatrixAssign,

    /**
     * @brief Upstream EOpVectorTimesScalarAssign semantic value.
     */
    EOpVectorTimesScalarAssign,

    /**
     * @brief Upstream EOpMatrixTimesScalarAssign semantic value.
     */
    EOpMatrixTimesScalarAssign,

    /**
     * @brief Upstream EOpMatrixTimesMatrixAssign semantic value.
     */
    EOpMatrixTimesMatrixAssign,

    /**
     * @brief Upstream EOpDivAssign semantic value.
     */
    EOpDivAssign,

    /**
     * @brief Upstream EOpModAssign semantic value.
     */
    EOpModAssign,

    /**
     * @brief Upstream EOpAndAssign semantic value.
     */
    EOpAndAssign,

    /**
     * @brief Upstream EOpInclusiveOrAssign semantic value.
     */
    EOpInclusiveOrAssign,

    /**
     * @brief Upstream EOpExclusiveOrAssign semantic value.
     */
    EOpExclusiveOrAssign,

    /**
     * @brief Upstream EOpLeftShiftAssign semantic value.
     */
    EOpLeftShiftAssign,

    /**
     * @brief Upstream EOpRightShiftAssign semantic value.
     */
    EOpRightShiftAssign,

    /**
     * @brief Upstream EOpArrayLength semantic value.
     */
    EOpArrayLength,

    /**
     * @brief Upstream EOpImageGuardBegin semantic value.
     */
    EOpImageGuardBegin,

    /**
     * @brief Upstream EOpImageQuerySize semantic value.
     */
    EOpImageQuerySize,

    /**
     * @brief Upstream EOpImageQuerySamples semantic value.
     */
    EOpImageQuerySamples,

    /**
     * @brief Upstream EOpImageLoad semantic value.
     */
    EOpImageLoad,

    /**
     * @brief Upstream EOpImageStore semantic value.
     */
    EOpImageStore,

    /**
     * @brief Upstream EOpImageLoadLod semantic value.
     */
    EOpImageLoadLod,

    /**
     * @brief Upstream EOpImageStoreLod semantic value.
     */
    EOpImageStoreLod,

    /**
     * @brief Upstream EOpImageAtomicAdd semantic value.
     */
    EOpImageAtomicAdd,

    /**
     * @brief Upstream EOpImageAtomicMin semantic value.
     */
    EOpImageAtomicMin,

    /**
     * @brief Upstream EOpImageAtomicMax semantic value.
     */
    EOpImageAtomicMax,

    /**
     * @brief Upstream EOpImageAtomicAnd semantic value.
     */
    EOpImageAtomicAnd,

    /**
     * @brief Upstream EOpImageAtomicOr semantic value.
     */
    EOpImageAtomicOr,

    /**
     * @brief Upstream EOpImageAtomicXor semantic value.
     */
    EOpImageAtomicXor,

    /**
     * @brief Upstream EOpImageAtomicExchange semantic value.
     */
    EOpImageAtomicExchange,

    /**
     * @brief Upstream EOpImageAtomicCompSwap semantic value.
     */
    EOpImageAtomicCompSwap,

    /**
     * @brief Upstream EOpImageAtomicLoad semantic value.
     */
    EOpImageAtomicLoad,

    /**
     * @brief Upstream EOpImageAtomicStore semantic value.
     */
    EOpImageAtomicStore,

    /**
     * @brief Upstream EOpSubpassLoad semantic value.
     */
    EOpSubpassLoad,

    /**
     * @brief Upstream EOpSubpassLoadMS semantic value.
     */
    EOpSubpassLoadMS,

    /**
     * @brief Upstream EOpSparseImageLoad semantic value.
     */
    EOpSparseImageLoad,

    /**
     * @brief Upstream EOpSparseImageLoadLod semantic value.
     */
    EOpSparseImageLoadLod,

    /**
     * @brief Upstream EOpColorAttachmentReadEXT semantic value.
     */
    EOpColorAttachmentReadEXT,

    /**
     * @brief Upstream EOpImageGuardEnd semantic value.
     */
    EOpImageGuardEnd,

    /**
     * @brief Upstream EOpTextureGuardBegin semantic value.
     */
    EOpTextureGuardBegin,

    /**
     * @brief Upstream EOpTextureQuerySize semantic value.
     */
    EOpTextureQuerySize,

    /**
     * @brief Upstream EOpTextureQueryLod semantic value.
     */
    EOpTextureQueryLod,

    /**
     * @brief Upstream EOpTextureQueryLevels semantic value.
     */
    EOpTextureQueryLevels,

    /**
     * @brief Upstream EOpTextureQuerySamples semantic value.
     */
    EOpTextureQuerySamples,

    /**
     * @brief Upstream EOpSamplingGuardBegin semantic value.
     */
    EOpSamplingGuardBegin,

    /**
     * @brief Upstream EOpTexture semantic value.
     */
    EOpTexture,

    /**
     * @brief Upstream EOpTextureProj semantic value.
     */
    EOpTextureProj,

    /**
     * @brief Upstream EOpTextureLod semantic value.
     */
    EOpTextureLod,

    /**
     * @brief Upstream EOpTextureOffset semantic value.
     */
    EOpTextureOffset,

    /**
     * @brief Upstream EOpTextureFetch semantic value.
     */
    EOpTextureFetch,

    /**
     * @brief Upstream EOpTextureFetchOffset semantic value.
     */
    EOpTextureFetchOffset,

    /**
     * @brief Upstream EOpTextureProjOffset semantic value.
     */
    EOpTextureProjOffset,

    /**
     * @brief Upstream EOpTextureLodOffset semantic value.
     */
    EOpTextureLodOffset,

    /**
     * @brief Upstream EOpTextureProjLod semantic value.
     */
    EOpTextureProjLod,

    /**
     * @brief Upstream EOpTextureProjLodOffset semantic value.
     */
    EOpTextureProjLodOffset,

    /**
     * @brief Upstream EOpTextureGrad semantic value.
     */
    EOpTextureGrad,

    /**
     * @brief Upstream EOpTextureGradOffset semantic value.
     */
    EOpTextureGradOffset,

    /**
     * @brief Upstream EOpTextureProjGrad semantic value.
     */
    EOpTextureProjGrad,

    /**
     * @brief Upstream EOpTextureProjGradOffset semantic value.
     */
    EOpTextureProjGradOffset,

    /**
     * @brief Upstream EOpTextureGather semantic value.
     */
    EOpTextureGather,

    /**
     * @brief Upstream EOpTextureGatherOffset semantic value.
     */
    EOpTextureGatherOffset,

    /**
     * @brief Upstream EOpTextureGatherOffsets semantic value.
     */
    EOpTextureGatherOffsets,

    /**
     * @brief Upstream EOpTextureClamp semantic value.
     */
    EOpTextureClamp,

    /**
     * @brief Upstream EOpTextureOffsetClamp semantic value.
     */
    EOpTextureOffsetClamp,

    /**
     * @brief Upstream EOpTextureGradClamp semantic value.
     */
    EOpTextureGradClamp,

    /**
     * @brief Upstream EOpTextureGradOffsetClamp semantic value.
     */
    EOpTextureGradOffsetClamp,

    /**
     * @brief Upstream EOpTextureGatherLod semantic value.
     */
    EOpTextureGatherLod,

    /**
     * @brief Upstream EOpTextureGatherLodOffset semantic value.
     */
    EOpTextureGatherLodOffset,

    /**
     * @brief Upstream EOpTextureGatherLodOffsets semantic value.
     */
    EOpTextureGatherLodOffsets,

    /**
     * @brief Upstream EOpFragmentMaskFetch semantic value.
     */
    EOpFragmentMaskFetch,

    /**
     * @brief Upstream EOpFragmentFetch semantic value.
     */
    EOpFragmentFetch,

    /**
     * @brief Upstream EOpSparseTextureGuardBegin semantic value.
     */
    EOpSparseTextureGuardBegin,

    /**
     * @brief Upstream EOpSparseTexture semantic value.
     */
    EOpSparseTexture,

    /**
     * @brief Upstream EOpSparseTextureLod semantic value.
     */
    EOpSparseTextureLod,

    /**
     * @brief Upstream EOpSparseTextureOffset semantic value.
     */
    EOpSparseTextureOffset,

    /**
     * @brief Upstream EOpSparseTextureFetch semantic value.
     */
    EOpSparseTextureFetch,

    /**
     * @brief Upstream EOpSparseTextureFetchOffset semantic value.
     */
    EOpSparseTextureFetchOffset,

    /**
     * @brief Upstream EOpSparseTextureLodOffset semantic value.
     */
    EOpSparseTextureLodOffset,

    /**
     * @brief Upstream EOpSparseTextureGrad semantic value.
     */
    EOpSparseTextureGrad,

    /**
     * @brief Upstream EOpSparseTextureGradOffset semantic value.
     */
    EOpSparseTextureGradOffset,

    /**
     * @brief Upstream EOpSparseTextureGather semantic value.
     */
    EOpSparseTextureGather,

    /**
     * @brief Upstream EOpSparseTextureGatherOffset semantic value.
     */
    EOpSparseTextureGatherOffset,

    /**
     * @brief Upstream EOpSparseTextureGatherOffsets semantic value.
     */
    EOpSparseTextureGatherOffsets,

    /**
     * @brief Upstream EOpSparseTexelsResident semantic value.
     */
    EOpSparseTexelsResident,

    /**
     * @brief Upstream EOpSparseTextureClamp semantic value.
     */
    EOpSparseTextureClamp,

    /**
     * @brief Upstream EOpSparseTextureOffsetClamp semantic value.
     */
    EOpSparseTextureOffsetClamp,

    /**
     * @brief Upstream EOpSparseTextureGradClamp semantic value.
     */
    EOpSparseTextureGradClamp,

    /**
     * @brief Upstream EOpSparseTextureGradOffsetClamp semantic value.
     */
    EOpSparseTextureGradOffsetClamp,

    /**
     * @brief Upstream EOpSparseTextureGatherLod semantic value.
     */
    EOpSparseTextureGatherLod,

    /**
     * @brief Upstream EOpSparseTextureGatherLodOffset semantic value.
     */
    EOpSparseTextureGatherLodOffset,

    /**
     * @brief Upstream EOpSparseTextureGatherLodOffsets semantic value.
     */
    EOpSparseTextureGatherLodOffsets,

    /**
     * @brief Upstream EOpSparseTextureGuardEnd semantic value.
     */
    EOpSparseTextureGuardEnd,

    /**
     * @brief Upstream EOpImageFootprintGuardBegin semantic value.
     */
    EOpImageFootprintGuardBegin,

    /**
     * @brief Upstream EOpImageSampleFootprintNV semantic value.
     */
    EOpImageSampleFootprintNV,

    /**
     * @brief Upstream EOpImageSampleFootprintClampNV semantic value.
     */
    EOpImageSampleFootprintClampNV,

    /**
     * @brief Upstream EOpImageSampleFootprintLodNV semantic value.
     */
    EOpImageSampleFootprintLodNV,

    /**
     * @brief Upstream EOpImageSampleFootprintGradNV semantic value.
     */
    EOpImageSampleFootprintGradNV,

    /**
     * @brief Upstream EOpImageSampleFootprintGradClampNV semantic value.
     */
    EOpImageSampleFootprintGradClampNV,

    /**
     * @brief Upstream EOpImageFootprintGuardEnd semantic value.
     */
    EOpImageFootprintGuardEnd,

    /**
     * @brief Upstream EOpSamplingGuardEnd semantic value.
     */
    EOpSamplingGuardEnd,

    /**
     * @brief Upstream EOpTextureGuardEnd semantic value.
     */
    EOpTextureGuardEnd,

    /**
     * @brief Upstream EOpAddCarry semantic value.
     */
    EOpAddCarry,

    /**
     * @brief Upstream EOpSubBorrow semantic value.
     */
    EOpSubBorrow,

    /**
     * @brief Upstream EOpUMulExtended semantic value.
     */
    EOpUMulExtended,

    /**
     * @brief Upstream EOpIMulExtended semantic value.
     */
    EOpIMulExtended,

    /**
     * @brief Upstream EOpBitfieldExtract semantic value.
     */
    EOpBitfieldExtract,

    /**
     * @brief Upstream EOpBitfieldInsert semantic value.
     */
    EOpBitfieldInsert,

    /**
     * @brief Upstream EOpBitFieldReverse semantic value.
     */
    EOpBitFieldReverse,

    /**
     * @brief Upstream EOpBitCount semantic value.
     */
    EOpBitCount,

    /**
     * @brief Upstream EOpFindLSB semantic value.
     */
    EOpFindLSB,

    /**
     * @brief Upstream EOpFindMSB semantic value.
     */
    EOpFindMSB,

    /**
     * @brief Upstream EOpCountLeadingZeros semantic value.
     */
    EOpCountLeadingZeros,

    /**
     * @brief Upstream EOpCountTrailingZeros semantic value.
     */
    EOpCountTrailingZeros,

    /**
     * @brief Upstream EOpAbsDifference semantic value.
     */
    EOpAbsDifference,

    /**
     * @brief Upstream EOpAddSaturate semantic value.
     */
    EOpAddSaturate,

    /**
     * @brief Upstream EOpSubSaturate semantic value.
     */
    EOpSubSaturate,

    /**
     * @brief Upstream EOpAverage semantic value.
     */
    EOpAverage,

    /**
     * @brief Upstream EOpAverageRounded semantic value.
     */
    EOpAverageRounded,

    /**
     * @brief Upstream EOpMul32x16 semantic value.
     */
    EOpMul32x16,

    /**
     * @brief Upstream EOpTraceNV semantic value.
     */
    EOpTraceNV,

    /**
     * @brief Upstream EOpTraceRayMotionNV semantic value.
     */
    EOpTraceRayMotionNV,

    /**
     * @brief Upstream EOpTraceKHR semantic value.
     */
    EOpTraceKHR,

    /**
     * @brief Upstream EOpReportIntersection semantic value.
     */
    EOpReportIntersection,

    /**
     * @brief Upstream EOpIgnoreIntersectionNV semantic value.
     */
    EOpIgnoreIntersectionNV,

    /**
     * @brief Upstream EOpTerminateRayNV semantic value.
     */
    EOpTerminateRayNV,

    /**
     * @brief Upstream EOpExecuteCallableNV semantic value.
     */
    EOpExecuteCallableNV,

    /**
     * @brief Upstream EOpExecuteCallableKHR semantic value.
     */
    EOpExecuteCallableKHR,

    /**
     * @brief Upstream EOpWritePackedPrimitiveIndices4x8NV semantic value.
     */
    EOpWritePackedPrimitiveIndices4x8NV,

    /**
     * @brief Upstream EOpEmitMeshTasksEXT semantic value.
     */
    EOpEmitMeshTasksEXT,

    /**
     * @brief Upstream EOpSetMeshOutputsEXT semantic value.
     */
    EOpSetMeshOutputsEXT,

    /**
     * @brief Upstream EOpRayQueryInitialize semantic value.
     */
    EOpRayQueryInitialize,

    /**
     * @brief Upstream EOpRayQueryTerminate semantic value.
     */
    EOpRayQueryTerminate,

    /**
     * @brief Upstream EOpRayQueryGenerateIntersection semantic value.
     */
    EOpRayQueryGenerateIntersection,

    /**
     * @brief Upstream EOpRayQueryConfirmIntersection semantic value.
     */
    EOpRayQueryConfirmIntersection,

    /**
     * @brief Upstream EOpRayQueryProceed semantic value.
     */
    EOpRayQueryProceed,

    /**
     * @brief Upstream EOpRayQueryGetIntersectionType semantic value.
     */
    EOpRayQueryGetIntersectionType,

    /**
     * @brief Upstream EOpRayQueryGetRayTMin semantic value.
     */
    EOpRayQueryGetRayTMin,

    /**
     * @brief Upstream EOpRayQueryGetRayFlags semantic value.
     */
    EOpRayQueryGetRayFlags,

    /**
     * @brief Upstream EOpRayQueryGetIntersectionT semantic value.
     */
    EOpRayQueryGetIntersectionT,

    /**
     * @brief Upstream EOpRayQueryGetIntersectionInstanceCustomIndex semantic value.
     */
    EOpRayQueryGetIntersectionInstanceCustomIndex,

    /**
     * @brief Upstream EOpRayQueryGetIntersectionInstanceId semantic value.
     */
    EOpRayQueryGetIntersectionInstanceId,

    /**
     * @brief Upstream EOpRayQueryGetIntersectionInstanceShaderBindingTableRecordOffset semantic
     * value.
     */
    EOpRayQueryGetIntersectionInstanceShaderBindingTableRecordOffset,

    /**
     * @brief Upstream EOpRayQueryGetIntersectionGeometryIndex semantic value.
     */
    EOpRayQueryGetIntersectionGeometryIndex,

    /**
     * @brief Upstream EOpRayQueryGetIntersectionPrimitiveIndex semantic value.
     */
    EOpRayQueryGetIntersectionPrimitiveIndex,

    /**
     * @brief Upstream EOpRayQueryGetIntersectionBarycentrics semantic value.
     */
    EOpRayQueryGetIntersectionBarycentrics,

    /**
     * @brief Upstream EOpRayQueryGetIntersectionFrontFace semantic value.
     */
    EOpRayQueryGetIntersectionFrontFace,

    /**
     * @brief Upstream EOpRayQueryGetIntersectionCandidateAABBOpaque semantic value.
     */
    EOpRayQueryGetIntersectionCandidateAABBOpaque,

    /**
     * @brief Upstream EOpRayQueryGetIntersectionObjectRayDirection semantic value.
     */
    EOpRayQueryGetIntersectionObjectRayDirection,

    /**
     * @brief Upstream EOpRayQueryGetIntersectionObjectRayOrigin semantic value.
     */
    EOpRayQueryGetIntersectionObjectRayOrigin,

    /**
     * @brief Upstream EOpRayQueryGetWorldRayDirection semantic value.
     */
    EOpRayQueryGetWorldRayDirection,

    /**
     * @brief Upstream EOpRayQueryGetWorldRayOrigin semantic value.
     */
    EOpRayQueryGetWorldRayOrigin,

    /**
     * @brief Upstream EOpRayQueryGetIntersectionObjectToWorld semantic value.
     */
    EOpRayQueryGetIntersectionObjectToWorld,

    /**
     * @brief Upstream EOpRayQueryGetIntersectionWorldToObject semantic value.
     */
    EOpRayQueryGetIntersectionWorldToObject,

    /**
     * @brief Upstream EOpHitObjectTraceRayNV semantic value.
     */
    EOpHitObjectTraceRayNV,

    /**
     * @brief Upstream EOpHitObjectTraceRayMotionNV semantic value.
     */
    EOpHitObjectTraceRayMotionNV,

    /**
     * @brief Upstream EOpHitObjectRecordHitNV semantic value.
     */
    EOpHitObjectRecordHitNV,

    /**
     * @brief Upstream EOpHitObjectRecordHitMotionNV semantic value.
     */
    EOpHitObjectRecordHitMotionNV,

    /**
     * @brief Upstream EOpHitObjectRecordHitWithIndexNV semantic value.
     */
    EOpHitObjectRecordHitWithIndexNV,

    /**
     * @brief Upstream EOpHitObjectRecordHitWithIndexMotionNV semantic value.
     */
    EOpHitObjectRecordHitWithIndexMotionNV,

    /**
     * @brief Upstream EOpHitObjectRecordMissNV semantic value.
     */
    EOpHitObjectRecordMissNV,

    /**
     * @brief Upstream EOpHitObjectRecordMissMotionNV semantic value.
     */
    EOpHitObjectRecordMissMotionNV,

    /**
     * @brief Upstream EOpHitObjectRecordEmptyNV semantic value.
     */
    EOpHitObjectRecordEmptyNV,

    /**
     * @brief Upstream EOpHitObjectExecuteShaderNV semantic value.
     */
    EOpHitObjectExecuteShaderNV,

    /**
     * @brief Upstream EOpHitObjectIsEmptyNV semantic value.
     */
    EOpHitObjectIsEmptyNV,

    /**
     * @brief Upstream EOpHitObjectIsMissNV semantic value.
     */
    EOpHitObjectIsMissNV,

    /**
     * @brief Upstream EOpHitObjectIsHitNV semantic value.
     */
    EOpHitObjectIsHitNV,

    /**
     * @brief Upstream EOpHitObjectGetRayTMinNV semantic value.
     */
    EOpHitObjectGetRayTMinNV,

    /**
     * @brief Upstream EOpHitObjectGetRayTMaxNV semantic value.
     */
    EOpHitObjectGetRayTMaxNV,

    /**
     * @brief Upstream EOpHitObjectGetObjectRayOriginNV semantic value.
     */
    EOpHitObjectGetObjectRayOriginNV,

    /**
     * @brief Upstream EOpHitObjectGetObjectRayDirectionNV semantic value.
     */
    EOpHitObjectGetObjectRayDirectionNV,

    /**
     * @brief Upstream EOpHitObjectGetWorldRayOriginNV semantic value.
     */
    EOpHitObjectGetWorldRayOriginNV,

    /**
     * @brief Upstream EOpHitObjectGetWorldRayDirectionNV semantic value.
     */
    EOpHitObjectGetWorldRayDirectionNV,

    /**
     * @brief Upstream EOpHitObjectGetWorldToObjectNV semantic value.
     */
    EOpHitObjectGetWorldToObjectNV,

    /**
     * @brief Upstream EOpHitObjectGetObjectToWorldNV semantic value.
     */
    EOpHitObjectGetObjectToWorldNV,

    /**
     * @brief Upstream EOpHitObjectGetInstanceCustomIndexNV semantic value.
     */
    EOpHitObjectGetInstanceCustomIndexNV,

    /**
     * @brief Upstream EOpHitObjectGetInstanceIdNV semantic value.
     */
    EOpHitObjectGetInstanceIdNV,

    /**
     * @brief Upstream EOpHitObjectGetGeometryIndexNV semantic value.
     */
    EOpHitObjectGetGeometryIndexNV,

    /**
     * @brief Upstream EOpHitObjectGetPrimitiveIndexNV semantic value.
     */
    EOpHitObjectGetPrimitiveIndexNV,

    /**
     * @brief Upstream EOpHitObjectGetHitKindNV semantic value.
     */
    EOpHitObjectGetHitKindNV,

    /**
     * @brief Upstream EOpHitObjectGetShaderBindingTableRecordIndexNV semantic value.
     */
    EOpHitObjectGetShaderBindingTableRecordIndexNV,

    /**
     * @brief Upstream EOpHitObjectGetShaderRecordBufferHandleNV semantic value.
     */
    EOpHitObjectGetShaderRecordBufferHandleNV,

    /**
     * @brief Upstream EOpHitObjectGetAttributesNV semantic value.
     */
    EOpHitObjectGetAttributesNV,

    /**
     * @brief Upstream EOpHitObjectGetCurrentTimeNV semantic value.
     */
    EOpHitObjectGetCurrentTimeNV,

    /**
     * @brief Upstream EOpReorderThreadNV semantic value.
     */
    EOpReorderThreadNV,

    /**
     * @brief Upstream EOpFetchMicroTriangleVertexPositionNV semantic value.
     */
    EOpFetchMicroTriangleVertexPositionNV,

    /**
     * @brief Upstream EOpFetchMicroTriangleVertexBarycentricNV semantic value.
     */
    EOpFetchMicroTriangleVertexBarycentricNV,

    /**
     * @brief Upstream EOpClip semantic value.
     */
    EOpClip,

    /**
     * @brief Upstream EOpIsFinite semantic value.
     */
    EOpIsFinite,

    /**
     * @brief Upstream EOpLog10 semantic value.
     */
    EOpLog10,

    /**
     * @brief Upstream EOpRcp semantic value.
     */
    EOpRcp,

    /**
     * @brief Upstream EOpSaturate semantic value.
     */
    EOpSaturate,

    /**
     * @brief Upstream EOpSinCos semantic value.
     */
    EOpSinCos,

    /**
     * @brief Upstream EOpGenMul semantic value.
     */
    EOpGenMul,

    /**
     * @brief Upstream EOpDst semantic value.
     */
    EOpDst,

    /**
     * @brief Upstream EOpInterlockedAdd semantic value.
     */
    EOpInterlockedAdd,

    /**
     * @brief Upstream EOpInterlockedAnd semantic value.
     */
    EOpInterlockedAnd,

    /**
     * @brief Upstream EOpInterlockedCompareExchange semantic value.
     */
    EOpInterlockedCompareExchange,

    /**
     * @brief Upstream EOpInterlockedCompareStore semantic value.
     */
    EOpInterlockedCompareStore,

    /**
     * @brief Upstream EOpInterlockedExchange semantic value.
     */
    EOpInterlockedExchange,

    /**
     * @brief Upstream EOpInterlockedMax semantic value.
     */
    EOpInterlockedMax,

    /**
     * @brief Upstream EOpInterlockedMin semantic value.
     */
    EOpInterlockedMin,

    /**
     * @brief Upstream EOpInterlockedOr semantic value.
     */
    EOpInterlockedOr,

    /**
     * @brief Upstream EOpInterlockedXor semantic value.
     */
    EOpInterlockedXor,

    /**
     * @brief Upstream EOpAllMemoryBarrierWithGroupSync semantic value.
     */
    EOpAllMemoryBarrierWithGroupSync,

    /**
     * @brief Upstream EOpDeviceMemoryBarrier semantic value.
     */
    EOpDeviceMemoryBarrier,

    /**
     * @brief Upstream EOpDeviceMemoryBarrierWithGroupSync semantic value.
     */
    EOpDeviceMemoryBarrierWithGroupSync,

    /**
     * @brief Upstream EOpWorkgroupMemoryBarrier semantic value.
     */
    EOpWorkgroupMemoryBarrier,

    /**
     * @brief Upstream EOpWorkgroupMemoryBarrierWithGroupSync semantic value.
     */
    EOpWorkgroupMemoryBarrierWithGroupSync,

    /**
     * @brief Upstream EOpEvaluateAttributeSnapped semantic value.
     */
    EOpEvaluateAttributeSnapped,

    /**
     * @brief Upstream EOpF32tof16 semantic value.
     */
    EOpF32tof16,

    /**
     * @brief Upstream EOpF16tof32 semantic value.
     */
    EOpF16tof32,

    /**
     * @brief Upstream EOpLit semantic value.
     */
    EOpLit,

    /**
     * @brief Upstream EOpTextureBias semantic value.
     */
    EOpTextureBias,

    /**
     * @brief Upstream EOpAsDouble semantic value.
     */
    EOpAsDouble,

    /**
     * @brief Upstream EOpD3DCOLORtoUBYTE4 semantic value.
     */
    EOpD3DCOLORtoUBYTE4,

    /**
     * @brief Upstream EOpMethodSample semantic value.
     */
    EOpMethodSample,

    /**
     * @brief Upstream EOpMethodSampleBias semantic value.
     */
    EOpMethodSampleBias,

    /**
     * @brief Upstream EOpMethodSampleCmp semantic value.
     */
    EOpMethodSampleCmp,

    /**
     * @brief Upstream EOpMethodSampleCmpLevelZero semantic value.
     */
    EOpMethodSampleCmpLevelZero,

    /**
     * @brief Upstream EOpMethodSampleGrad semantic value.
     */
    EOpMethodSampleGrad,

    /**
     * @brief Upstream EOpMethodSampleLevel semantic value.
     */
    EOpMethodSampleLevel,

    /**
     * @brief Upstream EOpMethodLoad semantic value.
     */
    EOpMethodLoad,

    /**
     * @brief Upstream EOpMethodGetDimensions semantic value.
     */
    EOpMethodGetDimensions,

    /**
     * @brief Upstream EOpMethodGetSamplePosition semantic value.
     */
    EOpMethodGetSamplePosition,

    /**
     * @brief Upstream EOpMethodGather semantic value.
     */
    EOpMethodGather,

    /**
     * @brief Upstream EOpMethodCalculateLevelOfDetail semantic value.
     */
    EOpMethodCalculateLevelOfDetail,

    /**
     * @brief Upstream EOpMethodCalculateLevelOfDetailUnclamped semantic value.
     */
    EOpMethodCalculateLevelOfDetailUnclamped,

    /**
     * @brief Upstream EOpMethodLoad2 semantic value.
     */
    EOpMethodLoad2,

    /**
     * @brief Upstream EOpMethodLoad3 semantic value.
     */
    EOpMethodLoad3,

    /**
     * @brief Upstream EOpMethodLoad4 semantic value.
     */
    EOpMethodLoad4,

    /**
     * @brief Upstream EOpMethodStore semantic value.
     */
    EOpMethodStore,

    /**
     * @brief Upstream EOpMethodStore2 semantic value.
     */
    EOpMethodStore2,

    /**
     * @brief Upstream EOpMethodStore3 semantic value.
     */
    EOpMethodStore3,

    /**
     * @brief Upstream EOpMethodStore4 semantic value.
     */
    EOpMethodStore4,

    /**
     * @brief Upstream EOpMethodIncrementCounter semantic value.
     */
    EOpMethodIncrementCounter,

    /**
     * @brief Upstream EOpMethodDecrementCounter semantic value.
     */
    EOpMethodDecrementCounter,

    /**
     * @brief Upstream EOpMethodConsume semantic value.
     */
    EOpMethodConsume,

    /**
     * @brief Upstream EOpMethodGatherRed semantic value.
     */
    EOpMethodGatherRed,

    /**
     * @brief Upstream EOpMethodGatherGreen semantic value.
     */
    EOpMethodGatherGreen,

    /**
     * @brief Upstream EOpMethodGatherBlue semantic value.
     */
    EOpMethodGatherBlue,

    /**
     * @brief Upstream EOpMethodGatherAlpha semantic value.
     */
    EOpMethodGatherAlpha,

    /**
     * @brief Upstream EOpMethodGatherCmp semantic value.
     */
    EOpMethodGatherCmp,

    /**
     * @brief Upstream EOpMethodGatherCmpRed semantic value.
     */
    EOpMethodGatherCmpRed,

    /**
     * @brief Upstream EOpMethodGatherCmpGreen semantic value.
     */
    EOpMethodGatherCmpGreen,

    /**
     * @brief Upstream EOpMethodGatherCmpBlue semantic value.
     */
    EOpMethodGatherCmpBlue,

    /**
     * @brief Upstream EOpMethodGatherCmpAlpha semantic value.
     */
    EOpMethodGatherCmpAlpha,

    /**
     * @brief Upstream EOpMethodAppend semantic value.
     */
    EOpMethodAppend,

    /**
     * @brief Upstream EOpMethodRestartStrip semantic value.
     */
    EOpMethodRestartStrip,

    /**
     * @brief Upstream EOpMatrixSwizzle semantic value.
     */
    EOpMatrixSwizzle,

    /**
     * @brief Upstream EOpWaveGetLaneCount semantic value.
     */
    EOpWaveGetLaneCount,

    /**
     * @brief Upstream EOpWaveGetLaneIndex semantic value.
     */
    EOpWaveGetLaneIndex,

    /**
     * @brief Upstream EOpWaveActiveCountBits semantic value.
     */
    EOpWaveActiveCountBits,

    /**
     * @brief Upstream EOpWavePrefixCountBits semantic value.
     */
    EOpWavePrefixCountBits,

    /**
     * @brief Upstream EOpAssumeEXT semantic value.
     */
    EOpAssumeEXT,

    /**
     * @brief Upstream EOpExpectEXT semantic value.
     */
    EOpExpectEXT,

    /**
     * @brief Upstream EOpReadClockSubgroupKHR semantic value.
     */
    EOpReadClockSubgroupKHR,

    /**
     * @brief Upstream EOpReadClockDeviceKHR semantic value.
     */
    EOpReadClockDeviceKHR,

    /**
     * @brief Upstream EOpRayQueryGetIntersectionTriangleVertexPositionsEXT semantic value.
     */
    EOpRayQueryGetIntersectionTriangleVertexPositionsEXT,

    /**
     * @brief Upstream EOpStencilAttachmentReadEXT semantic value.
     */
    EOpStencilAttachmentReadEXT,

    /**
     * @brief Upstream EOpDepthAttachmentReadEXT semantic value.
     */
    EOpDepthAttachmentReadEXT,

    /**
     * @brief Upstream EOpImageSampleWeightedQCOM semantic value.
     */
    EOpImageSampleWeightedQCOM,

    /**
     * @brief Upstream EOpImageBoxFilterQCOM semantic value.
     */
    EOpImageBoxFilterQCOM,

    /**
     * @brief Upstream EOpImageBlockMatchSADQCOM semantic value.
     */
    EOpImageBlockMatchSADQCOM,

    /**
     * @brief Upstream EOpImageBlockMatchSSDQCOM semantic value.
     */
    EOpImageBlockMatchSSDQCOM,

    /**
     * @brief Upstream EOpImageBlockMatchWindowSSDQCOM semantic value.
     */
    EOpImageBlockMatchWindowSSDQCOM,

    /**
     * @brief Upstream EOpImageBlockMatchWindowSADQCOM semantic value.
     */
    EOpImageBlockMatchWindowSADQCOM,

    /**
     * @brief Upstream EOpImageBlockMatchGatherSSDQCOM semantic value.
     */
    EOpImageBlockMatchGatherSSDQCOM,

    /**
     * @brief Upstream EOpImageBlockMatchGatherSADQCOM semantic value.
     */
    EOpImageBlockMatchGatherSADQCOM,

    /**
     * @brief Upstream EOpBitCastArrayQCOM semantic value.
     */
    EOpBitCastArrayQCOM,

    /**
     * @brief Upstream EOpExtractSubArrayQCOM semantic value.
     */
    EOpExtractSubArrayQCOM,

    /**
     * @brief Upstream EOpCompositeConstructCoopMatQCOM semantic value.
     */
    EOpCompositeConstructCoopMatQCOM,

    /**
     * @brief Upstream EOpCompositeExtractCoopMatQCOM semantic value.
     */
    EOpCompositeExtractCoopMatQCOM,

    /**
     * @brief Upstream EOpRayQueryGetIntersectionClusterIdNV semantic value.
     */
    EOpRayQueryGetIntersectionClusterIdNV,

    /**
     * @brief Upstream EOpHitObjectGetClusterIdNV semantic value.
     */
    EOpHitObjectGetClusterIdNV,

    /**
     * @brief Upstream EOpRayQueryGetIntersectionSpherePositionNV semantic value.
     */
    EOpRayQueryGetIntersectionSpherePositionNV,

    /**
     * @brief Upstream EOpRayQueryGetIntersectionSphereRadiusNV semantic value.
     */
    EOpRayQueryGetIntersectionSphereRadiusNV,

    /**
     * @brief Upstream EOpRayQueryGetIntersectionLSSHitValueNV semantic value.
     */
    EOpRayQueryGetIntersectionLSSHitValueNV,

    /**
     * @brief Upstream EOpRayQueryGetIntersectionLSSPositionsNV semantic value.
     */
    EOpRayQueryGetIntersectionLSSPositionsNV,

    /**
     * @brief Upstream EOpRayQueryGetIntersectionLSSRadiiNV semantic value.
     */
    EOpRayQueryGetIntersectionLSSRadiiNV,

    /**
     * @brief Upstream EOpRayQueryIsSphereHitNV semantic value.
     */
    EOpRayQueryIsSphereHitNV,

    /**
     * @brief Upstream EOpRayQueryIsLSSHitNV semantic value.
     */
    EOpRayQueryIsLSSHitNV,

    /**
     * @brief Upstream EOpHitObjectGetSpherePositionNV semantic value.
     */
    EOpHitObjectGetSpherePositionNV,

    /**
     * @brief Upstream EOpHitObjectGetSphereRadiusNV semantic value.
     */
    EOpHitObjectGetSphereRadiusNV,

    /**
     * @brief Upstream EOpHitObjectGetLSSPositionsNV semantic value.
     */
    EOpHitObjectGetLSSPositionsNV,

    /**
     * @brief Upstream EOpHitObjectGetLSSRadiiNV semantic value.
     */
    EOpHitObjectGetLSSRadiiNV,

    /**
     * @brief Upstream EOpHitObjectIsSphereHitNV semantic value.
     */
    EOpHitObjectIsSphereHitNV,

    /**
     * @brief Upstream EOpHitObjectIsLSSHitNV semantic value.
     */
    EOpHitObjectIsLSSHitNV,
};

}  // namespace GLSL

#endif
