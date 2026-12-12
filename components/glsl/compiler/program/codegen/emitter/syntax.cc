/**
 * @file syntax.cc
 * @brief Prints typed values and expressions with explicit grouping and target-specific operations.
 */

#include "syntax.h"
#include "../literals.h"
#include "interface.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>

namespace XOS::Glsl::Detail::Source {

/**
 * @brief Spells a scalar, vector, matrix or combined sampler type.
 * @param writer Current translation.
 * @param type Resolved value type.
 * @param node Location for unsupported features.
 * @throws Codegen::Diagnostic For unavailable types.
 */
void WriteType(Writer& writer, const IrType& type, const IrNode& node) {
    auto&      text  = writer.text_;
    const bool glsl  = IsGlsl(writer);
    const auto basic = type.basic_type_;
    if (type.tensor_rank_arm_ || type.qualifier_.spirv_by_reference_) {
        Fail(node, Message::kClientFeature);
    }
    if (type.array_sizes_) {
        Fail(node, Message::kArrayValue);
    }
    if (basic == Basic::EbtVoid) {
        text += Text::kVoid;
        return;
    }
    if (basic == Basic::EbtSampler && glsl && type.sampler_.combined_ && !type.sampler_.arrayed_ &&
        !type.sampler_.shadow_ && !type.sampler_.ms_ && type.sampler_.type_ == Basic::EbtFloat &&
        type.sampler_.dim_ == IrSamplerDim::Esd2D) {
        text += Text::kSampler2D;
        return;
    }
    if (basic == Basic::EbtUint && IsLegacy(writer)) {
        Fail(node, Message::kUnsignedVersion);
    }
    if (type.matrix_cols_) {
        if (basic != Basic::EbtFloat || (type.matrix_cols_ != type.matrix_rows_ &&
                                         (writer.version_ == 110 || writer.version_ == 100))) {
            Fail(node, Message::kMatrixType);
        }

        /*
         * GLSL and Metal name columns first. HLSL names rows first.
         */
        const bool hlsl = writer.target_ == Target::HLSL;
        text += glsl ? Text::kMatrix : Text::kFloat;
        Number(writer, hlsl ? type.matrix_rows_ : type.matrix_cols_);
        if (!glsl || type.matrix_cols_ != type.matrix_rows_) {
            text += Text::kDimensionSeparator;
            Number(writer, hlsl ? type.matrix_cols_ : type.matrix_rows_);
        }
        return;
    }
    const bool vector = glsl && type.vector_size_ > 1;
    switch (basic) {
    case Basic::EbtFloat: text += vector ? Text::kVector : Text::kFloat; break;
    case Basic::EbtInt:   text += vector ? Text::kIntVector : Text::kInt; break;
    case Basic::EbtUint:  text += vector ? Text::kUintVector : Text::kUint; break;
    case Basic::EbtBool:  text += vector ? Text::kBoolVector : Text::kBool; break;
    default:              Fail(node, Message::kSourceType);
    }
    if (type.vector_size_ > 1) {
        Number(writer, type.vector_size_);
    }
}

/**
 * @brief Prints a single literal without dependence on locale or source text.
 * @param writer Current translation.
 * @param value Stored frontend value.
 * @param node Literal source node.
 * @throws Codegen::Diagnostic For unsupported or nonfinite literals.
 */
static void Scalar(Writer& writer, const IrConstantValue& value, const IrNode& node) {
    auto& text = writer.text_;
    if (const auto* v = std::get_if<double>(&value)) {
        /*
         * Round once to the original binary32 domain, including negative zero.
         */
        const float number = static_cast<float>(*v);
        if (!std::isfinite(number)) {
            Fail(node, Message::kFiniteValue);
        }
        char                   buffer[48];
        const auto             result = std::to_chars(buffer, buffer + sizeof(buffer), number);
        const std::string_view literal(buffer, result.ptr - buffer);
        text += literal;
        if (literal.find_first_of(Text::kDecimalMarkers) == std::string_view::npos) {
            text += Text::kDecimalSuffix;
        }
        if (!IsGlsl(writer)) {
            text += Text::kFloatSuffix;
        }
    } else if (const auto* v = std::get_if<int>(&value)) {
        if (*v == std::numeric_limits<int>::min()) {
            text += Text::kMinInt;
        } else {
            Number(writer, *v);
        }
    } else if (const auto* v = std::get_if<unsigned>(&value)) {
        if (IsLegacy(writer)) {
            Fail(node, Message::kUnsignedLiteralVersion);
        }
        Number(writer, *v);
        text += Text::kUintSuffix;
    } else if (const auto* v = std::get_if<bool>(&value)) {
        text += *v ? Text::kTrue : Text::kFalse;
    } else {
        Fail(node, Message::kLiteralType);
    }
}

/**
 * @brief Selects the infix spelling while preserving the resolved operator.
 * @param op Resolved operation.
 * @return Token or an empty view for special cases.
 */
static std::string_view Infix(Op op) noexcept {
    switch (op) {
    case Op::EOpAdd:                     return Text::kAdd;
    case Op::EOpSub:                     return Text::kSubtract;
    case Op::EOpMul:
    case Op::EOpVectorTimesScalar:
    case Op::EOpMatrixTimesScalar:
    case Op::EOpVectorTimesMatrix:
    case Op::EOpMatrixTimesVector:
    case Op::EOpMatrixTimesMatrix:       return Text::kMultiply;
    case Op::EOpDiv:                     return Text::kDivide;
    case Op::EOpMod:                     return Text::kRemainder;
    case Op::EOpAssign:                  return Text::kEqualSign;
    case Op::EOpAddAssign:               return Text::kAddAssign;
    case Op::EOpSubAssign:               return Text::kSubtractAssign;
    case Op::EOpMulAssign:
    case Op::EOpVectorTimesScalarAssign:
    case Op::EOpMatrixTimesScalarAssign: return Text::kMultiplyAssign;
    case Op::EOpDivAssign:               return Text::kDivideAssign;
    case Op::EOpModAssign:               return Text::kRemainderAssign;
    case Op::EOpLeftShiftAssign:         return Text::kShiftLeftAssign;
    case Op::EOpRightShiftAssign:        return Text::kShiftRightAssign;
    case Op::EOpAndAssign:               return Text::kAndAssign;
    case Op::EOpInclusiveOrAssign:       return Text::kOrAssign;
    case Op::EOpExclusiveOrAssign:       return Text::kXorAssign;
    case Op::EOpEqual:
    case Op::EOpVectorEqual:             return Text::kEqual;
    case Op::EOpNotEqual:
    case Op::EOpVectorNotEqual:          return Text::kNotEqual;
    case Op::EOpGreaterThan:             return Text::kGreater;
    case Op::EOpLessThan:                return Text::kLess;
    case Op::EOpGreaterThanEqual:        return Text::kGreaterEqual;
    case Op::EOpLessThanEqual:           return Text::kLessEqual;
    case Op::EOpLogicalAnd:              return Text::kLogicalAnd;
    case Op::EOpLogicalOr:               return Text::kLogicalOr;
    case Op::EOpLogicalXor:              return Text::kNotEqual;
    case Op::EOpAnd:                     return Text::kBitAnd;
    case Op::EOpInclusiveOr:             return Text::kBitOr;
    case Op::EOpExclusiveOr:             return Text::kBitXor;
    case Op::EOpRightShift:              return Text::kShiftRight;
    case Op::EOpLeftShift:               return Text::kShiftLeft;
    case Op::EOpComma:                   return Text::kComma;
    default:                             return {};
    }
}

/**
 * @brief Reads one folded vector or member index.
 * @param node Selector node.
 * @return Nonnegative ordinal.
 * @throws Codegen::Diagnostic For an invalid selector.
 */
static unsigned Selector(const IrNode& node) {
    const auto* constant = node.As<IrConstantUnion>();
    if (constant && constant->const_array_.Size() == 1) {
        const auto& value = constant->const_array_[0].GetValue();
        if (const auto* number = std::get_if<int>(&value); number && *number >= 0) {
            return unsigned(*number);
        }
        if (const auto* number = std::get_if<unsigned>(&value)) {
            return *number;
        }
    }
    Fail(node, Message::kSelector);
}

/**
 * @brief Lowers a lazy GLSL expression before the current statement because Shader Model 5 can
 * evaluate both operands.
 * @param writer Current HLSL translation.
 * @param node Logical operation or conditional expression.
 * @param binary Logical operation, null for a conditional expression.
 * @throws Codegen::Diagnostic If a loop header would require repeated evaluation.
 */
static void Conditional(Writer& writer, const IrNode& node, const IrBinary* binary) {
    if (writer.statement_ == std::string::npos) {
        Fail(node, Message::kBranchPlacement);
    }
    auto&      text      = writer.text_;
    const auto start     = writer.statement_;
    const auto insertion = text.size();
    const auto id        = writer.temporary_++;
    const auto name      = [&] {
        text += Text::kConditional;
        Number(writer, id);
    };
    Indent(writer);
    WriteType(writer, TypeOf(node), node);
    text += Text::kSpace;
    name();
    text += Text::kEndStatement;
    writer.statement_ = text.size();
    Indent(writer);
    text += Text::kIf;
    Expression(writer, Operand(node, binary ? Role::LEFT : Role::CONDITION));
    text += Text::kBeginIfBody;
    for (bool positive : {true, false}) {
        ++writer.depth_;
        writer.statement_ = text.size();
        Indent(writer);
        name();
        text += Text::kAssign;
        if (!binary) {
            Expression(writer, Operand(node, positive ? Role::TRUE_BLOCK : Role::FALSE_BLOCK));
        } else if (positive == (binary->op_ == Op::EOpLogicalAnd)) {
            Expression(writer, Operand(node, Role::RIGHT));
        } else {
            text += positive ? Text::kTrue : Text::kFalse;
        }
        text += Text::kEndStatement;
        --writer.depth_;
        Indent(writer);
        text += positive ? Text::kElseBlock : Text::kEndScope;
    }

    /*
     * Move the completed branch ahead of its consumer in the same buffer.
     * Offsets survive growth and nested branches stay inside the selected arm.
     */
    std::rotate(text.begin() + start, text.begin() + insertion, text.end());
    writer.statement_ = start + (text.size() - insertion);
    name();
}

/**
 * @brief Handles lvalues, matrix products and binary operations.
 * @param writer Current translation.
 * @param node Resolved binary node.
 * @throws Codegen::Diagnostic For unsupported operator semantics.
 */
static void Binary(Writer& writer, const IrBinary& node) {
    const auto& left  = Operand(node, Role::LEFT);
    const auto& right = Operand(node, Role::RIGHT);
    const auto  op    = node.op_;
    auto&       text  = writer.text_;
    if (writer.target_ == Target::HLSL && op == Op::EOpComma) {
        /*
         * Sequence the left operand before any generated branch in the right operand.
         */
        if (writer.statement_ == std::string::npos) {
            Fail(node, Message::kBranchPlacement);
        }
        const auto start     = writer.statement_;
        const auto insertion = text.size();
        writer.statement_    = insertion;
        Indent(writer);
        Expression(writer, left);
        text += Text::kEndStatement;
        std::rotate(text.begin() + start, text.begin() + insertion, text.end());
        writer.statement_ = start + (text.size() - insertion);
        Expression(writer, right);
        return;
    }
    if (writer.target_ == Target::HLSL && (op == Op::EOpLogicalAnd || op == Op::EOpLogicalOr)) {
        Conditional(writer, node, &node);
        return;
    }
    if (op == Op::EOpIndexDirect || op == Op::EOpIndexIndirect) {
        if (writer.target_ == Target::HLSL && TypeOf(left).matrix_cols_) {
            Fail(node, Message::kMatrixColumn);
        }
        Expression(writer, left);
        text += Text::kOpenBracket;
        Expression(writer, right);
        text += Text::kCloseBracket;
        return;
    }
    if (op == Op::EOpIndexDirectStruct) {
        const auto* fields = TypeOf(left).structure_;
        const auto  index  = Selector(right);
        if (!fields || index >= fields->size() || !(*fields)[index].type_ ||
            !(*fields)[index].type_->field_name_) {
            Fail(node, Message::kBlockMember);
        }
        const auto start = text.size();
        Expression(writer, left);

        /*
         * Unnamed GLSL interface blocks expose members at global scope.
         * Native storage buffers expose the single runtime array directly.
         */
        if (IsGlsl(writer) || !(*fields)[index].type_->array_sizes_) {
            if (text.size() != start) {
                text += Text::kDotSeparator;
            }
            text += *(*fields)[index].type_->field_name_;
        }
        return;
    }
    if (op == Op::EOpVectorSwizzle) {
        Expression(writer, left);
        text += Text::kDotSeparator;
        for (auto* item = right.GetChild(); item; item = item->GetSibling()) {
            if (!item->GetTarget()) {
                Fail(node, Message::kMissingComponent);
            }
            const auto index = Selector(*item->GetTarget());
            if (index >= 4) {
                Fail(node, Message::kComponent);
            }
            text += Text::kComponents[index];
        }
        return;
    }
    const auto token = Infix(op);
    if (token.empty()) {
        Fail(node, Message::kOperatorVersion);
    }
    if (IsLegacy(writer)) {
        switch (op) {
        case Op::EOpMod:
        case Op::EOpAnd:
        case Op::EOpInclusiveOr:
        case Op::EOpExclusiveOr:
        case Op::EOpLeftShift:
        case Op::EOpRightShift:
        case Op::EOpModAssign:
        case Op::EOpAndAssign:
        case Op::EOpInclusiveOrAssign:
        case Op::EOpExclusiveOrAssign:
        case Op::EOpLeftShiftAssign:
        case Op::EOpRightShiftAssign:  Fail(node, Message::kOperatorVersion);
        default:                       break;
        }
    }

    /*
     * HLSL uses mul for linear algebra. Vector comparisons require a scalar reduction.
     */
    const bool product = writer.target_ == Target::HLSL &&
                         (op == Op::EOpMatrixTimesMatrix || op == Op::EOpMatrixTimesVector ||
                          op == Op::EOpVectorTimesMatrix);
    const bool reduction = !IsGlsl(writer) && TypeOf(left).vector_size_ > 1 &&
                           node.type_.vector_size_ == 1 &&
                           (token == Text::kEqual || token == Text::kNotEqual);
    if (product) {
        text += Text::kMul;
    }
    if (reduction) {
        text += token == Text::kEqual ? Text::kAll : Text::kAny;
    }
    text += Text::kOpenParen;
    Expression(writer, left);
    if (product) {
        text += Text::kSeparator;
    } else {
        text += Text::kSpace;
        text += token;
        text += Text::kSpace;
    }
    Expression(writer, right);
    text += Text::kCloseParen;
}

/**
 * @brief Maps constructor and builtin calls while preserving operand order.
 * @param writer Current translation.
 * @param node Typed aggregate.
 * @throws Codegen::Diagnostic For unavailable overloads.
 */
static void Call(Writer& writer, const IrAggregate& node) {
    auto& text  = writer.text_;
    auto* first = node.GetChild();
    if (first && (node.syntax_ == Syntax::CALL || node.syntax_ == Syntax::CONSTRUCTOR)) {
        first = first->GetSibling();
    }
    const bool constructor =
        node.syntax_ == Syntax::CONSTRUCTOR || node.syntax_ == Syntax::IMPLICIT_CONSTRUCTOR;
    if (constructor) {
        if (!IsGlsl(writer) && node.type_.matrix_cols_) {
            Fail(node, Message::kMatrixConstruction);
        }
        WriteType(writer, node.type_, node);
    } else if (node.syntax_ == Syntax::CALL) {
        std::string_view name = node.name_;
        if (node.op_ != Op::EOpFunctionCall) {
            if (IsLegacy(writer) &&
                (name == Text::kTextureLod || name == Text::kTexelFetch ||
                 name == Text::kTextureSize || name == Text::kRound || name == Text::kTrunc ||
                 name == Text::kIsnan || name == Text::kIsinf || name == Text::kTranspose ||
                 name == Text::kInverse)) {
                Fail(node, Message::kBuiltinVersion);
            }
            if (writer.target_ == Target::ESSL && writer.version_ == 100 &&
                (name == Text::kDFdx || name == Text::kDFdy || name == Text::kFwidth)) {
                Fail(node, Message::kDerivativeVersion);
            }
            const bool bits = name == Text::kBitCount || name == Text::kBitfieldReverse;
            const bool reinterpret =
                name == Text::kFloatBitsToInt || name == Text::kFloatBitsToUint ||
                name == Text::kIntBitsToFloat || name == Text::kUintBitsToFloat;
            if ((bits || reinterpret) && IsGlsl(writer)) {
                const unsigned minimum =
                    writer.target_ == Target::ESSL ? (bits ? 310u : 300u) : (bits ? 400u : 330u);
                if (writer.version_ < minimum) {
                    Fail(node, Message::kBuiltinVersion);
                }
            }
            if ((bits || reinterpret) && !IsGlsl(writer)) {
                /*
                 * Native bit queries may return unsigned lanes. Reconstruct the
                 * declared result type, including the signed GLSL bitCount result.
                 */
                if (!first || !first->GetTarget() || first->GetSibling()) {
                    Fail(node, Message::kArgument);
                }
                const bool hlsl = writer.target_ == Target::HLSL;
                if (bits) {
                    WriteType(writer, node.type_, node);
                    text += Text::kOpenParen;
                    text += name == Text::kBitCount
                                ? (hlsl ? Text::kHlslCountBits : Text::kMetalCountBits)
                                : (hlsl ? Text::kHlslReverseBits : Text::kMetalReverseBits);
                } else if (hlsl) {
                    text += name == Text::kFloatBitsToUint  ? Text::kHlslAsUint
                            : name == Text::kFloatBitsToInt ? Text::kHlslAsInt
                                                            : Text::kHlslAsFloat;
                } else {
                    text += Text::kMetalAsType;
                    WriteType(writer, node.type_, node);
                    text += Text::kGreater;
                }
                text += Text::kOpenParen;
                Expression(writer, *first->GetTarget());
                text += Text::kCloseParen;
                if (bits) {
                    text += Text::kCloseParen;
                }
                return;
            }
            if (name == Text::kTexture || name == Text::kTexture2D) {
                if (!first || !first->GetTarget() || !first->GetSibling() ||
                    first->GetSibling()->GetSibling() || !first->GetSibling()->GetTarget() ||
                    TypeOf(*first->GetTarget()).sampler_.dim_ != IrSamplerDim::Esd2D) {
                    Fail(node, Message::kTextureArguments);
                }
                if (!IsGlsl(writer)) {
                    const auto* sampler = first->GetTarget()->As<IrSymbol>();
                    if (!sampler || !writer.entry_ ||
                        writer.program_.GetStage() != Stage::EShLangFragment) {
                        Fail(node, Message::kFragmentSampler);
                    }
                    WriteName(writer, *sampler);
                    text += writer.target_ == Target::HLSL ? Text::kHlslSample : Text::kMetalSample;
                    WriteName(writer, *sampler);
                    text += Text::kSamplerArgument;
                    Expression(writer, *first->GetSibling()->GetTarget());
                    text += Text::kCloseParen;
                    return;
                }
                name = IsLegacy(writer) ? Text::kTexture2D : Text::kTexture;
            } else if (!IsGlsl(writer)) {
                /*
                 * Only map operations whose argument order and overload semantics agree.
                 */
                constexpr std::string_view kCommon[] = {
                    Text::kSin,        Text::kCos,       Text::kTan,         Text::kAsin,
                    Text::kAcos,       Text::kAtan,      Text::kPow,         Text::kSqrt,
                    Text::kExp,        Text::kExp2,      Text::kLog,         Text::kLog2,
                    Text::kAbs,        Text::kSign,      Text::kFloor,       Text::kCeil,
                    Text::kMin,        Text::kMax,       Text::kClamp,       Text::kStep,
                    Text::kSmoothstep, Text::kLength,    Text::kDistance,    Text::kDot,
                    Text::kCross,      Text::kNormalize, Text::kReflect,     Text::kRefract,
                    Text::kMix,        Text::kFract,     Text::kInversesqrt, Text::kDFdx,
                    Text::kDFdy,       Text::kFwidth,    Text::kAll,         Text::kAny};
                if (std::find(std::begin(kCommon), std::end(kCommon), name) == std::end(kCommon)) {
                    Fail(node, Message::kNativeBuiltin + node.name_ + Text::kQuote);
                }
                if (name == Text::kAtan && first && first->GetSibling()) {
                    name = Text::kAtan2;
                }
                if (name == Text::kInversesqrt) {
                    name = Text::kRsqrt;
                }
                if (name == Text::kMix && first && node.GetLastChild()->GetTarget() &&
                    TypeOf(*node.GetLastChild()->GetTarget()).basic_type_ == Basic::EbtBool) {
                    Fail(node, Message::kBooleanMix);
                }
                if (writer.target_ == Target::HLSL) {
                    if (name == Text::kMix) {
                        name = Text::kLerp;
                    }
                    if (name == Text::kFract) {
                        name = Text::kFrac;
                    }
                    if (name == Text::kDFdx) {
                        name = Text::kDdx;
                    }
                    if (name == Text::kDFdy) {
                        name = Text::kDdy;
                    }
                } else {
                    if (name == Text::kDFdx) {
                        name = Text::kMetalDfdx;
                    }
                    if (name == Text::kDFdy) {
                        name = Text::kMetalDfdy;
                    }
                }
            }
        }
        text += name;
    } else {
        Fail(node, Message::kExpressionGroup);
    }
    text += Text::kOpenParen;
    for (auto* arg = first; arg; arg = arg->GetSibling()) {
        if (!arg->GetTarget()) {
            Fail(node, Message::kArgument);
        }
        if (arg != first) {
            text += Text::kSeparator;
        }
        Expression(writer, *arg->GetTarget());
    }
    text += Text::kCloseParen;
}

/**
 * @brief Prints a typed expression from its semantic nodes only.
 * @param writer Current translation.
 * @param node Expression tree.
 * @throws Codegen::Diagnostic For an unsupported expression.
 */
void Expression(Writer& writer, const IrNode& node) {
    auto& text = writer.text_;
    if (const auto* call = node.As<IrAggregate>();
        call && (call->op_ == Op::EOpDepthAttachmentReadEXT ||
                 call->op_ == Op::EOpStencilAttachmentReadEXT ||
                 call->op_ == Op::EOpColorAttachmentReadEXT)) {
        Fail(node, Message::kClientFeature);
    }
    if (const auto* symbol = node.As<IrSymbol>()) {
        WriteName(writer, *symbol);
        return;
    }
    if (const auto* value = node.As<IrConstantUnion>()) {
        const auto& type = value->type_;
        if (type.array_sizes_ || type.structure_ || (!IsGlsl(writer) && type.matrix_cols_) ||
            type.basic_type_ == Basic::EbtDouble) {
            Fail(node, Message::kFoldedAggregate);
        }
        const auto count = value->const_array_.Size();
        if (!count) {
            Fail(node, Message::kLiteral);
        }
        if (count > 1) {
            WriteType(writer, type, node);
            text += Text::kOpenParen;
        }
        for (std::size_t i = 0; i < count; ++i) {
            if (i) {
                text += Text::kSeparator;
            }
            Scalar(writer, value->const_array_[i].GetValue(), node);
        }
        if (count > 1) {
            text += Text::kCloseParen;
        }
        return;
    }
    if (const auto* binary = node.As<IrBinary>()) {
        Binary(writer, *binary);
        return;
    }
    if (const auto* unary = node.As<IrUnary>()) {
        const auto& child = Operand(node, Role::OPERAND);
        const auto  op    = unary->op_;
        if (op == Op::EOpConvNumeric) {
            WriteType(writer, unary->type_, node);
        }
        text += Text::kOpenParen;
        switch (op) {
        case Op::EOpConvNumeric:
        case Op::EOpCopyObject:
        case Op::EOpPostIncrement:
        case Op::EOpPostDecrement: break;
        case Op::EOpPreIncrement:  text += Text::kIncrement; break;
        case Op::EOpPreDecrement:  text += Text::kDecrement; break;
        case Op::EOpNegative:      text += Text::kNegate; break;
        case Op::EOpLogicalNot:    text += Text::kNot; break;
        case Op::EOpBitwiseNot:
            if (IsLegacy(writer)) {
                Fail(node, Message::kBitwiseVersion);
            }
            text += Text::kComplement;
            break;
        default: Fail(node, Message::kUnaryOperation);
        }
        Expression(writer, child);
        if (op == Op::EOpPostIncrement) {
            text += Text::kIncrement;
        }
        if (op == Op::EOpPostDecrement) {
            text += Text::kDecrement;
        }
        text += Text::kCloseParen;
        return;
    }
    if (const auto* call = node.As<IrAggregate>()) {
        Call(writer, *call);
        return;
    }
    if (node.As<IrSelection>()) {
        if (writer.target_ == Target::HLSL) {
            Conditional(writer, node, nullptr);
            return;
        }
        text += Text::kOpenParen;
        Expression(writer, Operand(node, Role::CONDITION));
        text += Text::kQuestion;
        Expression(writer, Operand(node, Role::TRUE_BLOCK));
        text += Text::kSemantic;
        Expression(writer, Operand(node, Role::FALSE_BLOCK));
        text += Text::kCloseParen;
        return;
    }
    Fail(node, Message::kExpression);
}

}
