/**
 * @file sp-doc-overload.cc
 * @brief Create JavaScript overload signatures from documentation tags.
 */

#include "sp-documentation.h"
#include "../compiler-strings.h"

namespace XOS::TSCC {

/**
 * @brief Preserve implementation name and modifier spans on a bodyless signature.
 * @param index Overload tag.
 * @param owner Implementation being documented.
 * @param list Parent receiving the overload before the implementation.
 */
void Documentation::Overload(size_t index, const Node& owner, Node& list) {
    const auto& tag         = tags_[index];
    const auto  begin       = tag.first_ + 1;
    auto*       declaration = Make(owner.kind_, begin, begin + tag.kind_.size());
    for (const auto* child : owner.Children()) {
        const bool name =
            child->kind_ == Kind::IDENTIFIER || child->kind_ == Kind::PRIVATE_IDENTIFIER;
        if (!name && (child->kind_ < Kind::BREAK_KEYWORD || child->kind_ > Kind::DEFER_KEYWORD)) {
            break;
        }
        auto* copy = parser_.arena_.Make(child->kind_);
        copy->CopySource(*child);
        copy->flags_ = name ? declaration->flags_ : child->flags_;
        declaration->Append(*copy);
        if (name) {
            break;
        }
    }
    auto start = index;
    while (start && tags_[start - 1].comment_ == tag.comment_) {
        --start;
    }
    auto end = index + 1;
    while (end < tags_.size() && tags_[end].comment_ == tag.comment_) {
        ++end;
    }
    if (index + 1 == end || tags_[index + 1].kind_ != Strings::kDocTemplate) {
        Templates(*declaration, start, end);
    }
    Callable(index, *declaration, true);
    list.Append(*declaration);
}

}
