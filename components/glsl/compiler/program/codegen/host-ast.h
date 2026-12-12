/**
 * @file host-ast.h
 * @brief Shares AST queries and symbol indexing between C++ and JavaScript generation.
 */

#ifndef GLSL_CODEGEN_HOST_AST_H
#define GLSL_CODEGEN_HOST_AST_H

#include "codegen.h"
#include "host-failure.h"
#include "literals.h"
#include "../program.h"
#include "../../ast/ir-nodes.h"
#include "../../ast/ir-value-type.h"

#include <charconv>
#include <cmath>
#include <cstdio>
#include <limits>
#include <string_view>
#include <unordered_map>

namespace GLSL {
namespace HostDetail {

namespace Text    = XOS::Glsl::Detail::Text;
namespace Message = XOS::Glsl::Detail::Message;

using B = IrBasicType;
using K = Declaration::Kind;
using O = IrOperatorKind;
using Q = IrStorageQualifier;
using R = IrChildRole;
using S = IrSyntaxKind;

/**
 * @brief Stops the current translation and preserves the offending node.
 * @param node AST location associated with the bad construct.
 * @param message Explanation for the caller.
 */
[[noreturn]] inline void Reject(const IrNode& node, std::string message) {
    throw Failure{&node, std::move(message)};
}

/**
 * @brief Publishes generated text only after the backend completes.
 * @param emit Backend composition of the target translation unit.
 * @param program Source program supplying the fallback diagnostic filename.
 * @param source Output string.
 * @param diagnostic Optional record for the first failed rule.
 * @return True if emission succeeded.
 */
template <typename Emitter>
bool Translate(
    Emitter              emit,
    const Program&       program,
    std::string&         source,
    Codegen::Diagnostic* diagnostic) {
    try {
        if (const auto error = program.CheckSemantics()) {
            if (diagnostic != nullptr) {
                *diagnostic = {
                    error->message_,
                    error->file_,
                    error->source_index_,
                    error->line_,
                    error->column_,
                    error->span_};
            }
            return false;
        }
        auto generated = emit();
        source.swap(generated);
        if (diagnostic != nullptr) {
            *diagnostic = {};
        }
        return true;
    } catch (const Failure& error) {
        if (diagnostic != nullptr) {
            const auto location =
                error.node_ == nullptr ? IrSourceLocation{} : error.node_->location_;
            *diagnostic = {
                error.message_,
                location.name_ == nullptr ? std::string(program.GetSourceName()) : *location.name_,
                location.string_,
                location.line_,
                location.column_,
                error.node_ == nullptr ? IrSourceSpan{} : error.node_->span_,
            };
        }
        return false;
    }
}

/**
 * @brief Resolves a physical child entry without losing shared semantic nodes.
 * @param entry Physical child in a sibling list.
 * @return Its semantic target, or null.
 */
inline const IrNode* Target(const IrNode* entry) noexcept {
    return entry == nullptr ? nullptr : entry->GetTarget();
}

/**
 * @brief Reads a role required by the current IR operation.
 * @param node Semantic parent.
 * @param role Role required for code generation.
 * @return Semantic child.
 */
inline const IrNode& Child(const IrNode& node, R role) {
    if (const auto* child = node.GetChildTarget(role); child != nullptr) {
        return *child;
    }
    Reject(node, Message::kAstOperand);
}

/**
 * @brief Returns the type of an executable expression.
 * @param node Typed semantic node.
 * @return Exact GLSL type, including any array and matrix dimensions.
 */
inline const IrType& Type(const IrNode& node) {
    if (!node.IsTyped()) {
        Reject(node, Message::kAstType);
    }
    return static_cast<const IrTyped&>(node).type_;
}

/**
 * @brief Reads a declarator without treating its type or dimensions as an initializer.
 * @param node Syntax declarator.
 * @return Executable initializer or null.
 */
inline const IrNode* Initializer(const IrAggregate& node) {
    auto* entry = node.GetChild();
    for (entry = entry == nullptr ? nullptr : entry->GetSibling(); entry != nullptr;
         entry = entry->GetSibling()) {
        if (const auto* value = Target(entry); value != nullptr) {
            const auto* metadata = value->As<IrAggregate>();
            if (metadata == nullptr || (metadata->syntax_ != S::ARRAY_DIMENSION &&
                                        metadata->syntax_ != S::TYPE_SPECIFIER)) {
                return value;
            }
        }
    }
    return nullptr;
}

/**
 * @brief Finds the symbol in a local or global declarator.
 * @param node Declarator aggregate.
 * @return Declared symbol carrying its resolver-assigned identity.
 */
inline const IrSymbol& DeclaredSymbol(const IrAggregate& node) {
    if (const auto* first = Target(node.GetChild()); first != nullptr) {
        if (const auto* symbol = first->As<IrSymbol>(); symbol != nullptr) {
            return *symbol;
        }
    }
    Reject(node, Message::kDeclaratorSymbol);
}

/**
 * @brief Finds a formal parameter list for a definition or prototype.
 * @param node Function aggregate from the AST.
 * @return First non-void parameter entry, or null.
 */
inline const IrNode* Parameters(const IrAggregate& node) {
    for (auto* child = node.GetChild(); child != nullptr; child = child->GetSibling()) {
        const auto* value = Target(child);
        const auto* list  = value == nullptr ? nullptr : value->As<IrAggregate>();
        if (list != nullptr && list->syntax_ == S::PARAMETER_LIST) {
            const auto* first = Target(list->GetChild());
            return first != nullptr && Type(*first).basic_type_ != B::EbtVoid ? list->GetChild()
                                                                              : nullptr;
        }
    }
    return nullptr;
}

/**
 * @brief Reads the name and final type of one formal parameter.
 * @param param Parsed parameter aggregate.
 * @return Named or anonymous parameter with an allocated local ID.
 */
inline const IrSymbol& ParameterSymbol(const IrNode& param) {
    for (auto* entry = param.GetChild(); entry != nullptr; entry = entry->GetSibling()) {
        const auto* target = Target(entry);
        if (target == nullptr) {
            continue;
        }
        if (const auto* symbol = target->As<IrSymbol>(); symbol != nullptr) {
            return *symbol;
        }
        if (const auto* decl = target->As<IrAggregate>();
            decl != nullptr && decl->syntax_ == S::DECLARATOR) {
            return DeclaredSymbol(*decl);
        }
    }
    Reject(param, Message::kParameterSymbol);
}

/**
 * @brief Preserves the declared GLSL parameter-passing direction.
 * @param type Resolved formal parameter type.
 * @return True for out or inout storage.
 */
inline bool IsOutputParameter(const IrType& type) noexcept {
    return type.qualifier_.storage_ == Q::EvqOut || type.qualifier_.storage_ == Q::EvqInOut;
}

/**
 * @brief Recognizes shapes that require value copying or component arithmetic.
 * @param type GLSL value type.
 * @return True for fixed arrays, vectors, matrices or structures.
 */
inline bool Composite(const IrType& type) noexcept {
    return type.array_sizes_ != nullptr || type.vector_size_ > 1 || type.matrix_cols_ != 0 ||
           type.structure_ != nullptr;
}

/**
 * @brief Groups a global by its role at the shader invocation boundary.
 */
enum class Storage {
    PRIVATE,
    INPUT,
    OUTPUT,
};

/**
 * @brief Determines whether the host supplies or receives a global.
 * @param symbol Global declaration or an implicit built-in symbol.
 * @return Input, output or private storage classification.
 */
inline Storage StorageOf(const IrSymbol& symbol) {
    switch (symbol.type_.qualifier_.storage_) {
    case Q::EvqVaryingIn:
    case Q::EvqUniform:
    case Q::EvqVertexId:
    case Q::EvqInstanceId:
    case Q::EvqFace:
    case Q::EvqFragCoord:
    case Q::EvqPointCoord:  return Storage::INPUT;
    case Q::EvqVaryingOut:
    case Q::EvqPosition:
    case Q::EvqPointSize:
    case Q::EvqClipVertex:
    case Q::EvqFragColor:
    case Q::EvqFragDepth:
    case Q::EvqFragStencil: return Storage::OUTPUT;
    case Q::EvqShared:
    case Q::EvqBuffer:      Reject(symbol, Message::kPipelineStorage);
    default:
        return symbol.type_.qualifier_.built_in_ == IrBuiltInVariable::EbvNone ? Storage::PRIVATE
                                                                               : Storage::INPUT;
    }
}

/**
 * @brief Produces a reserved generated identifier using the resolver's signed ID.
 * @param symbol Bound variable.
 * @return Identifier independent of source keywords and scope shadowing.
 */
inline std::string VariableName(const IrSymbol& symbol) {
    if (symbol.id_ == 0) {
        Reject(symbol, Message::kUnboundVariableName + symbol.name_ + Text::kQuote);
    }
    if (symbol.id_ < 0) {
        return Text::kNegativeVariable + std::to_string(-(symbol.id_ + 1));
    }
    return Text::kVariableName + std::to_string(symbol.id_);
}

/**
 * @brief Tests whether a numeric operator writes its left operand.
 * @param op Lowered IR operation.
 * @return True for ordinary and compound assignments.
 */
inline bool Assignment(O op) noexcept {
    return op >= O::EOpAssign && op <= O::EOpRightShiftAssign;
}

/**
 * @brief Maps a compound assignment to the corresponding typed arithmetic operation.
 * @param op Lowered assignment operation.
 * @return Underlying operation, or the original operation for plain assignment.
 */
inline O Compound(O op) noexcept {
    switch (op) {
    case O::EOpAddAssign:               return O::EOpAdd;
    case O::EOpSubAssign:               return O::EOpSub;
    case O::EOpMulAssign:               return O::EOpMul;
    case O::EOpDivAssign:               return O::EOpDiv;
    case O::EOpModAssign:               return O::EOpMod;
    case O::EOpLeftShiftAssign:         return O::EOpLeftShift;
    case O::EOpRightShiftAssign:        return O::EOpRightShift;
    case O::EOpAndAssign:               return O::EOpAnd;
    case O::EOpInclusiveOrAssign:       return O::EOpInclusiveOr;
    case O::EOpExclusiveOrAssign:       return O::EOpExclusiveOr;
    case O::EOpMatrixTimesMatrixAssign: return O::EOpMatrixTimesMatrix;
    case O::EOpVectorTimesMatrixAssign: return O::EOpVectorTimesMatrix;
    case O::EOpMatrixTimesScalarAssign:
    case O::EOpVectorTimesScalarAssign: return O::EOpVectorTimesScalar;
    default:                            return op;
    }
}

/**
 * @brief Selects the C-family spelling of an executable binary operator.
 * @param op Lowered IR operation.
 * @param js Whether strict equality is required by ECMAScript.
 * @return Target operator token, or empty for a dedicated lowering.
 */
inline std::string_view Operator(O op, bool js = false) noexcept {
    switch (op) {
    case O::EOpAdd:               return Text::kAdd;
    case O::EOpSub:               return Text::kSubtract;
    case O::EOpMul:
    case O::EOpVectorTimesScalar:
    case O::EOpMatrixTimesScalar: return Text::kMultiply;
    case O::EOpDiv:               return Text::kDivide;
    case O::EOpMod:               return Text::kRemainder;
    case O::EOpAnd:               return Text::kBitAnd;
    case O::EOpInclusiveOr:       return Text::kBitOr;
    case O::EOpExclusiveOr:       return Text::kBitXor;
    case O::EOpLeftShift:         return Text::kShiftLeft;
    case O::EOpRightShift:        return Text::kShiftRight;
    case O::EOpLogicalAnd:        return Text::kLogicalAnd;
    case O::EOpLogicalOr:         return Text::kLogicalOr;
    case O::EOpLogicalXor:
    case O::EOpNotEqual:
    case O::EOpVectorNotEqual:    return js ? Text::kStrictNotEqual : Text::kNotEqual;
    case O::EOpEqual:
    case O::EOpVectorEqual:       return js ? Text::kStrictEqual : Text::kEqual;
    case O::EOpLessThan:          return Text::kLess;
    case O::EOpLessThanEqual:     return Text::kLessEqual;
    case O::EOpGreaterThan:       return Text::kGreater;
    case O::EOpGreaterThanEqual:  return Text::kGreaterEqual;
    case O::EOpComma:             return Text::kComma;
    default:                      return {};
    }
}

/**
 * @brief Reads a folded structure-field or swizzle component index.
 * @param node Constant selector.
 * @return Zero-based ordinal.
 */
inline unsigned Index(const IrNode& node) {
    if (const auto* constant = node.As<IrConstantUnion>();
        constant != nullptr && constant->const_array_.Size() == 1) {
        const auto& value = constant->const_array_[0].GetValue();
        if (const auto* i = std::get_if<int>(&value); i != nullptr && *i >= 0) {
            return static_cast<unsigned>(*i);
        }
        if (const auto* i = std::get_if<unsigned>(&value); i != nullptr) {
            return *i;
        }
    }
    Reject(node, Message::kMemberIndex);
}

/**
 * @brief Joins an ordered sibling sequence with comma separators.
 * @param first First physical entry to inspect.
 * @param emit Callable translating an individual semantic child.
 * @return Comma-separated source fragments.
 */
template <typename Emit>
std::string Arguments(const IrNode* first, Emit emit) {
    std::string result;
    for (auto* entry = first; entry != nullptr; entry = entry->GetSibling()) {
        if (const auto* child = Target(entry); child != nullptr) {
            if (!result.empty()) {
                result += Text::kSeparator;
            }
            result += emit(*child);
        }
    }
    return result;
}

/**
 * @brief Stores one global declaration and its interface name.
 */
struct Global {
    /**
     * @brief Borrowed global binding.
     */
    const IrSymbol* symbol_;

    /**
     * @brief Initializer expression, if declared.
     */
    const IrNode* initializer_;

    /**
     * @brief Name exposed through the shader interface.
     */
    std::string_view name_;

    /**
     * @brief Direction of the invocation's binding.
     */
    Storage storage_;
};

/**
 * @brief Indexes definitions and global symbols without copying the AST.
 */
class Module final {
public:

    /**
     * @brief Validates the root and collects declared globals and functions.
     * @param program Parsed program exposing its AST and declarations.
     */
    explicit Module(const Program& program) {
        const auto* root = program.GetRoot();
        if (root == nullptr) {
            throw Failure{nullptr, Message::kCompiledProgram};
        }
        const auto* unit = root->As<IrAggregate>();
        if (unit == nullptr || unit->syntax_ != S::TRANSLATION_UNIT) {
            Reject(*root, Message::kTranslationUnit);
        }

        for (const auto declaration : program) {
            if (declaration.GetKind() == K::FUNCTION) {
                if (declaration.GetName() == Text::kMain) {
                    if (!main_.empty() || Parameters(*declaration.GetNode()) != nullptr ||
                        declaration.GetType()->basic_type_ != B::EbtVoid) {
                        Reject(*declaration.GetNode(), Message::kEntrySignature);
                    }
                    main_ = FunctionName(functions_.size());
                }
                functions_by_name_.emplace(declaration.GetName(), functions_.size());
                functions_.push_back(declaration);
            }
            if (const auto* symbol = declaration.GetSymbol(); symbol != nullptr) {
                const auto* initializer = declaration.GetKind() == K::VARIABLE
                                              ? Initializer(*declaration.GetNode())
                                              : nullptr;
                AddGlobal(
                    *symbol,
                    initializer,
                    declaration.GetName().empty() ? std::string_view(symbol->name_)
                                                  : declaration.GetName());
            }
        }
        if (main_.empty()) {
            Reject(*root, Message::kMainDefinition);
        }
    }

    /**
     * @brief Finds the exact definition selected by parser overload resolution.
     * @param call Resolved user function call.
     * @return Generated identifier for this overload.
     */
    std::string Resolve(const IrAggregate& call) const {
        const auto* resolved = call.resolved_function_;
        if (resolved != nullptr) {
            const auto range = functions_by_name_.equal_range(resolved->name_);
            for (auto it = range.first; it != range.second; ++it) {
                const auto* candidate = functions_[it->second].GetNode();
                if (candidate == resolved || SameParameters(*candidate, *resolved)) {
                    return FunctionName(it->second);
                }
            }
        }
        Reject(call, Message::kUnresolvedDefinition + call.name_ + Text::kQuote);
    }

    /**
     * @brief Registers the implicit shader interface when an executable symbol uses it.
     * @param symbol AST use whose storage and name are known.
     * @return Generated name of the symbol.
     */
    std::string Reference(const IrSymbol& symbol) {
        if (symbol.type_.qualifier_.built_in_ != IrBuiltInVariable::EbvNone &&
            globals_by_id_.count(symbol.id_) == 0) {
            AddGlobal(symbol, nullptr, symbol.name_);
        }
        return VariableName(symbol);
    }

    /**
     * @brief Generates an unambiguous name for a source-ordered function definition.
     * @param index Ordinal in functions_.
     * @return Identifier used in calls and definitions.
     */
    static std::string FunctionName(std::size_t index) {
        return Text::kFunctionName + std::to_string(index);
    }

    /**
     * @brief Global declarations in source order followed by implicit built-ins.
     */
    std::vector<Global> globals_;

    /**
     * @brief Function definitions in source order.
     */
    std::vector<Declaration> functions_;

    /**
     * @brief Generated entry-point name.
     */
    std::string main_;

private:

    /**
     * @brief Indexes a global by the binding ID preserved in every use.
     * @param symbol GLSL symbol.
     * @param initializer Optional initialization expression.
     * @param name Public interface name.
     */
    void AddGlobal(const IrSymbol& symbol, const IrNode* initializer, std::string_view name) {
        const auto storage = StorageOf(symbol);
        if (globals_by_id_.try_emplace(symbol.id_, globals_.size()).second) {
            globals_.push_back({&symbol, initializer, name, storage});
        }
    }

    /**
     * @brief Compares prototype parameters using the frontend's nominal value identity.
     * @param a Candidate definition.
     * @param b Resolved declaration.
     * @return True for the same overload.
     */
    static bool SameParameters(const IrAggregate& a, const IrAggregate& b) {
        auto* x = Parameters(a);
        auto* y = Parameters(b);
        while (x != nullptr && y != nullptr &&
               IrSameValueType(Type(*Target(x)), Type(*Target(y)))) {
            x = x->GetSibling();
            y = y->GetSibling();
        }
        return x == nullptr && y == nullptr;
    }

    /**
     * @brief Stable resolver IDs used to avoid redeclaring an interface variable.
     */
    std::unordered_map<long long, std::size_t> globals_by_id_;

    /**
     * @brief Source names mapped to all their overloaded definitions.
     */
    std::unordered_multimap<std::string_view, std::size_t> functions_by_name_;
};

}
}

#endif
