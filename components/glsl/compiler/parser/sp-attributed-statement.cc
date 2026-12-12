/**
 * @file sp-attributed-statement.cc
 * @brief Keeps control-flow attributes and their argument expressions.
 */

#include "sp-state.h"
#include <limits>

namespace GLSL {

namespace {

/**
 * @brief Applies a loop hint using the source argument's signed integer payload.
 * @param loop Loop receiving a hint in source order.
 * @param attribute Syntax node carrying the hint and its optional argument.
 */
void ApplyLoopAttribute(IrLoop& loop, const IrAggregate& attribute) noexcept {
    const auto& name     = attribute.name_;
    const auto* argument = attribute.GetChild();
    if (argument == nullptr) {
        if (name == "unroll") {
            loop.unroll_ = true;
        } else if (name == "loop" || name == "dont_unroll") {
            loop.SetDontUnroll();
        } else if (name == "dependency_infinite") {
            loop.dependency_ = std::numeric_limits<unsigned>::max();
        }
        return;
    }

    const auto* constant = argument->As<IrConstantUnion>();
    if (argument->GetSibling() != nullptr || constant == nullptr ||
        constant->const_array_.Size() == 0) {
        return;
    }
    const auto* value = std::get_if<int>(&constant->const_array_[0].GetValue());
    if (value == nullptr) {
        return;
    }

    const auto count = static_cast<unsigned>(*value);
    if (name == "dependency_length" && *value > 0) {
        loop.dependency_ = count;
    } else if (name == "min_iterations") {
        loop.min_iterations_ = count;
    } else if (name == "max_iterations") {
        loop.max_iterations_ = count;
    } else if (name == "iteration_multiple" && count != 0) {
        loop.iteration_multiple_ = count;
    } else if (name == "peel_count") {
        loop.SetPeelCount(count);
    } else if (name == "partial_count") {
        loop.SetPartialCount(count);
    }
}

}

/**
 * @brief Parses a double-bracket list and attaches the controlled statement after the attributes.
 * @return Aggregate holding attributes in source order followed by the controlled statement.
 */
IrNode* ParserState::ParseAttributedStatement() {
    using K         = LexTokenKind;
    auto*      list = ParseAttributeList();
    const auto kind = Kind();
    if (kind != K::KW_IF && kind != K::KW_SWITCH && kind != K::KW_FOR && kind != K::KW_WHILE &&
        kind != K::KW_DO) {
        Fail("Control-flow attributes require an if, switch or loop");
    }

    auto* statement   = ParseStatement();
    auto* selection   = kind == K::KW_IF ? statement->As<IrSelection>() : nullptr;
    auto* switch_node = statement->As<IrSwitch>();
    auto* loop        = statement->As<IrLoop>();
    if (auto* aggregate = statement->As<IrAggregate>();
        aggregate != nullptr && aggregate->syntax_ == IrSyntaxKind::FOR_STATEMENT) {
        loop = aggregate->GetChild()->GetSibling()->As<IrLoop>();
    }

    for (auto* entry = list->GetChild(); entry != nullptr; entry = entry->GetSibling()) {
        const auto& attribute = *entry->As<IrAggregate>();
        if (loop != nullptr) {
            ApplyLoopAttribute(*loop, attribute);
        } else if (attribute.GetChild() == nullptr) {
            const bool flatten = attribute.name_ == "flatten";
            const bool branch  = attribute.name_ == "branch" || attribute.name_ == "dont_flatten";
            if (selection != nullptr) {
                selection->flatten_ |= flatten;
                selection->dont_flatten_ |= branch;
            } else if (switch_node != nullptr) {
                switch_node->flatten_ |= flatten;
                switch_node->dont_flatten_ |= branch;
            }
        }
    }

    Attach(*list, statement);
    Finish(*list);
    return list;
}

}
