/**
 * @file javascript.cc
 * @brief Emits native ES5 expressions and statements from lowered shader IR.
 */

#include "javascript.h"
#include "../host-ast.h"
#include "../literals.h"

#include <iomanip>
#include <locale>
#include <sstream>

namespace GLSL {
namespace {

using namespace HostDetail;

/**
 * @brief Quotes an interface or built-in name as an ES5 string literal.
 * @param name GLSL identifier.
 * @return ASCII-safe JavaScript source string.
 */
std::string Quote(std::string_view name) {
    std::string result = Text::kDoubleQuoteText;
    for (const unsigned char c : name) {
        if (c == Text::kDoubleQuote || c == Text::kBackslash) {
            result += Text::kBackslash;
        }
        if (c < 32 || c >= 127) {
            constexpr std::string_view hex = Text::kHexDigits;
            result += Text::kHexEscape;
            result += hex[c >> 4];
            result += hex[c & 15];
        } else {
            result += static_cast<char>(c);
        }
    }
    return result + Text::kDoubleQuote;
}

/**
 * @brief Emits one shader as an ES5 function expression.
 */
class JavaScriptEmitter final {
public:

    /**
     * @brief Indexes the program to preserve resolved overloads.
     * @param program Compiled GLSL program.
     */
    explicit JavaScriptEmitter(const Program& program) : module_(program) {
    }

    /**
     * @brief Emits the invocation function with a fresh global scope for each call.
     * @return Standalone ES5 source.
     */
    std::string Run() {
        std::string functions;
        for (std::size_t i = 0; i < module_.functions_.size(); ++i) {
            functions += Function(module_.functions_[i], Module::FunctionName(i));
        }

        const auto  explicit_count = module_.globals_.size();
        std::string initializers;
        for (std::size_t i = 0; i < explicit_count; ++i) {
            const auto global = module_.globals_[i];
            if (global.initializer_ != nullptr && global.storage_ != Storage::INPUT) {
                initializers += Text::kIndent + VariableName(*global.symbol_) + Text::kAssign +
                                Copy(*global.initializer_) + Text::kEndStatement;
            }
        }

        std::string result = Text::kJsHeader;
        result += kJavaScriptRuntime;
        for (const auto& global : module_.globals_) {
            const auto& symbol = *global.symbol_;
            const auto  zero   = Zero(symbol.type_, symbol);
            result += Text::kJsGlobal + VariableName(symbol) + Text::kAssign;
            if (global.storage_ == Storage::INPUT) {
                result += Text::kJsInput + Quote(global.name_) + Text::kSeparator + zero +
                          Text::kRightParen;
            } else {
                result += zero;
            }
            result += Text::kEndStatement;
        }
        result += initializers + functions;
        result += Text::kJsInvoke + module_.main_ + Text::kJsCatchDiscard;
        for (const auto& global : module_.globals_) {
            if (global.storage_ == Storage::OUTPUT) {
                result += Text::kJsOutput + Quote(global.name_) + Text::kJsIndexAssign +
                          VariableName(*global.symbol_) + Text::kEndStatement;
            }
        }
        result += Text::kJsReturnOutputs;
        return result;
    }

private:

    /**
     * @brief Maps an ordinary GLSL scalar to one ES5 conversion helper.
     * @param type Shader expression type.
     * @param site Diagnostic location.
     * @return Conversion tag understood by the generated scalar helper.
     */
    static std::string Kind(const IrType& type, const IrNode& site) {
        if (type.coopmat_nv_ || type.coopmat_khr_ || type.coopvec_nv_ || type.vector1_ ||
            type.tensor_rank_arm_ != 0 || type.type_parameters_ != nullptr) {
            Reject(site, Message::kJsValueShape);
        }
        switch (type.basic_type_) {
        case B::EbtFloat:  return Text::kJsFloat;
        case B::EbtDouble: return Text::kJsDouble;
        case B::EbtInt:    return Text::kJsInt;
        case B::EbtUint:   return Text::kJsUint;
        case B::EbtBool:   return Text::kJsBool;
        default:           Reject(site, Message::kJsScalar);
        }
    }

    /**
     * @brief Selects an ordinary array dimension or its inferred extent.
     * @param type Complete type.
     * @param rank Dimension to read.
     * @param site Diagnostic location.
     * @return Fixed length of this dimension.
     */
    static unsigned Extent(const IrType& type, std::size_t rank, const IrNode& site) {
        const auto& size = type.array_sizes_->sizes_[rank];
        if (size.size_ == 0 ||
            (size.node_ != nullptr && size.node_->type_.qualifier_.spec_constant_)) {
            Reject(site, Message::kJsArrayExtent);
        }
        return size.size_;
    }

    /**
     * @brief Emits the default representation needed for declared storage.
     * @param type Value type.
     * @param site Diagnostic source.
     * @param rank Array dimension already expanded.
     * @return Expression constructing independent zero-initialized storage.
     */
    static std::string Zero(const IrType& type, const IrNode& site, std::size_t rank = 0) {
        if (type.array_sizes_ != nullptr && rank < type.array_sizes_->sizes_.size()) {
            return Text::kJsZeroArray + std::to_string(Extent(type, rank, site)) +
                   Text::kSeparator + Zero(type, site, rank + 1) + Text::kRightParen;
        }
        if (type.structure_ != nullptr) {
            std::string result = Text::kLeftBracket;
            for (const auto& field : *type.structure_) {
                if (field.type_ == nullptr) {
                    Reject(site, Message::kMemberType);
                }
                if (result.size() > 1) {
                    result += Text::kSeparator;
                }
                result += Zero(*field.type_, site);
            }
            return result + Text::kRightBracket;
        }
        if (type.basic_type_ == B::EbtSampler) {
            return Text::kJsNull;
        }
        Kind(type, site);
        if (type.matrix_cols_ != 0) {
            return Text::kJsZeroArray + std::to_string(type.matrix_cols_) + Text::kJsNestedArray +
                   std::to_string(type.matrix_rows_) + Text::kJsZeroFill;
        }
        const auto component = type.basic_type_ == B::EbtBool ? Text::kFalse : Text::kZero;
        if (type.vector_size_ > 1) {
            return Text::kJsZeroArray + std::to_string(type.vector_size_) + Text::kSeparator +
                   component + Text::kRightParen;
        }
        return component;
    }

    /**
     * @brief Emits a scalar literal with enough digits to recover the stored value.
     * @param value Folded scalar component.
     * @param site Constant AST node.
     * @return ES5 scalar expression.
     */
    static std::string Literal(const IrConstant& value, const IrNode& site) {
        const auto& data = value.GetValue();
        if (const auto* x = std::get_if<bool>(&data); x != nullptr) {
            return *x ? Text::kTrue : Text::kFalse;
        }
        if (const auto* x = std::get_if<int>(&data); x != nullptr) {
            return std::to_string(*x);
        }
        if (const auto* x = std::get_if<unsigned>(&data); x != nullptr) {
            return std::to_string(*x);
        }
        if (const auto* x = std::get_if<double>(&data); x != nullptr) {
            if (!std::isfinite(*x)) {
                return std::isnan(*x) ? Text::kJsNaN
                                      : (*x < 0 ? Text::kJsNegativeInfinity : Text::kJsInfinity);
            }
            std::ostringstream text;
            text.imbue(std::locale::classic());
            text << std::setprecision(std::numeric_limits<double>::max_digits10) << *x;
            return text.str();
        }
        Reject(site, Message::kJsConstant);
    }

    /**
     * @brief Rebuilds array, structure and matrix grouping from flattened AST constants.
     * @param type Current composite or scalar shape.
     * @param source Flattened constant node.
     * @param offset Shared component cursor.
     * @param rank Array dimension already visited.
     * @return ES5 value expression.
     */
    static std::string Constant(
        const IrType&          type,
        const IrConstantUnion& source,
        std::size_t&           offset,
        std::size_t            rank = 0) {
        const auto sequence = [](std::size_t count, auto element) {
            std::string result = Text::kLeftBracket;
            for (std::size_t i = 0; i < count; ++i) {
                if (i != 0) {
                    result += Text::kSeparator;
                }
                result += element(i);
            }
            return result + Text::kRightBracket;
        };
        const auto scalar = [&] {
            if (offset >= source.const_array_.Size()) {
                Reject(source, Message::kTruncatedConstant);
            }
            if (type.basic_type_ == B::EbtFloat) {
                return Text::kJsFloatCast + Literal(source.const_array_[offset++], source) +
                       Text::kRightParen;
            }
            Kind(type, source);
            return Literal(source.const_array_[offset++], source);
        };
        if (type.array_sizes_ != nullptr && rank < type.array_sizes_->sizes_.size()) {
            return sequence(Extent(type, rank, source), [&](std::size_t) {
                return Constant(type, source, offset, rank + 1);
            });
        }
        if (type.structure_ != nullptr) {
            return sequence(type.structure_->size(), [&](std::size_t i) {
                const auto* member = (*type.structure_)[i].type_;
                if (member == nullptr) {
                    Reject(source, Message::kConstantMemberType);
                }
                return Constant(*member, source, offset);
            });
        }
        if (type.matrix_cols_ != 0) {
            return sequence(type.matrix_cols_, [&](std::size_t) {
                return sequence(type.matrix_rows_, [&](std::size_t) { return scalar(); });
            });
        }
        if (type.vector_size_ > 1) {
            return sequence(type.vector_size_, [&](std::size_t) { return scalar(); });
        }
        return scalar();
    }

    /**
     * @brief Preserves value semantics where a composite crosses an assignment boundary.
     * @param node Executable expression.
     * @return Value with independent JS array storage when necessary.
     */
    std::string Copy(const IrNode& node) {
        auto value = Expression(node);
        if (Composite(Type(node))) {
            return Text::kJsCopy + value + Text::kRightParen;
        }
        return value;
    }

    /**
     * @brief Emits exact scalar operations and lifts them over known composite shapes.
     * @param op Lowered operation.
     * @param type Scalar or component result type.
     * @param site Diagnostic location.
     * @param a Left expression.
     * @param b Right expression.
     * @return ES5 source for the operation.
     */
    static std::string Binary(
        O                  op,
        const IrType&      type,
        const IrNode&      site,
        const std::string& a,
        const std::string& b) {
        if (op == O::EOpMatrixTimesMatrix || op == O::EOpMatrixTimesVector ||
            op == O::EOpVectorTimesMatrix) {
            const auto name = op == O::EOpMatrixTimesMatrix   ? Text::kJsMatrixProduct
                              : op == O::EOpMatrixTimesVector ? Text::kJsMatrixVector
                                                              : Text::kJsVectorMatrix;
            return Text::kJsCast + Kind(type, site) + Text::kSeparator + name + Text::kLeftParen +
                   a + Text::kSeparator + b + Text::kDoubleCloseParen;
        }
        const auto token = Operator(op, true);
        if (token.empty()) {
            Reject(site, Message::kJsBinaryOperation + std::to_string(static_cast<int>(op)));
        }
        const auto emit = [&](std::string_view x, std::string_view y) {
            const bool  integer = type.basic_type_ == B::EbtInt || type.basic_type_ == B::EbtUint;
            std::string result;
            if (integer && token == Text::kMultiply) {
                result = Text::kJsMultiply + std::string(x) + Text::kSeparator + std::string(y) +
                         Text::kRightParen;
            } else {
                result = Text::kLeftParen + std::string(x) + Text::kBlank +
                         std::string(
                             token == Text::kShiftRight && type.basic_type_ == B::EbtUint
                                 ? Text::kJsUnsignedShift
                                 : token) +
                         Text::kBlank + std::string(y) + Text::kRightParen;
            }
            if (integer || type.basic_type_ == B::EbtFloat) {
                return Text::kJsScalar + Kind(type, site) + Text::kSeparator + result +
                       Text::kRightParen;
            }
            return result;
        };
        if (op == O::EOpComma) {
            return Text::kLeftParen + a + Text::kSeparator + b + Text::kRightParen;
        }
        if (Composite(type)) {
            return Text::kJsMapBinary + emit(Text::kLeftOperand, Text::kRightOperand) +
                   Text::kEndLambdaArgument + a + Text::kSeparator + b + Text::kRightParen;
        }
        return emit(a, b);
    }

    /**
     * @brief Writes an lvalue while evaluating its receiver and index only once.
     * @param left Target AST expression.
     * @param op Assignment or increment operation.
     * @param right Right-hand expression source, or the increment magnitude.
     * @param postfix Whether the value before the write is returned.
     * @return An expression with the same write and result as the GLSL operation.
     */
    std::string Write(const IrNode& left, O op, std::string right, bool postfix = false) {
        const auto replacement = [&](const std::string& previous) {
            return op == O::EOpAssign ? right : Binary(op, Type(left), left, previous, right);
        };
        const auto update = [&](const std::string& slot) {
            const std::string assign =
                slot + Text::kAssign + replacement(postfix ? Text::kJsPrevious : slot);
            return postfix ? Text::kJsSavePrevious + slot + Text::kNextClause + assign +
                                 Text::kJsReturnPrevious
                           : Text::kJsReturnExpression + assign + Text::kEndCondition;
        };
        if (const auto* symbol = left.As<IrSymbol>(); symbol != nullptr) {
            const auto slot = module_.Reference(*symbol);
            if (!postfix) {
                return Text::kLeftParen + slot + Text::kAssign + replacement(slot) +
                       Text::kRightParen;
            }
            return Text::kJsClosure + update(slot) + Text::kJsInvokeClosure;
        }
        if (const auto* access = left.As<IrBinary>(); access != nullptr) {
            const auto base = Expression(Child(left, R::LEFT));
            if (access->op_ == O::EOpVectorSwizzle) {
                const auto lanes = Lanes(Child(left, R::RIGHT));
                return Text::kJsWriteSwizzle + lanes + Text::kSeparator +
                       replacement(Text::kJsReadSwizzle + lanes + Text::kRightParen) +
                       Text::kJsApplySwizzle + base + Text::kRightParen;
            }
            if (access->op_ == O::EOpIndexDirect || access->op_ == O::EOpIndexIndirect ||
                access->op_ == O::EOpIndexDirectStruct) {
                return Text::kJsIndexUpdate + update(Text::kJsIndexedValue) + Text::kJsApply +
                       base + Text::kSeparator + Expression(Child(left, R::RIGHT)) +
                       Text::kRightParen;
            }
        }
        Reject(left, Message::kJsDestination);
    }

    /**
     * @brief Emits the folded ordinal list for a vector swizzle.
     * @param list Selector aggregate.
     * @return Array of component ordinals.
     */
    static std::string Lanes(const IrNode& list) {
        return Text::kLeftBracket +
               Arguments(
                   list.GetChild(),
                   [](const IrNode& lane) { return std::to_string(Index(lane)); }) +
               Text::kRightBracket;
    }

    /**
     * @brief Captures a writable argument once for GLSL copy-out.
     * @param node Actual argument associated with an out or inout formal.
     * @return ES5 pair of getter and setter closures over the same lvalue.
     */
    std::string Reference(const IrNode& node) {
        if (const auto* symbol = node.As<IrSymbol>(); symbol != nullptr) {
            const auto slot = module_.Reference(*symbol);
            return Text::kJsGetter + slot + Text::kJsSetter + slot + Text::kJsEndSetter;
        }
        if (const auto* access = node.As<IrBinary>(); access != nullptr) {
            const auto base = Expression(Child(node, R::LEFT));
            if (access->op_ == O::EOpIndexDirect || access->op_ == O::EOpIndexIndirect ||
                access->op_ == O::EOpIndexDirectStruct) {
                return Text::kJsElementReference + base + Text::kSeparator +
                       Expression(Child(node, R::RIGHT)) + Text::kRightParen;
            }
            if (access->op_ == O::EOpVectorSwizzle) {
                return Text::kJsSwizzleReference + base + Text::kSeparator +
                       Lanes(Child(node, R::RIGHT)) + Text::kRightParen;
            }
        }
        Reject(node, Message::kJsOutArgument);
    }

    /**
     * @brief Emits constructors and calls using their lowered type and function binding.
     * @param node Aggregate expression.
     * @return Direct constructor, function or builtin source.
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
                return output ? Reference(arg) : Copy(arg);
            });
            if (formal != nullptr) {
                Reject(node, Message::kMissingArguments);
            }
            return name + Text::kLeftParen + args + Text::kRightParen;
        }
        const auto arguments = Arguments(first, [&](const IrNode& arg) { return Expression(arg); });
        if (node.syntax_ == S::CONSTRUCTOR || node.syntax_ == S::IMPLICIT_CONSTRUCTOR ||
            node.syntax_ == S::INITIALIZER_LIST) {
            const auto& t = node.type_;
            if (t.array_sizes_ != nullptr || t.structure_ != nullptr) {
                return Text::kJsCopyArray + arguments + Text::kJsEndArrayCall;
            }
            return Text::kJsConstruct + Kind(t, node) + Text::kSeparator +
                   std::to_string(t.matrix_cols_) + Text::kSeparator +
                   std::to_string(t.matrix_cols_ != 0 ? t.matrix_rows_ : t.vector_size_) +
                   Text::kJsArrayArgument + arguments + Text::kJsEndArrayCall;
        }
        return Builtin(node, first, arguments);
    }

    /**
     * @brief Emits direct math calls and host hooks for external shader sampling.
     * @param node Resolved builtin call.
     * @param first First argument entry.
     * @param arguments Emitted argument list.
     * @return ES5 call or lifted component expression.
     */
    static std::string
    Builtin(const IrAggregate& node, const IrNode* first, const std::string& arguments) {
        const auto& type = node.type_;
        const auto& name = node.name_;
        std::string scalar;
        if (name == Text::kDot) {
            return Text::kJsScalar + Kind(type, node) + Text::kJsDotArgument + arguments +
                   Text::kDoubleCloseParen;
        }
        if (name == Text::kLength && first != nullptr) {
            const bool vector = Composite(Type(*Target(first)));
            return std::string(vector ? Text::kJsLength : Text::kJsAbs) + arguments +
                   Text::kRightParen;
        }
        if (name == Text::kNormalize) {
            return Text::kJsNormalize + Kind(type, node) + Text::kSeparator + arguments +
                   Text::kRightParen;
        }
        if (name == Text::kClamp || name == Text::kMix || name == Text::kSmoothstep ||
            name == Text::kStep || name == Text::kFract || name == Text::kMod) {
            scalar = Text::kJsPrefix + name;
        } else if (
            name == Text::kSin || name == Text::kCos || name == Text::kTan || name == Text::kAsin ||
            name == Text::kAcos || name == Text::kExp || name == Text::kLog ||
            name == Text::kSqrt || name == Text::kFloor || name == Text::kCeil ||
            name == Text::kAbs || name == Text::kMin || name == Text::kMax || name == Text::kPow) {
            scalar = Text::kJsMath + name;
        } else if (node.op_ >= O::EOpTextureGuardBegin && node.op_ <= O::EOpTextureGuardEnd) {
            return Text::kJsCast + Kind(type, node) + Text::kJsHostArgument + Quote(name) +
                   Text::kJsArrayArgument + arguments + Text::kJsEndHost;
        } else {
            Reject(node, Message::kJsBuiltin + name + Text::kQuote);
        }

        if (Composite(type)) {
            return Text::kJsMapLanes + Kind(type, node) + Text::kSeparator +
                   std::to_string(type.vector_size_) + Text::kSeparator + scalar +
                   Text::kJsArrayArgument + arguments + Text::kJsEndArrayCall;
        }
        return Text::kJsScalar + Kind(type, node) + Text::kSeparator + scalar + Text::kLeftParen +
               arguments + Text::kDoubleCloseParen;
    }

    /**
     * @brief Emits executable expression nodes without consulting original shader text.
     * @param node Lowered typed expression.
     * @return Native ES5 expression.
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
                return Write(
                    left,
                    Compound(binary->op_),
                    binary->op_ == O::EOpAssign ? Copy(right) : Expression(right));
            }
            if (binary->op_ == O::EOpIndexDirect || binary->op_ == O::EOpIndexIndirect ||
                binary->op_ == O::EOpIndexDirectStruct) {
                return Text::kLeftParen + Expression(left) + Text::kBeginSubscript +
                       Expression(right) + Text::kRightBracket;
            }
            if (binary->op_ == O::EOpVectorSwizzle) {
                return Text::kJsSwizzle + Expression(left) + Text::kSeparator + Lanes(right) +
                       Text::kRightParen;
            }
            if ((binary->op_ == O::EOpEqual || binary->op_ == O::EOpNotEqual) &&
                Composite(Type(left))) {
                return std::string(
                           binary->op_ == O::EOpNotEqual ? Text::kJsNotEqual : Text::kJsEqual) +
                       Expression(left) + Text::kSeparator + Expression(right) + Text::kRightParen;
            }
            return Binary(binary->op_, binary->type_, node, Expression(left), Expression(right));
        }
        if (const auto* unary = node.As<IrUnary>(); unary != nullptr) {
            const auto& child = Child(node, R::OPERAND);
            if (unary->op_ == O::EOpArrayLength) {
                return Text::kLeftParen + Expression(child) + Text::kJsLengthProperty;
            }
            if (unary->op_ == O::EOpCopyObject) {
                return Copy(child);
            }
            if (unary->op_ >= O::EOpPostIncrement && unary->op_ <= O::EOpPreDecrement) {
                const bool add =
                    unary->op_ == O::EOpPostIncrement || unary->op_ == O::EOpPreIncrement;
                const bool post =
                    unary->op_ == O::EOpPostIncrement || unary->op_ == O::EOpPostDecrement;
                return Write(child, add ? O::EOpAdd : O::EOpSub, Text::kOne, post);
            }
            const auto value = Expression(child);
            if (unary->op_ == O::EOpConvNumeric) {
                return Text::kJsCast + Kind(unary->type_, node) + Text::kSeparator + value +
                       Text::kRightParen;
            }
            const char* op =
                unary->op_ == O::EOpNegative     ? Text::kSubtract
                : unary->op_ == O::EOpBitwiseNot ? Text::kComplementOperator
                : unary->op_ == O::EOpLogicalNot || unary->op_ == O::EOpVectorLogicalNot
                    ? Text::kNotOperator
                    : nullptr;
            if (op == nullptr) {
                Reject(
                    node,
                    Message::kJsUnaryOperation + std::to_string(static_cast<int>(unary->op_)));
            }
            if (Composite(unary->type_)) {
                return Text::kJsMapUnary + Kind(unary->type_, node) + Text::kSeparator + op +
                       Text::kJsEndUnary + value + Text::kZeroArgument;
            }
            return Text::kJsScalar + Kind(unary->type_, node) + Text::kSeparator + op +
                   Text::kLeftParen + value + Text::kDoubleCloseParen;
        }
        if (const auto* aggregate = node.As<IrAggregate>(); aggregate != nullptr) {
            if (aggregate->syntax_ == S::DECLARATOR) {
                const auto* value = Initializer(*aggregate);
                if (value == nullptr) {
                    Reject(node, Message::kMissingInitializer);
                }
                return Text::kLeftParen + VariableName(DeclaredSymbol(*aggregate)) + Text::kAssign +
                       Copy(*value) + Text::kRightParen;
            }
            return Call(*aggregate);
        }
        if (node.As<IrSelection>() != nullptr) {
            return Text::kLeftParen + Expression(Child(node, R::CONDITION)) + Text::kQuestion +
                   Expression(Child(node, R::TRUE_BLOCK)) + Text::kSemantic +
                   Expression(Child(node, R::FALSE_BLOCK)) + Text::kRightParen;
        }
        Reject(node, Message::kJsExpression);
    }

    /**
     * @brief Emits a local declaration using the resolver's unique variable name.
     * @param node Syntax declarator.
     * @return ES5 variable declaration.
     */
    std::string Local(const IrAggregate& node) {
        const auto& symbol = DeclaredSymbol(node);
        const auto* init   = Initializer(node);
        return Text::kJsVar + VariableName(symbol) + Text::kAssign +
               (init == nullptr ? Zero(symbol.type_, symbol) : Copy(*init)) + Text::kEndStatement;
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
            result = indent + Text::kJsVar + VariableName(DeclaredSymbol(*declaration)) +
                     Text::kEndStatement;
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
     * @return Braced ES5 body.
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
     * @return ES5 statement source.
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
            auto result = indent + Text::kIf + Expression(Child(node, R::CONDITION)) +
                          Text::kCloseParenSpace + Body(node.GetChildTarget(R::TRUE_BLOCK), indent);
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
                return indent + (value == nullptr
                                     ? Text::kReturnVoid
                                     : Text::kReturnValue + Copy(*value) + Text::kEndStatement);
            case O::EOpBreak:    return indent + Text::kBreakStatement;
            case O::EOpContinue: return indent + Text::kContinueStatement;
            case O::EOpKill:     return indent + Text::kJsDiscard;
            case O::EOpCase:
                return indent + Text::kCase + Expression(Child(node, R::EXPRESSION)) +
                       Text::kCaseLabel;
            case O::EOpDefault: return indent + Text::kDefaultLabel;
            default:            Reject(node, Message::kJsControlFlow);
            }
        }
        return indent + Expression(node) + Text::kEndStatement;
    }

    /**
     * @brief Emits a source-ordered definition with independent in-parameter values.
     * @param declaration Function view.
     * @param name Generated overload name.
     * @return ES5 function declaration.
     */
    std::string Function(Declaration declaration, const std::string& name) {
        const auto* body = declaration.GetBody();
        if (body == nullptr) {
            Reject(*declaration.GetNode(), Message::kFunctionBody);
        }
        std::string copies;
        std::string writeback;
        const auto  arguments =
            Arguments(Parameters(*declaration.GetNode()), [&](const IrNode& param) {
                const auto& symbol   = ParameterSymbol(param);
                const auto  variable = VariableName(symbol);
                if (IsOutputParameter(symbol.type_)) {
                    const auto ref     = Text::kJsReference + variable;
                    const auto initial = symbol.type_.qualifier_.storage_ == Q::EvqInOut
                                             ? Text::kJsCopy + ref + Text::kJsReadReference
                                             : Zero(symbol.type_, symbol);
                    copies +=
                        Text::kJsLocal + variable + Text::kAssign + initial + Text::kEndStatement;
                    writeback += Text::kDoubleIndent + ref + Text::kJsWriteReference + variable +
                                 Text::kEndCall;
                    return ref;
                }
                return variable;
            });
        auto code = writeback.empty() ? Body(body, Text::kIndent)
                                      : Text::kBeginScope + copies + Text::kJsFunctionBody +
                                            Body(body, Text::kDoubleIndent) + Text::kJsSaveResult +
                                            writeback + Text::kJsReturnResult;
        return Text::kJsFunction + name + Text::kLeftParen + arguments + Text::kCloseParenSpace +
               code + Text::kNewline;
    }

    Module module_;
};

}

/**
 * @brief Generates an executable ES5 shader function from the compiled program.
 * @param program Borrowed GLSL program.
 * @param source Destination source.
 * @param diagnostic Optional error with source location.
 * @return True for successful emission.
 */
bool JavaScriptCodegen::Generate(
    const Program& program,
    std::string&   source,
    Diagnostic*    diagnostic) const {
    return Translate([&] { return JavaScriptEmitter(program).Run(); }, program, source, diagnostic);
}

}
