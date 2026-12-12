/**
 * @file operations.cc
 * @brief Selects scalar, vector and matrix instructions from resolved GLSL operators.
 */

#include "operations.h"
#include "../../literals.h"

#include <algorithm>

namespace XOS::Glsl::Detail {

/**
 * @brief Expands a scalar when a GLSL overload allows broadcast.
 * @param module Translation state.
 * @param scalar Scalar result ID.
 * @param type Target vector type ID.
 * @param width Number of components from one through four.
 * @return Scalar or constructed vector ID.
 */
Word Broadcast(Module& module, Word scalar, Word type, Word width) {
    if (width == 1) {
        return scalar;
    }
    const Word lanes[] = {scalar, scalar, scalar, scalar};
    return Result(module, kOpCompositeConstruct, type, {lanes, width});
}

/**
 * @brief Converts a scalar component to a constructor domain.
 * @param module Translation state.
 * @param value Source value ID.
 * @param from Source domain.
 * @param to Target domain.
 * @param node Source expression.
 * @return Converted scalar ID.
 */
Word Convert(Module& module, Word value, Basic from, Basic to, const IrNode& node) {
    if (from == to) {
        return value;
    }

    /*
     * Boolean conversions compare against zero or select the target zero and one.
     */
    const Word type = Numeric(module, to, 1, node);
    if (to == Basic::EbtBool) {
        return Value(
            module,
            Floating(from) ? kOpFUnordNotEqual : kOpINotEqual,
            type,
            {value, Literal(module, from, 0, node)});
    }
    if (from == Basic::EbtBool) {
        return Value(
            module,
            kOpSelect,
            type,
            {value, Literal(module, to, OneBits(to), node), Literal(module, to, 0, node)});
    }

    /*
     * Signed and unsigned integers of identical width share a bit representation.
     */
    if (Floating(from) && Floating(to)) {
        return Value(module, kOpFConvert, type, {value});
    }
    if (!Floating(from) && !Floating(to) && BitWidth(from) != BitWidth(to)) {
        /*
         * Extend according to the source sign before changing signedness.
         * OpSConvert and OpUConvert constrain the result domain.
         */
        const bool sign    = Signed(from);
        const Word resized = Declare(module, kOpTypeInt, {BitWidth(to), sign});
        const Word result  = Value(module, sign ? kOpSConvert : kOpUConvert, resized, {value});
        return resized == type ? result : Value(module, kOpBitcast, type, {result});
    }
    Word opcode = kOpBitcast;
    if (Floating(to)) {
        opcode = Signed(from) ? kOpConvertSToF : kOpConvertUToF;
    }
    if (Floating(from)) {
        opcode = Signed(to) ? kOpConvertFToS : kOpConvertFToU;
    }
    return Value(module, opcode, type, {value});
}

/**
 * @brief Selects an instruction for a non-short-circuit binary operation.
 * @param op Resolved operator.
 * @param basic Left component domain.
 * @param node Offending expression on failure.
 * @return Core opcode.
 * @throws Codegen::Diagnostic For unsupported operations.
 */
static Word BinaryOpcode(Op op, Basic basic, const IrNode& node) {
    /*
     * Floating comparisons are ordered except for GLSL inequality, which accepts NaNs.
     */
    const bool floating  = Floating(basic);
    const bool signedInt = Signed(basic);
    switch (op) {
    case Op::EOpAddAssign:
    case Op::EOpAdd:                     return floating ? kOpFAdd : kOpIAdd;
    case Op::EOpSubAssign:
    case Op::EOpSub:                     return floating ? kOpFSub : kOpISub;
    case Op::EOpMulAssign:
    case Op::EOpMul:
    case Op::EOpVectorTimesScalarAssign:
    case Op::EOpVectorTimesScalar:       return floating ? kOpFMul : kOpIMul;
    case Op::EOpDivAssign:
    case Op::EOpDiv:                     return floating ? kOpFDiv : signedInt ? kOpSDiv : kOpUDiv;
    case Op::EOpModAssign:
    case Op::EOpMod:                     return floating ? kOpFMod : signedInt ? kOpSRem : kOpUMod;
    case Op::EOpAndAssign:
    case Op::EOpAnd:                     return kOpBitwiseAnd;
    case Op::EOpInclusiveOrAssign:
    case Op::EOpInclusiveOr:             return kOpBitwiseOr;
    case Op::EOpExclusiveOrAssign:
    case Op::EOpExclusiveOr:             return kOpBitwiseXor;
    case Op::EOpLeftShiftAssign:
    case Op::EOpLeftShift:               return kOpShiftLeftLogical;
    case Op::EOpRightShiftAssign:
    case Op::EOpRightShift:              return signedInt ? kOpShiftRightArithmetic : kOpShiftRightLogical;
    case Op::EOpLogicalXor:              return kOpLogicalNotEqual;
    case Op::EOpEqual:
    case Op::EOpVectorEqual:
        return floating ? kOpFOrdEqual : basic == Basic::EbtBool ? kOpLogicalEqual : kOpIEqual;
    case Op::EOpNotEqual:
    case Op::EOpVectorNotEqual:
        return floating                  ? kOpFUnordNotEqual
               : basic == Basic::EbtBool ? kOpLogicalNotEqual
                                         : kOpINotEqual;
    case Op::EOpLessThan:
        return floating ? kOpFOrdLessThan : signedInt ? kOpSLessThan : kOpULessThan;
    case Op::EOpLessThanEqual:
        return floating ? kOpFOrdLessThanEqual : signedInt ? kOpSLessThanEqual : kOpULessThanEqual;
    case Op::EOpGreaterThan:
        return floating ? kOpFOrdGreaterThan : signedInt ? kOpSGreaterThan : kOpUGreaterThan;
    case Op::EOpGreaterThanEqual:
        return floating    ? kOpFOrdGreaterThanEqual
               : signedInt ? kOpSGreaterThanEqual
                           : kOpUGreaterThanEqual;
    default: Reject(node, Message::kBinaryOperator);
    }
}

/**
 * @brief Applies a component operation to each matrix column in source order.
 * @param module Translation state.
 * @param node Source expression for diagnostics.
 * @param shape Non-scalar matrix operand.
 * @param opcode Per-lane floating-point operation.
 * @param left First operand ID.
 * @param right Second operand ID.
 * @param leftScalar Whether the left operand needs broadcasting.
 * @param rightScalar Whether the right operand needs broadcasting.
 * @return Reconstructed matrix ID.
 */
static Word Columns(
    Module&       module,
    const IrNode& node,
    const IrType& shape,
    Word          opcode,
    Word          left,
    Word          right,
    bool          leftScalar  = false,
    bool          rightScalar = false) {
    if (!shape.matrix_cols_ || shape.matrix_cols_ > 4) {
        Reject(node, Message::kNumericShape);
    }
    const Word column = Numeric(module, shape.basic_type_, shape.matrix_rows_, node);
    if (leftScalar) {
        left = Broadcast(module, left, column, shape.matrix_rows_);
    }
    if (rightScalar) {
        right = Broadcast(module, right, column, shape.matrix_rows_);
    }
    Word parts[4];
    for (Word i = 0; i < shape.matrix_cols_; ++i) {
        const Word a = leftScalar ? left : Value(module, kOpCompositeExtract, column, {left, i});
        const Word b = rightScalar ? right : Value(module, kOpCompositeExtract, column, {right, i});
        parts[i]     = Value(module, opcode, column, {a, b});
    }
    return Result(
        module, kOpCompositeConstruct, TypeId(module, shape, node), {parts, shape.matrix_cols_});
}

/**
 * @brief Lowers arithmetic and comparisons after evaluating both operands.
 * @param module Translation state.
 * @param node Typed binary operation.
 * @param left Left result ID.
 * @param right Right result ID.
 * @return Computed result ID.
 * @throws Codegen::Diagnostic For unsupported matrix operations.
 */
Word Arithmetic(Module& module, const IrBinary& node, Word left, Word right) {
    /*
     * Matrix products have shape-specific instructions and require the scalar last.
     */
    const auto& a    = Type(Child(node, Role::LEFT));
    const auto& b    = Type(Child(node, Role::RIGHT));
    const Word  type = TypeId(module, node.type_, node);
    if (a.structure_ || b.structure_ || a.array_sizes_ || b.array_sizes_) {
        Reject(node, Message::kAggregateComparison);
    }
    if (a.matrix_cols_ || b.matrix_cols_) {
        switch (node.op_) {
        case Op::EOpAdd:
        case Op::EOpSub:
        case Op::EOpDiv:
        case Op::EOpAddAssign:
        case Op::EOpSubAssign:
        case Op::EOpDivAssign:
            return Columns(
                module,
                node,
                node.type_,
                BinaryOpcode(node.op_, a.basic_type_, node),
                left,
                right,
                !a.matrix_cols_,
                !b.matrix_cols_);
        case Op::EOpMatrixTimesVector:
            return Value(module, kOpMatrixTimesVector, type, {left, right});
        case Op::EOpVectorTimesMatrixAssign:
        case Op::EOpVectorTimesMatrix:
            return Value(module, kOpVectorTimesMatrix, type, {left, right});
        case Op::EOpMatrixTimesMatrixAssign:
        case Op::EOpMatrixTimesMatrix:
            return Value(module, kOpMatrixTimesMatrix, type, {left, right});
        case Op::EOpMatrixTimesScalarAssign:
        case Op::EOpMatrixTimesScalar:
            if (b.matrix_cols_) {
                std::swap(left, right);
            }
            return Value(module, kOpMatrixTimesScalar, type, {left, right});
        default: Reject(node, Message::kMatrixOperation);
        }
    }

    /*
     * SPIR-V component operations require matching widths, including shift counts.
     */
    const Word width  = std::max(a.vector_size_, b.vector_size_);
    const Word opcode = BinaryOpcode(node.op_, a.basic_type_, node);
    if (a.vector_size_ < width) {
        left = Broadcast(module, left, Numeric(module, a.basic_type_, width, node), width);
    }
    if (b.vector_size_ < width) {
        right = Broadcast(module, right, Numeric(module, b.basic_type_, width, node), width);
    }
    if (width > 1 && node.type_.vector_size_ == 1) {
        /*
         * GLSL vector equality returns a scalar, while SPIR-V compares per lane.
         */
        const Word lanes =
            Value(module, opcode, Numeric(module, Basic::EbtBool, width, node), {left, right});
        const bool equal = node.op_ == Op::EOpEqual || node.op_ == Op::EOpVectorEqual;
        return Value(module, equal ? kOpAll : kOpAny, type, {lanes});
    }
    return Value(module, opcode, type, {left, right});
}

/**
 * @brief Emits a resolved builtin using core operations or GLSL.std.450.
 * @param module Translation state.
 * @param node Call with its resolved overload.
 * @param args Evaluated arguments in source order.
 * @return Call result ID.
 * @throws Codegen::Diagnostic For unimplemented overloads.
 */
Word Builtin(Module& module, const IrAggregate& node, Words& args) {
    /*
     * Only overloads with the expected semantics may share an extended instruction.
     */
    const auto& name = node.name_;
    const Word  type = TypeId(module, node.type_, node);
    if (name == Text::kEmitVertex || name == Text::kEndPrimitive) {
        Emit(module.body_, name == Text::kEmitVertex ? kOpEmitVertex : kOpEndPrimitive, {});
        return 0;
    }
    if (node.op_ == Op::EOpWritePackedPrimitiveIndices4x8NV && args.size() == 2) {
        module.mesh_nv_ = true;
        Append(module.body_, kOpWritePackedPrimitiveIndices4x8NV, {}, args);
        return 0;
    }
    if (name == Text::kSetMeshOutputsEXT && args.size() == 2) {
        Append(module.body_, kOpSetMeshOutputsEXT, {}, args);
        return 0;
    }
    if (name == Text::kEmitMeshTasksEXT && args.size() == 3) {
        Append(module.body_, kOpEmitMeshTasksEXT, {}, args);
        module.label_ = 0;
        return 0;
    }
    if (node.op_ == Op::EOpIsHelperInvocation && args.empty()) {
        module.demote_ = true;
        return Value(module, kOpIsHelperInvocationEXT, type, {});
    }
    if (node.op_ == Op::EOpIgnoreIntersectionNV || node.op_ == Op::EOpTerminateRayNV ||
        node.op_ == Op::EOpTraceNV || node.op_ == Op::EOpExecuteCallableNV) {
        module.ray_nv_ = true;
        const Word op  = node.op_ == Op::EOpTraceNV                ? kOpTraceNV
                         : node.op_ == Op::EOpExecuteCallableNV    ? kOpExecuteCallableNV
                         : node.op_ == Op::EOpIgnoreIntersectionNV ? kOpIgnoreIntersectionNV
                                                                   : kOpTerminateRayNV;
        Append(module.body_, op, {}, args);
        return 0;
    }
    if (node.op_ == Op::EOpReportIntersection && args.size() == 2) {
        module.ray_nv_ |= name.ends_with(Text::kNvSuffix);
        return Result(module, kOpReportIntersectionKHR, type, args);
    }
    if (args.empty() && node.op_ >= Op::EOpMemoryBarrier && node.op_ <= Op::EOpGroupMemoryBarrier) {
        /*
         * Publish only the storage classes named by the builtin. Only the group
         * variant restricts the memory scope to the current workgroup.
         */
        constexpr Word kAcquireRelease = 0x8;
        constexpr Word kUniform        = 0x40;
        constexpr Word kShared         = 0x100;
        constexpr Word kAtomicCounter  = 0x400;
        constexpr Word kImage          = 0x800;
        Word           memory          = kUniform | kShared | kAtomicCounter | kImage;
        switch (node.op_) {
        case Op::EOpMemoryBarrierBuffer: memory = kUniform; break;
        case Op::EOpMemoryBarrierShared: memory = kShared; break;
        case Op::EOpMemoryBarrierImage:  memory = kImage; break;
        case Op::EOpMemoryBarrierAtomicCounter:
            // Vulkan has no atomic counter storage class.
            Reject(node, Message::kAtomicCounterBarrier);
        case Op::EOpGroupMemoryBarrier:
        case Op::EOpMemoryBarrier:      break;
        default:                        Reject(node, Message::kBuiltinArguments);
        }
        const bool group     = node.op_ == Op::EOpGroupMemoryBarrier;
        const Word scope     = Literal(module, Basic::EbtUint, group ? 2 : 1, node);
        const Word semantics = Literal(module, Basic::EbtUint, memory | kAcquireRelease, node);
        Emit(module.body_, kOpMemoryBarrier, {scope, semantics});
        return 0;
    }
    if (name == Text::kBarrier) {
        /*
         * Workgroup execution synchronizes shared memory outside tessellation control.
         */
        const bool control   = module.program_.GetStage() == Stage::EShLangTessControl;
        const Word workgroup = Literal(module, Basic::EbtUint, 2, node);
        const Word scope     = control ? Literal(module, Basic::EbtUint, 4, node) : workgroup;
        const Word semantics = Literal(module, Basic::EbtUint, control ? 0 : 0x108, node);
        Emit(module.body_, kOpControlBarrier, {workgroup, scope, semantics});
        return 0;
    }
    const auto* first = node.GetChild() ? node.GetChild()->GetSibling() : nullptr;
    if (!first || !first->GetTarget() || args.empty()) {
        Reject(node, Message::kBuiltin + name + Text::kQuote);
    }
    const auto& input = Type(*first->GetTarget());
    /*
     * Vulkan requires a 32-bit base for bit counting. Zero extension keeps
     * narrow negative operands from contributing high sign bits.
     */
    const auto bits = BitWidth(input.basic_type_);
    if (node.op_ == Op::EOpBitCount && bits && bits < 32 && args.size() == 1) {
        const Word widened = Numeric(module, Basic::EbtUint, input.vector_size_, node);
        const Word source  = Value(module, kOpUConvert, widened, {args[0]});
        const Word target  = Numeric(module, Basic::EbtInt, input.vector_size_, node);
        const Word total   = Value(module, kOpBitCount, target, {source});
        return type == target ? total : Value(module, kOpSConvert, type, {total});
    }
    if (bits != 32 && (node.op_ == Op::EOpBitCount || name == Text::kBitfieldReverse ||
                       node.op_ == Op::EOpBitfieldInsert || node.op_ == Op::EOpBitfieldExtract ||
                       node.op_ == Op::EOpFindLSB || node.op_ == Op::EOpFindMSB)) {
        Reject(node, Message::kBuiltinArguments);
    }
    switch (node.op_) {
    case Op::EOpMul:
        if (input.matrix_cols_ && args.size() == 2) {
            return Columns(module, node, input, kOpFMul, args[0], args[1]);
        }
        break;
    case Op::EOpOuterProduct:   return Result(module, kOpOuterProduct, type, args);
    case Op::EOpIsNan:          return Result(module, kOpIsNan, type, args);
    case Op::EOpIsInf:          return Result(module, kOpIsInf, type, args);
    case Op::EOpBitfieldInsert: return Result(module, kOpBitFieldInsert, type, args);
    case Op::EOpBitfieldExtract:
        return Result(
            module,
            Signed(input.basic_type_) ? kOpBitFieldSExtract : kOpBitFieldUExtract,
            type,
            args);
    case Op::EOpDPdxFine:
    case Op::EOpDPdyFine:
    case Op::EOpFwidthFine:
    case Op::EOpDPdxCoarse:
    case Op::EOpDPdyCoarse:
    case Op::EOpFwidthCoarse: {
        if (module.program_.GetStage() != Stage::EShLangFragment) {
            Reject(node, Message::kBuiltinArguments);
        }
        module.capabilities_ |= 1ull << kCapabilityDerivativeControl;
        const Word opcode = node.op_ == Op::EOpDPdxFine     ? kOpDPdxFine
                            : node.op_ == Op::EOpDPdyFine   ? kOpDPdyFine
                            : node.op_ == Op::EOpFwidthFine ? kOpFwidthFine
                            : node.op_ == Op::EOpDPdxCoarse ? kOpDPdxCoarse
                            : node.op_ == Op::EOpDPdyCoarse ? kOpDPdyCoarse
                                                            : kOpFwidthCoarse;
        return Result(module, opcode, type, args);
    }
    default: break;
    }
    if (args.size() == 1) {
        if (name == Text::kBitCount || name == Text::kBitfieldReverse) {
            return Result(
                module, name == Text::kBitCount ? kOpBitCount : kOpBitReverse, type, args);
        }
        if (node.op_ == Op::EOpPackFloat2x16 || node.op_ == Op::EOpUnpackFloat2x16 ||
            name == Text::kFloatBitsToInt || name == Text::kFloatBitsToUint ||
            name == Text::kIntBitsToFloat || name == Text::kUintBitsToFloat) {
            return Result(module, kOpBitcast, type, args);
        }
    }
    if (node.op_ == Op::EOpVectorLogicalNot && args.size() == 1) {
        return Result(module, kOpLogicalNot, type, args);
    }
    if (args.size() == 2 &&
        (node.op_ == Op::EOpVectorEqual || node.op_ == Op::EOpVectorNotEqual ||
         (node.op_ >= Op::EOpLessThan && node.op_ <= Op::EOpGreaterThanEqual))) {
        return Result(module, BinaryOpcode(node.op_, input.basic_type_, node), type, args);
    }
    if (node.op_ == Op::EOpMod && args.size() == 2 && Floating(input.basic_type_)) {
        const auto& divisor = Type(*first->GetSibling()->GetTarget());
        if (divisor.vector_size_ == 1 && input.vector_size_ > 1) {
            args[1] = Broadcast(module, args[1], type, input.vector_size_);
        }
        return Result(module, kOpFMod, type, args);
    }
    if (input.basic_type_ == Basic::EbtSampler) {
        if (node.op_ == Op::EOpImageStore && args.size() == 3 && !input.qualifier_.readonly_) {
            Append(module.body_, kOpImageWrite, {}, args);
            return 0;
        }
        if (node.op_ == Op::EOpImageLoad && args.size() == 2 && !input.qualifier_.writeonly_) {
            return Result(module, kOpImageRead, type, args);
        }
        if (node.op_ == Op::EOpImageQuerySize && args.size() == 1) {
            module.capabilities_ |= 1ull << kCapabilityImageQuery;
            return Result(module, kOpImageQuerySize, type, args);
        }
        if (node.op_ == Op::EOpTextureGather && (args.size() == 2 || args.size() == 3)) {
            const Word component =
                args.size() == 3 ? args[2] : Literal(module, Basic::EbtInt, 0, node);
            return Value(module, kOpImageGather, type, {args[0], args[1], component});
        }
        if (node.op_ == Op::EOpTextureQueryLod && args.size() == 2) {
            module.capabilities_ |= 1ull << kCapabilityImageQuery;
            return Result(module, kOpImageQueryLod, type, args);
        }
        /*
         * Size, level count and fetch instructions operate on an image without its sampler.
         */
        if (!input.sampler_.image_ &&
            (node.op_ == Op::EOpTextureQuerySize || node.op_ == Op::EOpTextureFetch ||
             node.op_ == Op::EOpTextureQueryLevels)) {
            const Word image = Value(module, kOpImage, ImageType(module, input, node), {args[0]});
            if (node.op_ == Op::EOpTextureFetch && args.size() == 3) {
                return Value(
                    module, kOpImageFetch, type, {image, args[1], kImageOperandLod, args[2]});
            }
            module.capabilities_ |= 1ull << kCapabilityImageQuery;
            if (node.op_ == Op::EOpTextureQuerySize && args.size() == 2) {
                return Value(module, kOpImageQuerySizeLod, type, {image, args[1]});
            }
            if (node.op_ == Op::EOpTextureQueryLevels && args.size() == 1) {
                return Value(module, kOpImageQueryLevels, type, {image});
            }
        }
    }
    if (name == Text::kMix && args.size() == 3 &&
        Type(*node.GetLastChild()->GetTarget()).basic_type_ == Basic::EbtBool) {
        return Value(module, kOpSelect, type, {args[2], args[1], args[0]});
    }
    if ((name == Text::kTexture || name == Text::kTexture2D) && args.size() == 2 &&
        module.program_.GetStage() == Stage::EShLangFragment) {
        return Result(module, kOpImageSampleImplicitLod, type, args);
    }
    if (name == Text::kTextureLod && args.size() == 3) {
        return Value(
            module, kOpImageSampleExplicitLod, type, {args[0], args[1], kImageOperandLod, args[2]});
    }
    if (name == Text::kDot && Floating(input.basic_type_)) {
        return Result(module, input.vector_size_ == 1 ? kOpFMul : kOpDot, type, args);
    }
    if (name == Text::kAny || name == Text::kAll) {
        return Result(module, name == Text::kAny ? kOpAny : kOpAll, type, args);
    }
    if (name == Text::kTranspose) {
        return Result(module, kOpTranspose, type, args);
    }
    if (name == Text::kDFdx || name == Text::kDFdy || name == Text::kFwidth) {
        return Result(
            module,
            name == Text::kDFdx   ? kOpDPdx
            : name == Text::kDFdy ? kOpDPdy
                                  : kOpFwidth,
            type,
            args);
    }

    /*
     * The extended instruction table below covers floating point overloads only.
     */
    static constexpr std::pair<std::string_view, Word> kMath[] = {
        {        Text::kSin,           kExtSin},
        {        Text::kCos,           kExtCos},
        {        Text::kTan,           kExtTan},
        {       Text::kAsin,          kExtAsin},
        {       Text::kAcos,          kExtAcos},
        {       Text::kAtan,          kExtAtan},
        {        Text::kPow,           kExtPow},
        {        Text::kExp,           kExtExp},
        {        Text::kLog,           kExtLog},
        {       Text::kExp2,          kExtExp2},
        {       Text::kLog2,          kExtLog2},
        {       Text::kSqrt,          kExtSqrt},
        {Text::kInversesqrt,   kExtInverseSqrt},
        {        Text::kAbs,          kExtFAbs},
        {       Text::kSign,         kExtFSign},
        {      Text::kFloor,         kExtFloor},
        {       Text::kCeil,          kExtCeil},
        {      Text::kFract,         kExtFract},
        {      Text::kRound,         kExtRound},
        {      Text::kTrunc,         kExtTrunc},
        {        Text::kMin,          kExtFMin},
        {        Text::kMax,          kExtFMax},
        {      Text::kClamp,        kExtFClamp},
        {        Text::kMix,          kExtFMix},
        {       Text::kStep,          kExtStep},
        { Text::kSmoothstep,    kExtSmoothStep},
        {     Text::kLength,        kExtLength},
        {   Text::kDistance,      kExtDistance},
        {      Text::kCross,         kExtCross},
        {  Text::kNormalize,     kExtNormalize},
        {    Text::kReflect,       kExtReflect},
        {    Text::kRefract,       kExtRefract},
        {Text::kFaceforward,   kExtFaceForward},
        {    Text::kRadians,       kExtRadians},
        {    Text::kDegrees,       kExtDegrees},
        {    Text::kInverse, kExtMatrixInverse},
        {Text::kDeterminant,   kExtDeterminant}
    };
    Word instruction = 0;
    for (const auto& [spelling, number] : kMath) {
        if (name == spelling) {
            instruction = number;
            break;
        }
    }
    switch (node.op_) {
    case Op::EOpRoundEven: instruction = kExtRoundEven; break;
    case Op::EOpFma:       instruction = kExtFma; break;
    case Op::EOpSinh:      instruction = kExtSinh; break;
    case Op::EOpCosh:      instruction = kExtCosh; break;
    case Op::EOpTanh:      instruction = kExtTanh; break;
    case Op::EOpAsinh:     instruction = kExtAsinh; break;
    case Op::EOpAcosh:     instruction = kExtAcosh; break;
    case Op::EOpAtanh:     instruction = kExtAtanh; break;
    default:               break;
    }
    if (node.op_ == Op::EOpLdexp && args.size() == 2 && Floating(input.basic_type_)) {
        instruction = kExtLdexp;
    }
    if (name == Text::kAtan && args.size() == 2) {
        instruction = kExtAtan2;
    }
    /*
     * Integer and floating-point overloads have different extended opcodes.
     * Packed normalized values change shape and never broadcast their operand.
     */
    Word packing = 0;
    switch (node.op_) {
    case Op::EOpPackSnorm4x8:    packing = kExtPackSnorm4x8; break;
    case Op::EOpPackUnorm4x8:    packing = kExtPackUnorm4x8; break;
    case Op::EOpPackSnorm2x16:   packing = kExtPackSnorm2x16; break;
    case Op::EOpPackUnorm2x16:   packing = kExtPackUnorm2x16; break;
    case Op::EOpPackHalf2x16:    packing = kExtPackHalf2x16; break;
    case Op::EOpUnpackSnorm2x16: packing = kExtUnpackSnorm2x16; break;
    case Op::EOpUnpackUnorm2x16: packing = kExtUnpackUnorm2x16; break;
    case Op::EOpUnpackHalf2x16:  packing = kExtUnpackHalf2x16; break;
    case Op::EOpUnpackSnorm4x8:  packing = kExtUnpackSnorm4x8; break;
    case Op::EOpUnpackUnorm4x8:  packing = kExtUnpackUnorm4x8; break;
    default:                     break;
    }
    const bool packed = packing != 0;
    if (packed && args.size() == 1) {
        instruction = packing;
    } else if (BitWidth(input.basic_type_) && !Floating(input.basic_type_)) {
        const bool signedValue = Signed(input.basic_type_);
        if (node.op_ == Op::EOpFindLSB) {
            instruction = kExtFindILsb;
        } else if (node.op_ == Op::EOpFindMSB) {
            instruction = signedValue ? kExtFindSMsb : kExtFindUMsb;
        } else if (name == Text::kMin) {
            instruction = signedValue ? kExtSMin : kExtUMin;
        } else if (name == Text::kMax) {
            instruction = signedValue ? kExtSMax : kExtUMax;
        } else if (name == Text::kClamp) {
            instruction = signedValue ? kExtSClamp : kExtUClamp;
        } else if (signedValue && name == Text::kSign) {
            instruction = kExtSSign;
        } else if (signedValue && name == Text::kAbs) {
            instruction = kExtSAbs;
        } else {
            instruction = 0;
        }
    } else if (!Floating(input.basic_type_)) {
        instruction = 0;
    }
    if (!instruction) {
        Reject(node, Message::kBuiltinOverload + name + Text::kQuote);
    }

    /*
     * Expand scalar factors for vector interpolation. Refract keeps its scalar eta.
     */
    auto* entry = first;
    for (auto& argument : args) {
        const auto& source = Type(*entry->GetTarget());
        if (instruction == kExtLdexp && entry != first) {
            if (source.basic_type_ != Basic::EbtInt || source.vector_size_ != input.vector_size_) {
                Reject(node, Message::kBuiltinArguments);
            }
            entry = entry->GetSibling();
            continue;
        }
        if (source.basic_type_ != input.basic_type_) {
            Reject(node, Message::kBuiltinArguments);
        }
        if (!packed && node.type_.vector_size_ > 1 && source.vector_size_ == 1 &&
            name != Text::kRefract) {
            argument = Broadcast(module, argument, type, node.type_.vector_size_);
        }
        entry = entry->GetSibling();
    }
    if (!module.math_) {
        module.math_ = module.next_++;
    }
    const Word id = module.next_++;
    Append(module.body_, kOpExtInst, {type, id, module.math_, instruction}, args);
    return id;
}

}
