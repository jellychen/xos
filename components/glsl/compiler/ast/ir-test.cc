/**
 * @file ir-test.cc
 * @brief Checks intrusive topology, optional semantic edges and complete node metadata.
 */

#include "ir-nodes.h"
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <type_traits>

namespace GLSL {

/**
 * @brief Fails in both debug and release builds when a semantic invariant is violated.
 * @param condition Required invariant.
 * @param message Explanation printed on failure.
 */
void IrCheck(bool condition, const char* message) {
    if (!condition) {
        std::cerr << message << '\n';
        std::exit(1);
    }
}

/**
 * @brief Requires every concrete family to share the nonvirtual, stable-address base contract.
 * @tparam T Concrete IR family.
 */
template <typename T>
void IrCheckFamily() {
    static_assert(std::is_base_of_v<IrNode, T>);
    static_assert(std::is_final_v<T>);
    static_assert(!std::is_polymorphic_v<T>);
    static_assert(!std::is_copy_constructible_v<T>);
    static_assert(!std::is_move_constructible_v<T>);
    T             node;
    const IrNode& base = node;
    IrCheck(base.As<T>() == &node, "Concrete tag must support const downcasts");
    IrCheck(
        node.GetChild() == nullptr && node.GetSibling() == nullptr,
        "All node families start detached and childless");
}

/**
 * @brief Checks ordering, detachment, cycle rejection and sharing rejection.
 */
void IrCheckTopology() {
    IrAggregate root;
    IrAggregate other;
    IrSymbol    first;
    IrSymbol    middle;
    IrSymbol    last;
    IrCheck(
        root.AppendChild(first) && root.AppendChild(middle) && root.AppendChild(last),
        "Aggregate sequence attachment failed");
    IrCheck(
        root.GetChild() == &first && first.GetSibling() == &middle &&
            middle.GetSibling() == &last && last.GetSibling() == nullptr,
        "Source order must survive sibling linking");
    IrCheck(
        !other.AppendChild(middle) && !first.AppendChild(root) && !root.AppendChild(root),
        "A direct entry cannot be reused. Cyclic links must be rejected");
    IrCheck(!other.RemoveChild(middle) && root.RemoveChild(middle), "Wrong-parent removal failed");
    IrCheck(
        first.GetSibling() == &last && middle.GetParent() == nullptr &&
            middle.GetSibling() == nullptr,
        "Middle detachment must repair both topology and detached state");
    IrCheck(other.AppendChild(middle), "Detached nodes must be reusable");
    IrCheck(
        root.RemoveChild(first) && root.GetChild() == &last && root.RemoveChild(last) &&
            root.GetChild() == nullptr,
        "First and last removal must preserve an empty list");
    IrCheck(root.As<IrBinary>() == nullptr, "A mismatched downcast must fail");
}

/**
 * @brief Checks repeated semantic identities, null slots and cycles in shared syntax graphs.
 */
void IrCheckSharedChildren() {
    IrAggregate       sequence;
    IrAggregate       nested;
    IrAggregate       detached;
    IrBinary          binary(IrOperatorKind::EOpAdd);
    IrUnary           shared(IrOperatorKind::EOpNegative);
    IrSymbol          operand;
    IrChildOccurrence empty;
    IrChildOccurrence repeat(&shared);
    IrChildOccurrence left(&repeat);
    IrChildOccurrence right(&shared);
    IrChildOccurrence cycle(&sequence);

    IrCheck(
        shared.AppendChild(operand, IrChildRole::OPERAND) && sequence.AppendChild(shared) &&
            sequence.AppendChild(empty) && sequence.AppendChild(repeat) &&
            sequence.AppendChild(binary) && binary.AppendChild(right, IrChildRole::RIGHT) &&
            binary.AppendChild(left, IrChildRole::LEFT),
        "Shared occurrences and a null sequence slot must be representable");
    IrCheck(
        sequence.GetChild() == &shared && shared.GetSibling() == &empty &&
            empty.GetTarget() == nullptr && empty.GetSibling() == &repeat &&
            repeat.GetSibling() == &binary && repeat.GetTarget() == &shared,
        "Sequence positions and duplicate identity must survive an empty slot");
    const IrNode& read_binary = binary;
    const IrNode* lhs         = read_binary.GetChild(IrChildRole::LEFT);
    const IrNode* rhs         = read_binary.GetChild(IrChildRole::RIGHT);
    IrCheck(
        lhs == &left && rhs == &right && lhs->GetSibling() == rhs && lhs->GetParent() == &binary &&
            rhs->GetParent() == &binary && lhs->GetTarget() == rhs->GetTarget() &&
            read_binary.GetChildTarget(IrChildRole::LEFT) == &shared &&
            binary.GetChildTarget(IrChildRole::RIGHT) == &shared &&
            rhs->GetTarget()->GetChild(IrChildRole::OPERAND) == &operand &&
            lhs->As<IrChildOccurrence>() == &left && lhs->As<IrUnary>() == nullptr,
        "Repeated operands retain independent links and one shared semantic subtree");
    shared.op_ = IrOperatorKind::EOpPostIncrement;
    IrCheck(
        rhs->GetTarget()->As<IrUnary>()->op_ == IrOperatorKind::EOpPostIncrement,
        "All occurrences must observe an update to the shared node");
    IrCheck(
        sequence.RemoveChild(shared) && sequence.GetChild() == &empty &&
            left.GetTarget() == &shared && right.GetTarget() == &shared,
        "Removing the direct entry must preserve the other references");
    IrCheck(
        binary.RemoveChild(left) && !binary.AppendChild(empty, IrChildRole::LEFT) &&
            binary.GetChildTarget(IrChildRole::LEFT) == nullptr,
        "An empty sequence position must not become an expression operand");

    IrChildOccurrence nested_ref(&nested);
    IrChildOccurrence detached_ref(&detached);
    IrCheck(
        sequence.AppendChild(nested_ref) && nested.AppendChild(detached_ref) &&
            !detached.AppendChild(cycle) && !detached.AppendChild(sequence) &&
            detached.GetChild() == nullptr && sequence.GetParent() == nullptr,
        "Cycles through multiple shared subtrees must fail without changing their links");
    IrCheck(
        nested.RemoveChild(detached_ref) && detached.AppendChild(sequence),
        "Removing the shared edge must make a previously cyclic attachment legal");
}

/** @brief Checks that absent condition/else/value edges never shift the meaning of other children.
 */
void IrCheckOptionalEdges() {
    IrLoop      loop;
    IrAggregate body;
    IrUnary     terminal(IrOperatorKind::EOpPostIncrement);
    IrSelection selection;
    IrSymbol    condition;
    IrAggregate true_block;
    IrAggregate duplicate;
    IrCheck(
        loop.AppendChild(body, IrChildRole::BODY) &&
            loop.AppendChild(terminal, IrChildRole::TERMINAL),
        "An infinite for loop must retain body and terminal without a condition");
    IrCheck(
        loop.GetChild(IrChildRole::CONDITION) == nullptr &&
            loop.GetChild(IrChildRole::BODY) == &body &&
            loop.GetChild(IrChildRole::TERMINAL) == &terminal,
        "Omitted loop condition must remain distinct from the terminal expression");
    IrCheck(
        selection.AppendChild(condition, IrChildRole::CONDITION) &&
            selection.AppendChild(true_block, IrChildRole::TRUE_BLOCK) &&
            !selection.AppendChild(duplicate, IrChildRole::TRUE_BLOCK),
        "Singleton edge roles must reject duplicates without mutation");
    IrCheck(
        selection.GetChild(IrChildRole::FALSE_BLOCK) == nullptr && duplicate.GetParent() == nullptr,
        "A missing else branch must remain absent");
    IrCheck(
        selection.RemoveChild(condition) &&
            selection.GetChild(IrChildRole::TRUE_BLOCK) == &true_block,
        "Semantic roles must survive earlier-child removal");
}

/**
 * @brief Checks constants, specialization graphs, qualifiers and extended type data.
 */
void IrCheckSemantics() {
    std::string     literal_text("a\0b", 3);
    IrConstantArray components(4);
    components[0] = IrConstant(std::numeric_limits<long long>::min());
    components[1] = IrConstant(std::numeric_limits<unsigned long long>::max());
    components[2] = IrConstant(-0.0);
    components[3] = IrConstant(&literal_text);
    IrConstantUnion value(components, IrType{});
    value.literal_ = true;
    IrCheck(
        std::get<long long>(value.const_array_[0].GetValue()) ==
                std::numeric_limits<long long>::min() &&
            std::get<unsigned long long>(value.const_array_[1].GetValue()) ==
                std::numeric_limits<unsigned long long>::max() &&
            std::signbit(std::get<double>(value.const_array_[2].GetValue())) &&
            std::get<const std::string*>(value.const_array_[3].GetValue())->size() == 3,
        "Composite constants must retain integer width, signed zero and embedded NUL bytes");
    IrSymbol     symbol;
    IrArraySizes dimensions;
    dimensions.sizes_.push_back({4, &value});
    symbol.const_subtree_                            = &value;
    symbol.type_.array_sizes_                        = &dimensions;
    symbol.type_.qualifier_.spec_constant_           = true;
    symbol.type_.qualifier_.layout_spec_constant_id_ = 7;
    IrCheck(
        value.GetParent() == nullptr && symbol.GetChild() == nullptr &&
            dimensions.sizes_[0].node_ == symbol.const_subtree_,
        "Shared specialization metadata must not become an intrusive syntax child");
    IrBinary multiply(IrOperatorKind::EOpMatrixTimesVector);
    multiply.type_.qualifier_.precision_ = IrPrecisionQualifier::EpqHigh;
    IrCheck(
        multiply.GetOperationPrecision() == IrPrecisionQualifier::EpqHigh,
        "Operation precision must default to result precision");
    multiply.operation_precision_ = IrPrecisionQualifier::EpqMedium;
    IrCheck(
        multiply.GetOperationPrecision() == IrPrecisionQualifier::EpqMedium,
        "Explicit operation precision must remain independent of result precision");
    IrSpirvDecorate decorations;
    decorations.decorate_ids_[42].push_back(&symbol);
    multiply.type_.qualifier_.spirv_decorate_ = &decorations;
    multiply.type_.qualifier_.no_contraction_ = true;
    IrType recursive;
    recursive.basic_type_    = IrBasicType::EbtReference;
    recursive.referent_type_ = &recursive;
    IrCheck(
        recursive.referent_type_ == &recursive &&
            multiply.type_.qualifier_.spirv_decorate_->decorate_ids_.at(42)[0] == &symbol,
        "Type and decoration graphs must preserve identity and cycles independently of syntax");
    IrCheck(
        symbol.type_.qualifier_.layout_location_ == 0xFFF &&
            symbol.type_.qualifier_.layout_binding_ == 0xFFFF &&
            symbol.type_.qualifier_.layout_secondary_viewport_relative_offset_ == -2048,
        "Unset layout sentinels must match upstream rather than denote explicit location zero");
}

}  // namespace GLSL

/**
 * @brief Runs node-layout, topology and semantic-payload regressions.
 * @return Zero on success.
 */
int main() {
    using namespace GLSL;
    static_assert(
        !std::is_polymorphic_v<IrNode> && !std::is_polymorphic_v<IrTyped> &&
        !std::is_polymorphic_v<IrOperator>);
    static_assert(!std::is_destructible_v<IrNode>);
    IrCheckFamily<IrSymbol>();
    IrCheckFamily<IrConstantUnion>();
    IrCheckFamily<IrUnary>();
    IrCheckFamily<IrBinary>();
    IrCheckFamily<IrAggregate>();
    IrCheckFamily<IrSelection>();
    IrCheckFamily<IrSwitch>();
    IrCheckFamily<IrLoop>();
    IrCheckFamily<IrBranch>();
    IrCheckFamily<IrMethod>();
    IrCheckTopology();
    IrCheckSharedChildren();
    IrCheckOptionalEdges();
    IrCheckSemantics();
    std::cout << "IR topology and semantic payload checks passed\n";
}
