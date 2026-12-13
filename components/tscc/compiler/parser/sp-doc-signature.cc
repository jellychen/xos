/**
 * @file sp-doc-signature.cc
 * @brief Bind documentation annotations to JavaScript callable syntax.
 */

#include "sp-documentation.h"
#include "../lexical/lex-cursor.h"
#include "../compiler-strings.h"

namespace XOS::TSCC {

/**
 * @brief Insert parameter types before default values and result types before bodies.
 * @param owner Function, method or arrow receiving the annotations.
 * @param first First tag after any preceding callback declarations.
 */
void Documentation::Signature(Node& owner, size_t first) {
    size_t ordinal = 0;
    for (size_t i = first; i < tags_.size(); ++i) {
        const auto& tag = tags_[i];
        /*
         * Parameters inside an overload belong to its synthesized signature.
         * Resume collecting implementation tags after its return type.
         */
        if (tag.kind_ == Strings::kDocOverload) {
            while (i + 1 < tags_.size() && tags_[i + 1].comment_ == tag.comment_) {
                ++i;
                if (tags_[i].kind_ == Strings::kDocReturn ||
                    tags_[i].kind_ == Strings::kDocReturns) {
                    break;
                }
            }
            continue;
        }
        if (tag.kind_ == Strings::kDocThis) {
            bool explicitThis = false;
            for (const auto* child : owner.Children()) {
                if (child->kind_ == Kind::PARAMETER && child->Child(0) &&
                    child->Child(0)->text_ == Strings::kDocThis) {
                    explicitThis = true;
                    break;
                }
            }
            if (explicitThis) {
                continue;
            }
            auto* parameter =
                Make(Kind::PARAMETER, tag.first_ + 1, tag.first_ + 1 + tag.kind_.size());
            auto* receiver  = Make(Kind::IDENTIFIER, tag.first_, tag.first_);
            receiver->text_ = Strings::kDocThis;
            receiver->pos_ = receiver->start_ = receiver->end_ = Node::synthetic_position_;
            receiver->flags_                                   = 0;
            parameter->Append(*receiver);
            if (auto* type = Type(tag.type_)) {
                parameter->Append(*type);
            } else {
                auto* reference = Make(Kind::TYPE_REFERENCE, parameter->last_, parameter->last_);
                auto* missing   = Make(Kind::IDENTIFIER, parameter->last_, parameter->last_);
                reference->flags_ |= Flags::kJsDoc;
                missing->flags_ = Flags::kJavaScriptFile | Flags::kJsDoc | Flags::kNodeError;
                reference->Append(*missing);
                parameter->Append(*reference);
            }
            size_t at = 0;
            for (const auto* child : owner.Children()) {
                if (child->kind_ == Kind::PARAMETER || child->kind_ == Kind::BLOCK) {
                    break;
                }
                ++at;
            }
            owner.Insert(at, *parameter);
            ++ordinal;
            continue;
        }
        if (tag.kind_ == Strings::kDocReturn || tag.kind_ == Strings::kDocReturns) {
            if (auto* type = Type(tag.type_)) {
                const auto count = owner.Children().size();
                const auto tail  = owner.kind_ == Kind::ARROW_FUNCTION ? 2u : 1u;
                owner.Insert(count >= tail ? count - tail : 0, *type);
            }
            continue;
        }
        if ((tag.kind_ != Strings::kDocParam && tag.kind_ != Strings::kDocArg) ||
            tag.name_.find('.') != tag.name_.npos) {
            continue;
        }
        size_t current = 0;
        for (auto* parameter : owner.Children()) {
            if (parameter->kind_ != Kind::PARAMETER) {
                continue;
            }
            const size_t index =
                parameter->Child(0) && parameter->Child(0)->kind_ == Kind::DOT_DOT_DOT_TOKEN ? 1
                                                                                             : 0;
            auto*      binding    = parameter->Child(index);
            const bool positional = current++ == ordinal;
            if (!binding || (!Detail::Cursor::MatchesIdentifier(tag.name_, binding->text_) &&
                             !(positional && (tag.name_.empty() ||
                                              binding->kind_ == Kind::OBJECT_BINDING_PATTERN ||
                                              binding->kind_ == Kind::ARRAY_BINDING_PATTERN)))) {
                continue;
            }
            if (parameter->Child(index + 1) &&
                (parameter->Child(index + 1)->flags_ & Flags::kReparsed)) {
                break;
            }
            size_t insert = index + 1;
            auto*  type   = Object(i);
            if (tag.optional_ &&
                (!tag.type_.ends_with('=') || (type && type->kind_ == Kind::JSDOC_OPTIONAL_TYPE))) {
                const auto end = type && type->last_ > tag.last_ ? type->last_ : tag.last_;
                parameter->Insert(insert++, *Make(Kind::QUESTION_TOKEN, tag.first_, end));
            }
            if (type) {
                parameter->Insert(insert, *type);
            }
            break;
        }
        ++ordinal;
    }
}

}
