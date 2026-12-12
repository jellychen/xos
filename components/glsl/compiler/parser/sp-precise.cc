/**
 * @file sp-precise.cc
 * @brief Traces precise values backward through shader writes and structure members.
 */

#include "sp-precise.h"
#include "sp-constant-value.h"
#include "../ast/ir-nodes.h"
#include <algorithm>
#include <array>
#include <memory>
#include <memory_resource>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace GLSL {

namespace {

using O       = IrOperatorKind;
using R       = IrChildRole;
using S       = IrSyntaxKind;
using Members = std::u32string_view;
using Access  = std::pair<long long, Members>;

/**
 * @brief Recognizes operations whose result refers into an existing object.
 * @param op Operator at the current step of a possible access path.
 * @return Whether the base determines the identity of the resulting object.
 */
constexpr bool IsAccess(O op) noexcept {
    switch (op) {
    case O::EOpIndexDirect:
    case O::EOpIndexDirectStruct:
    case O::EOpIndexIndirect:
    case O::EOpVectorSwizzle:
    case O::EOpMatrixSwizzle:     return true;
    default:                      return false;
    }
}

/**
 * @brief Recognizes arithmetic that can participate in precise evaluation.
 * @param op Executable operator.
 * @return Whether the operator can receive an arithmetic no-contraction qualifier.
 */
constexpr bool IsArithmetic(O op) noexcept {
    switch (op) {
    case O::EOpAdd:
    case O::EOpSub:
    case O::EOpMul:
    case O::EOpDiv:
    case O::EOpMod:
    case O::EOpNegative:
    case O::EOpVectorTimesScalar:
    case O::EOpVectorTimesMatrix:
    case O::EOpMatrixTimesVector:
    case O::EOpMatrixTimesScalar:
    case O::EOpMatrixTimesMatrix:
    case O::EOpAddAssign:
    case O::EOpSubAssign:
    case O::EOpMulAssign:
    case O::EOpDivAssign:
    case O::EOpModAssign:
    case O::EOpVectorTimesScalarAssign:
    case O::EOpVectorTimesMatrixAssign:
    case O::EOpMatrixTimesScalarAssign:
    case O::EOpMatrixTimesMatrixAssign:
    case O::EOpPostIncrement:
    case O::EOpPostDecrement:
    case O::EOpPreIncrement:
    case O::EOpPreDecrement:            return true;
    default:                            return false;
    }
}

/**
 * @brief Resolves an entry known to hold a typed value, tolerating absent syntax children.
 * @param entry Direct syntax node or shared occurrence.
 * @return Semantic typed node or null.
 */
IrTyped* Value(IrNode* entry) noexcept {
    auto* value = entry != nullptr ? entry->GetTarget() : nullptr;
    return value != nullptr && value->IsTyped() ? static_cast<IrTyped*>(value) : nullptr;
}

/**
 * @brief Finds the common operator payload on an executable IR node.
 * @param node Active semantic node.
 * @return Unary, binary or aggregate operator, or null for other node families.
 */
IrOperator* Operation(IrNode& node) noexcept {
    switch (node.GetKind()) {
    case IrNodeKind::UNARY:
    case IrNodeKind::BINARY:
    case IrNodeKind::AGGREGATE: return static_cast<IrOperator*>(&node);
    default:                    return nullptr;
    }
}

/**
 * @brief Skips retained array dimensions and finds the executable initializer of a declarator.
 * @param declaration Declarator with the symbol as its first child.
 * @return Initializer value or null for an uninitialized declaration.
 */
IrTyped* Initializer(IrAggregate& declaration) noexcept {
    auto* child = declaration.GetChild();
    for (child = child == nullptr ? nullptr : child->GetSibling(); child != nullptr;
         child = child->GetSibling()) {
        auto*       entry  = child->GetTarget();
        const auto* syntax = entry == nullptr ? nullptr : entry->As<IrAggregate>();
        if (syntax == nullptr || syntax->syntax_ != S::ARRAY_DIMENSION) {
            return Value(entry);
        }
    }
    return nullptr;
}

/**
 * @brief Finds the destination of an executable write, including an initialized declarator.
 * @param node Active syntax node.
 * @return Written expression or null when the node does not write an object.
 */
IrTyped* Destination(IrOperator& node) noexcept {
    if (auto* declaration = node.As<IrAggregate>();
        declaration != nullptr && declaration->syntax_ == S::DECLARATOR) {
        auto* value  = Value(declaration->GetChild());
        auto* target = value != nullptr ? value->As<IrSymbol>() : nullptr;
        if (target == nullptr || !target->const_array_.IsUnallocated() ||
            target->const_subtree_ != nullptr) {
            return nullptr;
        }
        return Initializer(*declaration) != nullptr ? target : nullptr;
    }

    if (node.op_ >= O::EOpAssign && node.op_ <= O::EOpRightShiftAssign) {
        return Value(node.GetChildTarget(R::LEFT));
    }

    switch (node.op_) {
    case O::EOpPostIncrement:
    case O::EOpPostDecrement:
    case O::EOpPreIncrement:
    case O::EOpPreDecrement:  return Value(node.GetChildTarget(R::OPERAND));
    default:                  return nullptr;
    }
}

/**
 * @brief Reads the expression to trace when a destination requires precise evaluation.
 * @param node Known executable write.
 * @param destination Value changed by the write.
 * @return Right operand, initializer or increment operand.
 */
IrTyped* Input(IrOperator& node, IrTyped& destination) noexcept {
    if (auto* declaration = node.As<IrAggregate>(); declaration != nullptr) {
        return Initializer(*declaration);
    }
    if (node.As<IrBinary>() != nullptr) {
        return Value(node.GetChildTarget(R::RIGHT));
    }
    return &destination;
}

/**
 * @brief Finds the access-chain observation left by a computed dereference base.
 * @param value Value visited inside the left operand of a dereference.
 * @return The expression contributing an access path, null when the path is cleared, or an
 * empty optional when visiting the expression leaves the current path untouched.
 */
std::optional<IrTyped*> ComputedAccessSource(IrTyped& value) noexcept {
    if (auto* binary = value.As<IrBinary>(); binary != nullptr) {
        return IsAccess(binary->op_) ? &value : Value(binary->GetChildTarget(R::RIGHT));
    }
    if (value.As<IrUnary>() != nullptr) {
        return nullptr;
    }
    if (auto* selection = value.As<IrSelection>(); selection != nullptr) {
        for (const auto role : {R::FALSE_BLOCK, R::TRUE_BLOCK, R::CONDITION}) {
            if (auto* child = Value(selection->GetChildTarget(role)); child != nullptr) {
                if (auto source = ComputedAccessSource(*child)) {
                    return source;
                }
            }
        }
        return std::nullopt;
    }
    if (auto* aggregate = value.As<IrAggregate>(); aggregate != nullptr) {
        auto* child = aggregate->GetChild();
        if (child != nullptr &&
            (aggregate->syntax_ == S::CONSTRUCTOR || aggregate->syntax_ == S::CALL)) {
            child = child->GetSibling();
        }
        if (child == nullptr) {
            return std::nullopt;
        }
        while (child->GetSibling() != nullptr) {
            child = child->GetSibling();
        }
        return Value(child);
    }
    if (value.As<IrSymbol>() != nullptr) {
        return &value;
    }
    return std::nullopt;
}

/**
 * @brief Extracts the base symbol and, when requested, its structure member path.
 * @param value Object occurrence to inspect.
 * @param members Optional reusable buffer receiving member indices in access order.
 * @return Base symbol when the object refers to a named variable.
 */
IrSymbol* Object(IrTyped& value, std::pmr::u32string* members = nullptr) {
    if (members != nullptr) {
        members->clear();
    }

    auto* node = &value;
    while (node != nullptr) {
        if (auto* symbol = node->As<IrSymbol>(); symbol != nullptr) {
            if (members != nullptr) {
                std::reverse(members->begin(), members->end());
            }
            return symbol;
        }

        auto* access = node->As<IrBinary>();
        if (access != nullptr && IsAccess(access->op_)) {
            if (members != nullptr && access->op_ == O::EOpIndexDirectStruct) {
                const auto* index  = Value(access->GetChildTarget(R::RIGHT));
                const auto* field  = index == nullptr ? nullptr : index->As<IrConstantUnion>();
                unsigned    member = 0;
                if (field == nullptr || !SpUnsignedValue(field->const_array_, member)) {
                    return nullptr;
                }
                members->push_back(static_cast<char32_t>(member));
            }
            node = Value(access->GetChildTarget(R::LEFT));
        } else if (node != &value) {
            // glslang's definition collector leaves the last recorded object
            // from a computed base on its access chain, without marking the
            // intermediate operations or visiting the index expression.
            node = ComputedAccessSource(*node).value_or(nullptr);
        } else {
            return nullptr;
        }
    }
    return nullptr;
}

/**
 * @brief Hashes an access path with its scoped symbol identity.
 * @param object Base symbol and borrowed field indices.
 * @return Hash suitable for the precise work set.
 */
std::size_t HashAccess(const Access& object) noexcept {
    return std::hash<long long>{}(object.first) ^ (std::hash<Members>{}(object.second) << 1);
}

/**
 * @brief Indexes writes and traces precise dependencies with request-local scratch storage.
 */
class PrecisePropagation final {
public:

    /**
     * @brief Initializes the work lists without allocating heap storage for small shaders.
     * @param storage Scratch resource shared by temporary paths and traversal state.
     */
    explicit PrecisePropagation(std::pmr::memory_resource& storage)
        : storage_(storage),
          writes_(&storage),
          known_(0, HashAccess, &storage),
          pending_(&storage),
          members_(&storage),
          scan_(&storage),
          returns_(&storage),
          expressions_(&storage) {
    }

    /**
     * @brief Collects executable writes and marks the transitive dependencies of precise values.
     * @param root Completed translation unit.
     */
    void Run(IrAggregate& root) {
        scan_.emplace_back(&root, false, false);
        while (!scan_.empty()) {
            auto [entry, precise_return, include_siblings] = scan_.back();
            scan_.pop_back();
            if (auto* sibling = entry->GetSibling(); include_siblings && sibling != nullptr) {
                scan_.emplace_back(sibling, precise_return, true);
            }
            auto* node = entry->GetTarget();
            if (node == nullptr) {
                continue;
            }

            if (auto* function = node->As<IrAggregate>();
                function != nullptr && function->syntax_ == S::FUNCTION_DEFINITION) {
                precise_return = function->type_.qualifier_.no_contraction_;
            }
            if (auto* branch = node->As<IrBranch>(); branch != nullptr) {
                auto* result = branch->GetChildTarget(R::EXPRESSION);
                if (!precise_return || branch->flow_op_ != O::EOpReturn || result == nullptr) {
                    continue;
                }
                returns_.push_back(result);
            }
            bool include_all_children = true;
            if (auto* instruction = Operation(*node); instruction != nullptr) {
                // A dereference follows the stored value through its base. The
                // reference collector leaves the index and its side effects outside
                // the set of definitions used for precise propagation.
                include_all_children = !IsAccess(instruction->op_);
                if (auto* destination = Destination(*instruction); destination != nullptr) {
                    const bool seed = destination->type_.qualifier_.no_contraction_;
                    if (auto* base = Object(*destination, seed ? &members_ : nullptr);
                        base != nullptr) {
                        writes_.emplace(base->id_, instruction);
                        if (seed) {
                            Queue(base->id_, members_);
                        }
                    }
                }
            }
            if (auto* child = node->GetChild(); child != nullptr) {
                scan_.emplace_back(child, precise_return, include_all_children);
            }
        }

        for (auto* result : returns_) {
            Trace(*result, {});
        }
        while (!pending_.empty()) {
            const auto [symbol, path] = pending_.back();
            pending_.pop_back();
            if (!path.empty() && known_.count(Access{symbol, {}}) != 0) {
                continue;
            }
            const auto [begin, end] = writes_.equal_range(symbol);
            for (auto write = begin; write != end; ++write) {
                Follow(*write->second, path);
            }
        }
    }

private:

    /**
     * @brief Retains a path once and queues its writers for traversal.
     * @param symbol Scoped identity of the accessed object.
     * @param members Borrowed path, possibly in the reusable active buffer.
     */
    void Queue(long long symbol, Members members) {
        // Recursive buffer-reference writes can repeatedly prepend a field. Beyond the
        // grammar's nesting limit, propagating through the whole object bounds that cycle.
        if (members.size() > 384) {
            members = {};
        }
        if (known_.count(Access{symbol, members}) != 0 ||
            (!members.empty() && known_.count(Access{symbol, {}}) != 0)) {
            return;
        }
        if (!members.empty()) {
            auto* data =
                std::pmr::polymorphic_allocator<char32_t>(&storage_).allocate(members.size());
            std::uninitialized_copy(members.begin(), members.end(), data);
            members = Members(data, members.size());
        }
        const Access object{symbol, members};
        known_.insert(object);
        pending_.push_back(object);
    }

    /**
     * @brief Compares the indexed write's destination with one precise access path.
     * @param write Operation indexed under the target's base symbol.
     * @param precise_path Member path requiring precise evaluation.
     */
    void Follow(IrOperator& write, Members precise_path) {
        auto& destination = *Destination(write);
        if (Object(destination, &members_) == nullptr) {
            return;
        }

        const Members assigned(members_);
        auto*         node   = &destination;
        IrTyped*      anchor = nullptr;
        auto          depth  = assigned.size();
        while (node != nullptr) {
            if (node->type_.qualifier_.no_contraction_ ||
                (depth == precise_path.size() && assigned.substr(0, depth) == precise_path)) {
                anchor = node;
            }
            auto* access = node->As<IrBinary>();
            if (access == nullptr || !IsAccess(access->op_)) {
                break;
            }
            depth -= access->op_ == O::EOpIndexDirectStruct ? 1u : 0u;
            node = Value(access->GetChildTarget(R::LEFT));
        }

        Members suffix;
        if (anchor != nullptr) {
            for (auto* part = &destination;; part = Value(part->GetChildTarget(R::LEFT))) {
                part->type_.qualifier_.no_contraction_ = true;
                if (part == anchor) {
                    break;
                }
            }
        } else if (
            precise_path.size() >= assigned.size() &&
            precise_path.substr(0, assigned.size()) == assigned) {
            suffix = precise_path.substr(assigned.size());
        } else {
            return;
        }
        if (IsArithmetic(write.op_)) {
            write.type_.qualifier_.no_contraction_ = true;
        }
        if (auto* source = Input(write, destination); source != nullptr) {
            Trace(*source, suffix);
        }
    }

    /**
     * @brief Marks one dependency expression and queues the objects it reads.
     * @param result Expression consumed by a precise write or return.
     * @param suffix Remaining structure members when only part of the result is precise.
     */
    void Trace(IrNode& result, Members suffix) {
        expressions_.emplace_back(&result, suffix);
        while (!expressions_.empty()) {
            auto [node, members] = expressions_.back();
            expressions_.pop_back();
            auto* instruction = Operation(*node);
            if (node->As<IrSymbol>() != nullptr ||
                (node->As<IrBinary>() != nullptr && IsAccess(instruction->op_))) {
                auto& value = static_cast<IrTyped&>(*node);
                if (members.empty()) {
                    value.type_.qualifier_.no_contraction_ = true;
                }
                if (auto* base = Object(value, &members_); base != nullptr) {
                    members_.append(members);
                    Queue(base->id_, members_);
                }
                continue;
            }
            if (instruction != nullptr && IsArithmetic(instruction->op_) &&
                (node->As<IrUnary>() != nullptr ||
                 (node->As<IrBinary>() != nullptr &&
                  instruction->type_.basic_type_ != IrBasicType::EbtInt))) {
                instruction->type_.qualifier_.no_contraction_ = true;
            }

            auto* child = node->GetChild();
            if (auto* call = node->As<IrAggregate>();
                call != nullptr && child != nullptr &&
                (call->syntax_ == S::CONSTRUCTOR || call->syntax_ == S::CALL)) {
                child = child->GetSibling();
            }
            if (instruction != nullptr && instruction->op_ == O::EOpConstructStruct &&
                !members.empty()) {
                for (char32_t field = members.front(); field != 0 && child != nullptr; --field) {
                    child = child->GetSibling();
                }
                if (child != nullptr && child->GetTarget() != nullptr) {
                    expressions_.emplace_back(child->GetTarget(), members.substr(1));
                }
            } else {
                for (; child != nullptr; child = child->GetSibling()) {
                    if (auto* entry = child->GetTarget(); entry != nullptr) {
                        expressions_.emplace_back(entry, members);
                    }
                }
            }
        }
    }

    /** @brief Temporary memory used for one precise propagation pass. */
    std::pmr::memory_resource& storage_;

    /** @brief Executable writes grouped by their destination's symbol identity. */
    std::pmr::unordered_multimap<long long, IrOperator*> writes_;

    /** @brief Deduplicated precise accesses, with member paths backed by scratch storage. */
    std::pmr::unordered_set<Access, decltype(&HashAccess)> known_;

    /** @brief Accesses whose defining writes are processed depth-first. */
    std::pmr::vector<Access> pending_;

    /** @brief Reused scratch space for reading one occurrence's member path. */
    std::pmr::u32string members_;

    /** @brief Queued syntax entries with enclosing return and sibling traversal flags. */
    std::pmr::vector<std::tuple<IrNode*, bool, bool>> scan_;

    /** @brief Returns of functions whose declared result is precise. */
    std::pmr::vector<IrNode*> returns_;

    /** @brief Iterative dependency traversal and its remaining structure path. */
    std::pmr::vector<std::pair<IrNode*, Members>> expressions_;
};

}

/**
 * @brief Marks precise dependencies using scratch memory independent of the AST arena.
 * @param root Translation unit whose executable qualifier bits can be updated in place.
 */
void SpPropagatePrecise(IrAggregate& root) {
    std::array<std::byte, 8192>         scratch;
    std::pmr::monotonic_buffer_resource resource(scratch.data(), scratch.size());
    PrecisePropagation(resource).Run(root);
}

}
