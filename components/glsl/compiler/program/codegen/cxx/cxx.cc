/**
 * @file cxx.cc
 * @brief Emits a native C++17 shader from lowered GLSL IR.
 */

#include "cxx.h"
#include "../host-ast.h"
#include "../literals.h"

#include <iomanip>
#include <locale>
#include <sstream>

namespace GLSL {
namespace {

using namespace HostDetail;

/**
 * @brief Emits typed C++ declarations, expressions and shader entry points.
 */
class CxxEmitter final {
public:

    /**
     * @brief Indexes source declarations before emitting the native shader.
     * @param program Compiled GLSL shader.
     */
    explicit CxxEmitter(const Program& program) : module_(program) {
    }

    /**
     * @brief Generates shader state and a native entry point with named input and output records.
     * @return Self-contained C++17 source.
     */
    std::string Run() {
        std::string functions;
        for (std::size_t i = 0; i < module_.functions_.size(); ++i) {
            functions += Function(module_.functions_[i], Module::FunctionName(i));
        }
        const auto  global_count = module_.globals_.size();
        std::string initializes;
        for (std::size_t i = 0; i < global_count; ++i) {
            const auto global = module_.globals_[i];
            if (global.initializer_ != nullptr && global.storage_ != Storage::INPUT) {
                initializes += Text::kDoubleIndent + VariableName(*global.symbol_) + Text::kAssign +
                               Expression(*global.initializer_) + Text::kEndStatement;
            }
        }

        std::string inputs  = Text::kBeginInputs;
        std::string outputs = Text::kBeginOutputs;
        std::string state   = Text::kBeginShader;
        std::string bind;
        std::string publish;
        for (const auto& global : module_.globals_) {
            const auto& symbol = *global.symbol_;
            const auto  type   = Name(symbol.type_, symbol);
            const auto  id     = VariableName(symbol);
            const auto  name   = Text::kInterfacePrefix + std::string(global.name_);
            state += Text::kIndent + type + Text::kBlank + id + Text::kValueInitialize;
            if (global.storage_ == Storage::INPUT) {
                inputs += Text::kIndent + type + Text::kBlank + name + Text::kValueInitialize;
                bind += Text::kDoubleIndent + id + Text::kBindInput + name + Text::kEndStatement;
            } else if (global.storage_ == Storage::OUTPUT) {
                outputs += Text::kIndent + type + Text::kBlank + name + Text::kValueInitialize;
                publish += Text::kPublishOutput + name + Text::kAssign + id + Text::kEndStatement;
            }
        }

        std::string result(kCxxRuntime);
        result += Text::kNewline + inputs + Text::kEndStruct + outputs + Text::kEndStruct;
        result += Text::kResultRecord;
        result += state + Text::kNewline + functions;
        result += Text::kInvokeSignature + bind + initializes + Text::kInvokeBody + module_.main_ +
                  Text::kCatchDiscard + publish + Text::kRunShader;
        return result;
    }

private:

    /**
     * @brief Finds the native scalar type for an ordinary GLSL scalar or vector element.
     * @param type Shader type.
     * @param site Diagnostic location.
     * @return C++ type name.
     */
    static std::string Scalar(const IrType& type, const IrNode& site) {
        if (type.coopmat_nv_ || type.coopmat_khr_ || type.coopvec_nv_ || type.vector1_ ||
            type.tensor_rank_arm_ != 0 || type.type_parameters_ != nullptr) {
            Reject(site, Message::kCxxValueShape);
        }
        switch (type.basic_type_) {
        case B::EbtVoid:   return Text::kVoid;
        case B::EbtFloat:  return Text::kFloat;
        case B::EbtDouble: return Text::kDouble;
        case B::EbtInt:    return Text::kInt32;
        case B::EbtUint:   return Text::kUint32;
        case B::EbtBool:   return Text::kBool;
        default:           Reject(site, Message::kCxxType);
        }
    }

    /**
     * @brief Formats one native fixed-size array type.
     * @param type Existing element type.
     * @param count Number of elements.
     * @return std::array specialization.
     */
    static std::string Array(std::string type, std::size_t count) {
        return Text::kArrayType + type + Text::kSeparator + std::to_string(count) + Text::kGreater;
    }

    /**
     * @brief Reads one compile-time array bound.
     * @param array Complete IR array shape.
     * @param rank Array dimension.
     * @param site Diagnostic location.
     * @return Sized dimension representable in a C++ type.
     */
    static unsigned Extent(const IrArraySizes& array, std::size_t rank, const IrNode& site) {
        const auto& size = array.sizes_[rank];
        if (size.size_ == 0 ||
            (size.node_ != nullptr && size.node_->type_.qualifier_.spec_constant_)) {
            Reject(site, Message::kCxxArrayExtent);
        }
        return size.size_;
    }

    /**
     * @brief Maps arrays, vectors, matrices and ordered structures to native value types.
     * @param type Complete shader type.
     * @param site Diagnostic location.
     * @param rank Array prefix already represented by the surrounding expression.
     * @return Native type name.
     */
    static std::string Name(const IrType& type, const IrNode& site, std::size_t rank = 0) {
        if (type.array_sizes_ != nullptr && rank < type.array_sizes_->sizes_.size()) {
            return Array(Name(type, site, rank + 1), Extent(*type.array_sizes_, rank, site));
        }
        if (type.structure_ != nullptr) {
            std::string fields;
            for (const auto& entry : *type.structure_) {
                if (entry.type_ == nullptr) {
                    Reject(site, Message::kMemberType);
                }
                if (!fields.empty()) {
                    fields += Text::kSeparator;
                }
                fields += Name(*entry.type_, site);
            }
            return Text::kTupleType + fields + Text::kGreater;
        }
        auto name = Scalar(type, site);
        if (type.matrix_cols_ != 0) {
            return Array(Array(std::move(name), type.matrix_rows_), type.matrix_cols_);
        }
        if (type.vector_size_ > 1) {
            return Array(std::move(name), type.vector_size_);
        }
        return name;
    }

    /**
     * @brief Emits a native scalar literal and retains exact 32-bit integer type.
     * @param value Folded scalar.
     * @param type GLSL component type.
     * @param site Source constant.
     * @return Portable C++ expression for the value.
     */
    static std::string Literal(const IrConstant& value, const IrType& type, const IrNode& site) {
        const auto& data = value.GetValue();
        if (const auto* x = std::get_if<bool>(&data); x != nullptr) {
            return *x ? Text::kTrue : Text::kFalse;
        }
        if (const auto* x = std::get_if<int>(&data); x != nullptr) {
            return Text::kInt32Cast + std::to_string(*x) + Text::kLongLongSuffix;
        }
        if (const auto* x = std::get_if<unsigned>(&data); x != nullptr) {
            return Text::kUint32Literal + std::to_string(*x) + Text::kUint32Suffix;
        }
        if (const auto* x = std::get_if<double>(&data); x != nullptr) {
            const auto native = Scalar(type, site);
            if (std::isnan(*x)) {
                return Text::kNumericLimits + native + Text::kQuietNaN;
            }
            if (std::isinf(*x)) {
                return std::string(*x < 0 ? Text::kSubtract : Text::kEmpty) + Text::kNumericLimits +
                       native + Text::kInfinity;
            }
            std::ostringstream text;
            text.imbue(std::locale::classic());
            text << std::scientific << std::setprecision(std::numeric_limits<double>::max_digits10)
                 << *x;
            return Text::kStaticCast + native + Text::kBeginTemplateCall + text.str() +
                   Text::kRightParen;
        }
        Reject(site, Message::kCxxConstant);
    }

    /**
     * @brief Reconstructs nested value shapes from a folded constant.
     * @param type Shader type of the current value.
     * @param source Flattened source payload.
     * @param offset In/out flattened component cursor.
     * @param rank Array prefix consumed so far.
     * @return Typed aggregate or scalar expression.
     */
    static std::string Constant(
        const IrType&          type,
        const IrConstantUnion& source,
        std::size_t&           offset,
        std::size_t            rank = 0) {
        const auto sequence = [](std::string name, std::size_t count, auto element) {
            std::string result = name + Text::kLeftBrace;
            for (std::size_t i = 0; i < count; ++i) {
                if (i != 0) {
                    result += Text::kSeparator;
                }
                result += element(i);
            }
            return result + Text::kRightBrace;
        };
        const auto scalar = [&] {
            if (offset >= source.const_array_.Size()) {
                Reject(source, Message::kTruncatedConstant);
            }
            return Literal(source.const_array_[offset++], type, source);
        };

        if (type.array_sizes_ != nullptr && rank < type.array_sizes_->sizes_.size()) {
            return sequence(
                Name(type, source, rank),
                Extent(*type.array_sizes_, rank, source),
                [&](std::size_t) { return Constant(type, source, offset, rank + 1); });
        }
        if (type.structure_ != nullptr) {
            return sequence(Name(type, source, rank), type.structure_->size(), [&](std::size_t i) {
                return Constant(*(*type.structure_)[i].type_, source, offset);
            });
        }
        if (type.matrix_cols_ != 0) {
            return sequence(Name(type, source, rank), type.matrix_cols_, [&](std::size_t) {
                return sequence(
                    Array(Scalar(type, source), type.matrix_rows_),
                    type.matrix_rows_,
                    [&](std::size_t) { return scalar(); });
            });
        }
        if (type.vector_size_ > 1) {
            return sequence(
                Name(type, source, rank), type.vector_size_, [&](std::size_t) { return scalar(); });
        }
        return scalar();
    }

    /**
     * @brief Emits native scalar arithmetic and specializes statically known component operations.
     * @param op Lowered operation.
     * @param type Result value type.
     * @param site Diagnostic location.
     * @param left Left operand expression.
     * @param right Right operand expression.
     * @return Typed C++ expression.
     */
    static std::string Binary(
        O                  op,
        const IrType&      type,
        const IrNode&      site,
        const std::string& left,
        const std::string& right) {
        if (op == O::EOpMatrixTimesMatrix || op == O::EOpMatrixTimesVector ||
            op == O::EOpVectorTimesMatrix) {
            const auto name = op == O::EOpMatrixTimesMatrix   ? Text::kMatrixProduct
                              : op == O::EOpMatrixTimesVector ? Text::kMatrixVector
                                                              : Text::kVectorMatrix;
            return name + left + Text::kSeparator + right + Text::kRightParen;
        }
        const auto token = Operator(op);
        if (token.empty()) {
            Reject(site, Message::kCxxBinaryOperation + std::to_string(static_cast<int>(op)));
        }
        const auto scalar = [&](const std::string& a, const std::string& b) {
            const bool signed_int = type.basic_type_ == B::EbtInt;
            if (signed_int && (token == Text::kAdd || token == Text::kSubtract ||
                               token == Text::kMultiply || token == Text::kShiftLeft)) {
                return Text::kWrappedInt32 + a + Text::kCloseParenSpace + std::string(token) +
                       Text::kUnsignedOperand + b + Text::kDoubleCloseParen;
            }
            if (signed_int && token == Text::kShiftRight) {
                return Text::kArithmeticShift + a + Text::kUnsignedArgument + b +
                       Text::kDoubleCloseParen;
            }
            return Text::kLeftParen + a + Text::kBlank + std::string(token) + Text::kBlank + b +
                   Text::kRightParen;
        };
        if (op == O::EOpComma) {
            return Text::kDiscardLeft + left + Text::kEndCastArgument + right + Text::kRightParen;
        }
        if (Composite(type)) {
            return Text::kZipBinary + scalar(Text::kLeftOperand, Text::kRightOperand) +
                   Text::kEndLambdaArgument + left + Text::kSeparator + right + Text::kRightParen;
        }
        return scalar(left, right);
    }

    /**
     * @brief Emits a single-evaluation write, including C++ swizzle destinations.
     * @param target GLSL lvalue.
     * @param op Assignment or arithmetic operator.
     * @param value Right-hand value expression.
     * @param postfix Whether to yield the previous value.
     * @return C++ assignment expression.
     */
    std::string Write(const IrNode& target, O op, const std::string& value, bool postfix = false) {
        const auto expression = op == O::EOpAssign
                                    ? value
                                    : Binary(op, Type(target), target, Text::kPreviousValue, value);
        const auto update     = Text::kUpdateLambda + expression + Text::kEndLambda;
        if (const auto* binary = target.As<IrBinary>();
            binary != nullptr && binary->op_ == O::EOpVectorSwizzle) {
            return Text::kWriteSwizzle + Lanes(Child(target, R::RIGHT)) + Text::kBeginTemplateCall +
                   Expression(Child(target, R::LEFT)) + Text::kSeparator + update +
                   Text::kRightParen;
        }
        if (op == O::EOpAssign) {
            return Text::kLeftParen + Expression(target) + Text::kAssign + value +
                   Text::kRightParen;
        }
        return Text::kUpdate + Expression(target) + Text::kSeparator + update +
               (postfix ? Text::kPostfix : Text::kRightParen);
    }

    /**
     * @brief Emits C++ template arguments for the folded swizzle components.
     * @param list Swizzle selector aggregate.
     * @return Comma-separated lane ordinals.
     */
    static std::string Lanes(const IrNode& list) {
        return Arguments(
            list.GetChild(), [](const IrNode& lane) { return std::to_string(Index(lane)); });
    }

    /**
     * @brief Emits a user function call, value constructor or native math builtin.
     * @param node Lowered executable aggregate.
     * @return Direct C++ expression.
     */
    std::string Call(const IrAggregate& node) {
        auto* first = node.GetChild();
        if (node.syntax_ == S::CALL || node.syntax_ == S::CONSTRUCTOR) {
            first = first == nullptr ? nullptr : first->GetSibling();
        }
        if (node.syntax_ == S::CALL && node.op_ == O::EOpFunctionCall) {
            const auto name   = module_.Resolve(node);
            auto*      formal = Parameters(*node.resolved_function_);
            const auto args   = Arguments(first, [&](const IrNode& arg) {
                if (formal == nullptr) {
                    Reject(arg, Message::kExtraArguments);
                }
                const bool output = IsOutputParameter(Type(*Target(formal)));
                formal            = formal->GetSibling();
                if (output) {
                    const auto* member = arg.As<IrBinary>();
                    if (arg.As<IrSymbol>() == nullptr &&
                        (member == nullptr ||
                         (member->op_ != O::EOpIndexDirect && member->op_ != O::EOpIndexIndirect &&
                          member->op_ != O::EOpIndexDirectStruct))) {
                        Reject(arg, Message::kCxxOutArgument);
                    }
                }
                return Expression(arg);
            });
            if (formal != nullptr) {
                Reject(node, Message::kMissingArguments);
            }
            return name + Text::kLeftParen + args + Text::kRightParen;
        }
        const auto args = Arguments(first, [&](const IrNode& arg) { return Expression(arg); });

        if (node.syntax_ == S::CONSTRUCTOR || node.syntax_ == S::IMPLICIT_CONSTRUCTOR ||
            node.syntax_ == S::INITIALIZER_LIST) {
            const auto& type = node.type_;
            if (type.structure_ != nullptr || type.array_sizes_ != nullptr) {
                return Name(type, node) + Text::kLeftBrace + args + Text::kRightBrace;
            }
            if (args.empty()) {
                Reject(node, Message::kConstructorArguments);
            }
            const auto scalar = Scalar(type, node);
            if (type.matrix_cols_ != 0) {
                return Text::kMakeMatrix + scalar + Text::kSeparator +
                       std::to_string(type.matrix_cols_) + Text::kSeparator +
                       std::to_string(type.matrix_rows_) + Text::kBeginTemplateCall + args +
                       Text::kRightParen;
            }
            if (type.vector_size_ > 1) {
                return Text::kMakeVector + scalar + Text::kSeparator +
                       std::to_string(type.vector_size_) + Text::kBeginTemplateCall + args +
                       Text::kRightParen;
            }
            return Text::kMakeScalar + scalar + Text::kBeginTemplateCall + args + Text::kRightParen;
        }

        return Builtin(node, first, args);
    }

    /**
     * @brief Maps core builtin overloads to standard math or statically selected helpers.
     * @param node Resolved builtin.
     * @param first First argument entry.
     * @param args Directly emitted argument list.
     * @return Native scalar or componentwise call.
     */
    static std::string
    Builtin(const IrAggregate& node, const IrNode* first, const std::string& args) {
        const auto& name = node.name_;
        std::string op;
        if (name == Text::kDot) {
            return Text::kDotProduct + args + Text::kRightParen;
        }
        if (name == Text::kNormalize) {
            return Text::kNormalizeVector + args + Text::kRightParen;
        }
        if (name == Text::kLength && first != nullptr) {
            return std::string(
                       Composite(Type(*Target(first))) ? Text::kVectorLength : Text::kStdAbs) +
                   args + Text::kRightParen;
        }
        if (name == Text::kClamp || name == Text::kMix || name == Text::kSmoothstep ||
            name == Text::kStep || name == Text::kFract || name == Text::kMod) {
            op = Text::kDetailPrefix + name;
        } else if (
            name == Text::kSin || name == Text::kCos || name == Text::kTan || name == Text::kAsin ||
            name == Text::kAcos || name == Text::kExp || name == Text::kLog ||
            name == Text::kSqrt || name == Text::kFloor || name == Text::kCeil ||
            name == Text::kAbs || name == Text::kMin || name == Text::kMax || name == Text::kPow) {
            op = Text::kStdPrefix + name;
        } else {
            Reject(node, Message::kCxxBuiltin + name + Text::kQuote);
        }

        if (Composite(node.type_)) {
            return Text::kMapLanes + std::to_string(node.type_.vector_size_) +
                   Text::kBeginLaneLambda + op + Text::kEndLaneLambda + args + Text::kRightParen;
        }
        return Text::kStaticCast + Scalar(node.type_, node) + Text::kBeginTemplateCall + op +
               Text::kLeftParen + args + Text::kDoubleCloseParen;
    }

    /**
     * @brief Emits native expression trees using typed arithmetic and member access.
     * @param node Executable typed node.
     * @return C++ expression.
     */
    std::string Expression(const IrNode& node) {
        if (const auto* symbol = node.As<IrSymbol>(); symbol != nullptr) {
            return module_.Reference(*symbol);
        }
        if (const auto* constant = node.As<IrConstantUnion>(); constant != nullptr) {
            std::size_t offset = 0;
            auto        value  = Constant(constant->type_, *constant, offset);
            if (offset != constant->const_array_.Size()) {
                Reject(node, Message::kConstantExcess);
            }
            return value;
        }
        if (const auto* binary = node.As<IrBinary>(); binary != nullptr) {
            const auto& left  = Child(node, R::LEFT);
            const auto& right = Child(node, R::RIGHT);
            if (Assignment(binary->op_)) {
                return Write(left, Compound(binary->op_), Expression(right));
            }
            if (binary->op_ == O::EOpIndexDirect || binary->op_ == O::EOpIndexIndirect) {
                return Text::kLeftParen + Expression(left) + Text::kBeginSubscript +
                       Expression(right) + Text::kRightBracket;
            }
            if (binary->op_ == O::EOpIndexDirectStruct) {
                return Text::kTupleGet + std::to_string(Index(right)) + Text::kBeginTemplateCall +
                       Expression(left) + Text::kRightParen;
            }
            if (binary->op_ == O::EOpVectorSwizzle) {
                return Text::kSwizzle + Lanes(right) + Text::kBeginTemplateCall + Expression(left) +
                       Text::kRightParen;
            }
            return Binary(binary->op_, binary->type_, node, Expression(left), Expression(right));
        }
        if (const auto* unary = node.As<IrUnary>(); unary != nullptr) {
            const auto& child = Child(node, R::OPERAND);
            if (unary->op_ == O::EOpArrayLength) {
                return Text::kArrayLengthCast + Expression(child) + Text::kEndArrayLength;
            }
            if (unary->op_ == O::EOpCopyObject) {
                return Expression(child);
            }
            if (unary->op_ >= O::EOpPostIncrement && unary->op_ <= O::EOpPreDecrement) {
                const bool add =
                    unary->op_ == O::EOpPostIncrement || unary->op_ == O::EOpPreIncrement;
                const bool post =
                    unary->op_ == O::EOpPostIncrement || unary->op_ == O::EOpPostDecrement;
                return Write(child, add ? O::EOpAdd : O::EOpSub, Text::kOne, post);
            }
            const auto  value  = Expression(child);
            const auto  scalar = Scalar(unary->type_, node);
            const char* op =
                unary->op_ == O::EOpNegative     ? Text::kSubtract
                : unary->op_ == O::EOpBitwiseNot ? Text::kComplementOperator
                : unary->op_ == O::EOpLogicalNot || unary->op_ == O::EOpVectorLogicalNot
                    ? Text::kNotOperator
                : unary->op_ == O::EOpConvNumeric ? Text::kEmpty
                                                  : nullptr;
            if (op == nullptr) {
                Reject(
                    node,
                    Message::kCxxUnaryOperation + std::to_string(static_cast<int>(unary->op_)));
            }
            const auto act = [&](const std::string& operand) {
                if (unary->op_ == O::EOpNegative && unary->type_.basic_type_ == B::EbtInt) {
                    return Text::kWrappedNegate + operand + Text::kDoubleCloseParen;
                }
                return Text::kStaticCast + scalar + Text::kBeginTemplateCall + op +
                       Text::kLeftParen + operand + Text::kDoubleCloseParen;
            };
            if (Composite(unary->type_)) {
                return Text::kZipUnary + act(Text::kLeftOperand) + Text::kEndLambdaArgument +
                       value + Text::kZeroArgument;
            }
            return act(value);
        }
        if (const auto* aggregate = node.As<IrAggregate>(); aggregate != nullptr) {
            if (aggregate->syntax_ == S::DECLARATOR) {
                const auto* init = Initializer(*aggregate);
                if (init == nullptr) {
                    Reject(node, Message::kMissingInitializer);
                }
                return Text::kLeftParen + VariableName(DeclaredSymbol(*aggregate)) + Text::kAssign +
                       Expression(*init) + Text::kRightParen;
            }
            return Call(*aggregate);
        }
        if (node.As<IrSelection>() != nullptr) {
            return Text::kLeftParen + Expression(Child(node, R::CONDITION)) + Text::kQuestion +
                   Expression(Child(node, R::TRUE_BLOCK)) + Text::kSemantic +
                   Expression(Child(node, R::FALSE_BLOCK)) + Text::kRightParen;
        }
        Reject(node, Message::kCxxExpression);
    }

    /**
     * @brief Emits a local declaration and its optional typed initialization.
     * @param node Syntax declarator.
     * @return Native C++ declaration.
     */
    std::string Local(const IrAggregate& node) {
        const auto& symbol = DeclaredSymbol(node);
        const auto* init   = Initializer(node);
        return Name(symbol.type_, symbol) + Text::kBlank + VariableName(symbol) +
               (init == nullptr ? Text::kEmptyInitializer : Text::kAssign + Expression(*init)) +
               Text::kEndStatement;
    }

    /**
     * @brief Emits one native shader loop, including its terminal expression.
     * @param loop Lowered loop.
     * @param indent Current indentation.
     * @return Loop source.
     */
    std::string Loop(const IrLoop& loop, const std::string& indent) {
        const auto* condition = loop.GetChildTarget(R::CONDITION);
        const auto* terminal  = loop.GetChildTarget(R::TERMINAL);
        std::string result;
        if (const auto* declaration = condition == nullptr ? nullptr : condition->As<IrAggregate>();
            declaration != nullptr && declaration->syntax_ == S::DECLARATOR) {
            const auto& symbol = DeclaredSymbol(*declaration);
            result = indent + Name(symbol.type_, symbol) + Text::kBlank + VariableName(symbol) +
                     Text::kValueInitialize;
        }
        const auto test = condition == nullptr ? Text::kTrue : Expression(*condition);
        const auto body = Body(loop.GetChildTarget(R::BODY), indent);
        if (!loop.first_) {
            return result + indent + Text::kDoBody + body + Text::kWhile + test + Text::kEndCall;
        }
        return result + indent + Text::kFor + test + Text::kNextClause +
               (terminal == nullptr ? Text::kEmpty : Expression(*terminal)) +
               Text::kCloseParenSpace + body + Text::kNewline;
    }

    /**
     * @brief Emits a GLSL body with braces even when the source omitted them.
     * @param node Body or null for an empty arm.
     * @param indent Indentation of its enclosing statement.
     * @return Braced C++ body.
     */
    std::string Body(const IrNode* node, const std::string& indent) {
        std::string result = Text::kBeginScope;
        if (const auto* aggregate = node == nullptr ? nullptr : node->As<IrAggregate>();
            aggregate != nullptr && aggregate->syntax_ == S::COMPOUND_STATEMENT) {
            for (auto* child = aggregate->GetChild(); child != nullptr;
                 child       = child->GetSibling()) {
                if (const auto* target = Target(child); target != nullptr) {
                    result += Statement(*target, indent + Text::kIndent);
                }
            }
        } else if (node != nullptr) {
            result += Statement(*node, indent + Text::kIndent);
        }
        return result + indent + Text::kRightBrace;
    }

    /**
     * @brief Emits structured control flow and local declarations in source order.
     * @param node Executable statement.
     * @param indent Indentation before the statement.
     * @return C++ statement source.
     */
    std::string Statement(const IrNode& node, const std::string& indent) {
        if (const auto* agg = node.As<IrAggregate>(); agg != nullptr) {
            switch (agg->syntax_) {
            case S::COMPOUND_STATEMENT:   return indent + Body(&node, indent) + Text::kNewline;
            case S::FOR_STATEMENT:
            case S::ATTRIBUTE_LIST:
            case S::VARIABLE_DECLARATION: {
                std::string result;
                for (auto* entry = agg->GetChild(); entry != nullptr; entry = entry->GetSibling()) {
                    if (const auto* child = Target(entry); child != nullptr) {
                        result += Statement(*child, indent);
                    }
                }
                return result;
            }
            case S::DECLARATOR:           return indent + Local(*agg);
            case S::EXPRESSION_STATEMENT: {
                const auto* expr = Target(agg->GetChild());
                return expr == nullptr ? Text::kEmpty
                                       : indent + Expression(*expr) + Text::kEndStatement;
            }
            case S::TYPE_SPECIFIER:
            case S::PRECISION_DECLARATION:
            case S::QUALIFIER_DECLARATION:
            case S::FUNCTION_DECLARATION:
            case S::ATTRIBUTE:
            case S::EMPTY_STATEMENT:       return Text::kEmpty;
            default:                       break;
            }
        } else if (node.As<IrSelection>() != nullptr && Type(node).basic_type_ == B::EbtVoid) {
            auto result = indent + Text::kIfBool + Expression(Child(node, R::CONDITION)) +
                          Text::kEndBoolTest + Body(node.GetChildTarget(R::TRUE_BLOCK), indent);
            if (const auto* other = node.GetChildTarget(R::FALSE_BLOCK); other != nullptr) {
                result += Text::kElseBody + Body(other, indent);
            }
            return result + Text::kNewline;
        } else if (const auto* loop = node.As<IrLoop>(); loop != nullptr) {
            return Loop(*loop, indent);
        } else if (node.As<IrSwitch>() != nullptr) {
            return indent + Text::kSwitch + Expression(Child(node, R::CONDITION)) +
                   Text::kCloseParenSpace + Body(&Child(node, R::BODY), indent) + Text::kNewline;
        } else if (const auto* branch = node.As<IrBranch>(); branch != nullptr) {
            const auto* value = node.GetChildTarget(R::EXPRESSION);
            switch (branch->flow_op_) {
            case O::EOpReturn:
                return indent + (value == nullptr ? Text::kReturnVoid
                                                  : Text::kReturnValue + Expression(*value) +
                                                        Text::kEndStatement);
            case O::EOpBreak:    return indent + Text::kBreakStatement;
            case O::EOpContinue: return indent + Text::kContinueStatement;
            case O::EOpKill:     return indent + Text::kThrowDiscard;
            case O::EOpCase:
                return indent + Text::kCase + Expression(Child(node, R::EXPRESSION)) +
                       Text::kCaseLabel;
            case O::EOpDefault: return indent + Text::kDefaultLabel;
            default:            Reject(node, Message::kCxxControlFlow);
            }
        }
        return indent + Expression(node) + Text::kEndStatement;
    }

    /**
     * @brief Emits a statically typed function with value parameters.
     * @param declaration Function definition view.
     * @param name Generated overload identifier.
     * @return Native C++ member function.
     */
    std::string Function(Declaration declaration, const std::string& name) {
        const auto& node = *declaration.GetNode();
        const auto* body = declaration.GetBody();
        if (body == nullptr) {
            Reject(node, Message::kFunctionBody);
        }
        std::string copies;
        std::string writeback;
        const auto  args        = Arguments(Parameters(node), [&](const IrNode& param) {
            const auto& symbol   = ParameterSymbol(param);
            const auto  type     = Name(symbol.type_, symbol);
            const auto  variable = VariableName(symbol);
            if (IsOutputParameter(symbol.type_)) {
                const auto ref = Text::kReferenceName + variable;
                copies +=
                    Text::kDoubleIndent + type + Text::kBlank + variable +
                    (symbol.type_.qualifier_.storage_ == Q::EvqInOut ? Text::kAssign + ref
                                                                             : Text::kEmptyInitializer) +
                    Text::kEndStatement;
                writeback +=
                    Text::kDoubleIndent + ref + Text::kAssign + variable + Text::kEndStatement;
                return type + Text::kReferenceType + ref;
            }
            return Text::kMaybeUnused + type + Text::kBlank + variable;
        });
        const auto  result_type = Name(node.type_, node);
        std::string code;
        if (writeback.empty()) {
            code = Body(body, Text::kIndent);
        } else {
            const auto invocation = Text::kBodyLambda + result_type + Text::kBlank +
                                    Body(body, Text::kDoubleIndent) + Text::kEndStatement;
            const bool returns = node.type_.basic_type_ != B::EbtVoid;
            code               = Text::kBeginScope + copies + invocation +
                   (returns ? Text::kSaveResult : Text::kInvokeVoid) + writeback +
                   (returns ? Text::kReturnResult : Text::kEmpty) + Text::kEndMethod;
        }
        return Text::kIndent + result_type + Text::kBlank + name + Text::kLeftParen + args +
               Text::kCloseParenSpace + code + Text::kBlankLine;
    }

    Module module_;
};

}

/**
 * @brief Generates native C++ from a compiled program.
 * @param program Borrowed GLSL program.
 * @param source Destination source.
 * @param diagnostic Optional error carrying source coordinates.
 * @return True on successful generation.
 */
bool CxxCodegen::Generate(const Program& program, std::string& source, Diagnostic* diagnostic)
    const {
    return Translate([&] { return CxxEmitter(program).Run(); }, program, source, diagnostic);
}

}
