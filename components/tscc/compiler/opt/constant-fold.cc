/**
 * @file constant-fold.cc
 * @brief Postorder constant evaluation with JavaScript safe integer bounds.
 */

#include "constant-fold.h"

#include "../ast/nodes/ir-binary-expression.h"

#include <charconv>
#include <cmath>
#include <optional>

namespace XOS::TSCC {

namespace {
/**
 * @brief Read a decimal operand that can be represented exactly.
 * @param node Candidate integer literal.
 * @return Its value or an empty optional for unsupported spellings.
 */
std::optional<double> Number(const Node& node) {
    if (node.kind_ != Kind::NUMERIC_LITERAL || node.text_.empty() ||
        (node.text_.size() > 1 && node.text_.front() == '0')) {
        return {};
    }
    long long  value        = 0;
    const auto end          = node.text_.data() + node.text_.size();
    const auto [ptr, error] = std::from_chars(node.text_.data(), end, value);
    if (error != std::errc{} || ptr != end || value > 9007199254740991LL || value < 0) {
        return {};
    }
    return static_cast<double>(value);
}

/**
 * @brief Evaluate only pure arithmetic whose intermediate values remain safe integers.
 * @param node Candidate expression.
 * @return Folded number or no value if the runtime must evaluate the expression.
 */
std::optional<double> Evaluate(const Node& node) {
    if (node.kind_ != Kind::BINARY_EXPRESSION) {
        return Number(node);
    }

    /*
     * Reject effectful operators before inspecting operands. Short-circuit evaluation
     * cannot be replaced by eagerly evaluating both children.
     */
    const auto& binary = static_cast<const IR::BinaryExpression&>(node);
    const auto  op     = binary.Operator()->kind_;
    if (op != Kind::PLUS_TOKEN && op != Kind::MINUS_TOKEN && op != Kind::ASTERISK_TOKEN) {
        return {};
    }

    const auto left = Evaluate(*binary.Left());
    if (!left) {
        return {};
    }

    const auto right = Evaluate(*binary.Right());
    if (!right) {
        return {};
    }

    /*
     * Negative values need a separate prefix node. Preserve those expressions verbatim.
     */
    const double value = op == Kind::PLUS_TOKEN    ? *left + *right
                         : op == Kind::MINUS_TOKEN ? *left - *right
                                                   : *left * *right;
    if (std::signbit(value) || value > 9007199254740991.0) {
        return {};
    }
    return value;
}

/**
 * @brief Find the first reducible innermost operation without allocating any nodes.
 * @param node Input subtree.
 * @return True when the transformation must produce a new tree.
 */
bool CanFold(const Node& node) {
    if (node.kind_ == Kind::BINARY_EXPRESSION) {
        const auto& binary = static_cast<const IR::BinaryExpression&>(node);
        if (binary.Left()->kind_ == Kind::NUMERIC_LITERAL &&
            binary.Right()->kind_ == Kind::NUMERIC_LITERAL && Evaluate(node)) {
            return true;
        }
    }

    for (const auto* child : node.Children()) {
        if (CanFold(*child)) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Construct a separate tree while skipping children subsumed by folded expressions.
 * @param input Unmodified subtree.
 * @param arena Owner of synthesized spelling and syntax.
 * @return Borrowed tree with independent parent links.
 */
Node* Rewrite(const Node& input, Arena& arena) {
    if (input.kind_ == Kind::BINARY_EXPRESSION) {
        if (const auto value = Evaluate(input)) {
            /*
             * A safe nonnegative integer fits in sixteen decimal digits.
             */
            char       buffer[16];
            const auto result =
                std::to_chars(buffer, buffer + sizeof(buffer), static_cast<long long>(*value));
            auto* literal = arena.Make(Kind::NUMERIC_LITERAL);
            literal->CopySource(input);
            literal->text_ = arena.Save({buffer, static_cast<size_t>(result.ptr - buffer)});
            return literal;
        }
    }

    /*
     * Sharing a child with a changed ancestor would invalidate its original parent link.
     */
    auto* copy = arena.Make(input.kind_);
    copy->CopySource(input);
    for (const auto* child : input.Children()) {
        copy->Append(*Rewrite(*child, arena));
    }
    return copy;
}

}

/**
 * @brief Preserve the input tree and allocate a replacement only for changed files.
 * @param input Parsed file root.
 * @param arena Storage for the optimized tree.
 * @return Borrowed input or a new arena-owned root.
 */
const Node* FoldConstants(const Node& input, Arena& arena) {
    return CanFold(input) ? Rewrite(input, arena) : &input;
}

}
