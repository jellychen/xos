/**
 * @file sp-doc-annotation.cc
 * @brief Dispatch documentation to its declared variable, assignment or function.
 */

#include "sp-documentation.h"
#include "../compiler-strings.h"
#include "../lexical/lex-spelling.h"

#include <algorithm>

namespace XOS::TSCC {

/**
 * @brief Attach tag-derived nodes in official traversal order.
 * @param owner Annotated syntax or the EOF token.
 * @param list Optional statement container for typedefs.
 * @param member Whether to accept class modifier tags.
 */
void Documentation::Apply(Node& owner, Node* list, bool member) {
    using K        = Kind;
    size_t first   = 0;
    auto*  aliases = member || owner.kind_ == K::PROPERTY_ASSIGNMENT ? parser_.statements_ : list;
    for (size_t i = 0; i < tags_.size(); ++i) {
        const auto& tag = tags_[i];
        if (aliases && tag.kind_ == Strings::kDocImport &&
            tag.last_ > tag.first_ + 1 + tag.kind_.size()) {
            aliases->Append(*Import(tag));
            first = i + 1;
        }
        if ((tag.kind_ == Strings::kDocTypedef || tag.kind_ == Strings::kDocCallback) && aliases &&
            (!tag.name_.empty() || (tag.kind_ == Strings::kDocTypedef && !tag.type_.empty()))) {
            auto* alias = Alias(i);
            if (alias->kind_ != K::JSTYPE_ALIAS_DECLARATION || alias->Children().size() > 1) {
                aliases->Append(*alias);
            }
            if (tag.kind_ == Strings::kDocCallback) {
                first = i + 1;
                while (first < tags_.size() && tags_[first].comment_ == tag.comment_) {
                    ++first;
                }
            }
        }
    }

    /*
     * A leading parenthesis owns its documentation even when a following
     * operator wraps it in a larger expression.
     */
    if (owner.kind_ == K::EXPRESSION_STATEMENT && owner.Child(0) &&
        owner.Child(0)->first_ < source_.size() && source_[owner.Child(0)->first_] == '(') {
        owner.flags_ &= ~Flags::kHasJsDoc;
        auto* left = owner.Children().front();
        while (left->kind_ != K::PARENTHESIZED_EXPRESSION && !left->Children().empty()) {
            left = left->Children().front();
        }
        if (left->kind_ == K::PARENTHESIZED_EXPRESSION) {
            left->flags_ |= Flags::kHasJsDoc;
        }
    }
    if (first == tags_.size()) {
        return;
    }
    Node* target = &owner;
    if (owner.kind_ == K::VARIABLE_STATEMENT) {
        auto* declarations = owner.Children().back();
        if (declarations->Children().empty()) {
            return;
        }
        target = declarations->Children().front();
    } else if (owner.kind_ == K::EXPRESSION_STATEMENT) {
        target = owner.Children().front();
    }

    /*
     * A type on the declarator takes precedence over a statement-wide tag.
     * Only the first effective type tag may populate the type slot.
     */
    bool typed = owner.kind_ == K::VARIABLE_STATEMENT && (target->flags_ & Flags::kHasJsDoc);
    for (size_t i = first; i < tags_.size(); ++i) {
        const auto& tag = tags_[i];
        if (tag.consumed_) {
            continue;
        }
        const bool assignment =
            target->kind_ == K::BINARY_EXPRESSION && target->Children().size() >= 3 &&
            target->Child(target->Children().size() - 2)->kind_ == K::EQUALS_TOKEN;
        if (assignment ||
            (member &&
             (target->kind_ == K::METHOD_DECLARATION || target->kind_ == K::PROPERTY_DECLARATION ||
              target->kind_ == K::GET_ACCESSOR || target->kind_ == K::SET_ACCESSOR ||
              target->kind_ == K::CONSTRUCTOR))) {
            for (const auto kind :
                 {K::PRIVATE_KEYWORD,
                  K::PROTECTED_KEYWORD,
                  K::PUBLIC_KEYWORD,
                  K::OVERRIDE_KEYWORD,
                  K::READONLY_KEYWORD}) {
                if (tag.kind_ == Detail::kSpellings[static_cast<size_t>(kind)]) {
                    auto* modifier = Make(kind, tag.first_, tag.last_);
                    modifier->flags_ |= target->flags_ & Flags::kAwaitContext;
                    size_t position = 0;
                    while (target->Child(position) &&
                           target->Child(position)->kind_ >= K::BREAK_KEYWORD &&
                           target->Child(position)->kind_ <= K::OF_KEYWORD) {
                        ++position;
                    }
                    target->Insert(position, *modifier);
                    break;
                }
            }
        }
        if (target->kind_ == K::RETURN_STATEMENT && tag.kind_ == Strings::kDocType &&
            !tag.type_.empty() && target->Child(0)) {
            target->Append(*Assertion(target->Detach(0), tag));
        }
        if (tag.kind_ == Strings::kDocSatisfies && !tag.type_.empty() &&
            (assignment ||
             (target->kind_ == K::VARIABLE_DECLARATION && target->has_initializer_))) {
            auto* operand = target->Detach(target->Children().size() - 1);
            target->Append(*Assertion(operand, tag));
        }
        if (typed || tag.kind_ != Strings::kDocType || tag.type_.empty()) {
            continue;
        }
        typed = true;
        if ((target->kind_ == K::SET_ACCESSOR || target->kind_ == K::GET_ACCESSOR) &&
            !target->Children().empty()) {
            target->Insert(target->Children().size() - 1, *Type(tag.type_));
        } else if (target->kind_ == K::PARAMETER) {
            target->Insert(
                target->Child(0) && target->Child(0)->kind_ == K::DOT_DOT_DOT_TOKEN ? 2 : 1,
                *Type(tag.type_));
        } else if (target->kind_ == K::EXPORT_ASSIGNMENT) {
            target->Insert(0, *Type(tag.type_));
        } else if (
            target->kind_ == K::VARIABLE_DECLARATION || target->kind_ == K::BINARY_EXPRESSION ||
            target->kind_ == K::PROPERTY_ASSIGNMENT ||
            target->kind_ == K::SHORTHAND_PROPERTY_ASSIGNMENT) {
            const auto index =
                target->kind_ == K::BINARY_EXPRESSION ? target->Children().size() - 2 : 1;
            target->Insert(index, *Type(tag.type_));
        } else if (
            (target->kind_ == K::FUNCTION_DECLARATION || target->kind_ == K::FUNCTION_EXPRESSION ||
             target->kind_ == K::METHOD_DECLARATION) &&
            tag.comment_ == tags_.back().comment_ && !target->Children().empty()) {
            const bool explicitType = std::any_of(
                target->Children().begin(), target->Children().end(), [](const Node* child) {
                    return child->kind_ == K::PARAMETER && (child->flags_ & Flags::kHasJsDoc);
                });
            if (!explicitType &&
                !std::any_of(tags_.begin() + first, tags_.begin() + i, [&](const auto& item) {
                    return item.comment_ == tag.comment_ && (item.kind_ == Strings::kDocReturn ||
                                                             item.kind_ == Strings::kDocReturns ||
                                                             item.kind_ == Strings::kDocParam ||
                                                             item.kind_ == Strings::kDocTemplate);
                })) {
                target->Insert(target->Children().size() - 1, *Type(tag.type_));
                return;
            }
        } else if (target->kind_ == K::PROPERTY_DECLARATION) {
            target->Insert(
                target->Children().size() - (target->has_initializer_ ? 1 : 0), *Type(tag.type_));
        }
    }
    if (target->kind_ == K::RETURN_STATEMENT && target->Child(0)) {
        target = target->Children().front();
    }
    if ((target->kind_ == K::VARIABLE_DECLARATION || target->kind_ == K::BINARY_EXPRESSION ||
         target->kind_ == K::PROPERTY_DECLARATION || target->kind_ == K::PROPERTY_ASSIGNMENT) &&
        !target->Children().empty()) {
        target = target->Children().back();
    }
    /*
     * Chained assignments share the signature of the rightmost callable.
     */
    while (target->kind_ == K::BINARY_EXPRESSION && target->Children().size() >= 3 &&
           target->Child(target->Children().size() - 2)->kind_ == K::EQUALS_TOKEN) {
        target = target->Children().back();
    }
    if (target->kind_ == K::CLASS_DECLARATION) {
        size_t start = tags_.size();
        while (start > first && tags_[start - 1].comment_ == tags_.back().comment_) {
            --start;
        }
        Templates(*target, start, tags_.size());
        Heritage(*target, start);
    }
    if (target->kind_ == K::SATISFIES_EXPRESSION && !target->Children().empty()) {
        target = target->Children().front();
    }
    switch (target->kind_) {
    case K::FUNCTION_DECLARATION:
    case K::FUNCTION_EXPRESSION:
    case K::ARROW_FUNCTION:
    case K::METHOD_DECLARATION:
    case K::CONSTRUCTOR:
    case K::GET_ACCESSOR:
    case K::SET_ACCESSOR:         {
        size_t start = tags_.size();
        while (start > first && tags_[start - 1].comment_ == tags_.back().comment_) {
            --start;
        }
        Templates(*target, start, tags_.size());
        if (list && (target->kind_ == K::FUNCTION_DECLARATION ||
                     target->kind_ == K::METHOD_DECLARATION || target->kind_ == K::CONSTRUCTOR)) {
            for (size_t i = first; i < tags_.size(); ++i) {
                if (tags_[i].kind_ == Strings::kDocOverload) {
                    Overload(i, *target, *list);
                }
            }
        }
        Signature(*target, start);
        break;
    }
    default: break;
    }
}

/**
 * @brief Preserve the operand range when turning documentation into an assertion.
 * @param operand Detached expression in the program arena.
 * @param tag Source-backed type annotation.
 * @return Detached assertion with the operand and the reparsed type as children.
 */
Node* Documentation::Assertion(Node* operand, const DocTag& tag) {
    const auto kind =
        tag.kind_ == Strings::kDocSatisfies ? Kind::SATISFIES_EXPRESSION : Kind::AS_EXPRESSION;
    auto* cast = parser_.arena_.Make(kind);
    cast->CopySource(*operand);
    cast->flags_ &= ~Flags::kHasJsDoc;
    cast->Append(*operand);

    /*
     * Missing braces on a satisfies tag affect the type name, while the
     * surrounding JavaScript expression remains usable.
     */
    auto* annotation = Type(tag.type_);
    if (kind == Kind::SATISFIES_EXPRESSION && tag.type_.data() > source_.data() &&
        tag.type_.data()[-1] != '{' && annotation->Child(0)) {
        annotation->Children().front()->flags_ |= Flags::kNodeError;
    }
    cast->Append(*annotation);
    return cast;
}

/**
 * @brief Wrap a parenthesized operand in a JSDoc type assertion.
 * @param expression Completed parenthesized expression.
 * @return The enclosing expression with the typed operand.
 */
Node* Documentation::Cast(Node* expression) {
    for (const auto& tag : tags_) {
        if ((tag.kind_ == Strings::kDocType || tag.kind_ == Strings::kDocSatisfies) &&
            !tag.type_.empty()) {
            expression->Append(*Assertion(expression->Detach(0), tag));
            expression->flags_ |= Flags::kHasJsDoc;
            break;
        }
    }
    return expression;
}

}
