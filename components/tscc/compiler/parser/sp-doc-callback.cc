/**
 * @file sp-doc-callback.cc
 * @brief Recognize callable typedefs in JavaScript documentation.
 */

#include "sp-documentation.h"
#include "../compiler-strings.h"

namespace XOS::TSCC {

/**
 * @brief Build a function type from the parameter and return tags following a callback.
 * @param index Position of the callback tag.
 * @return Detached callable type.
 */
Node* Documentation::Callback(size_t index) {
    const auto& tag  = tags_[index];
    auto*       type = Make(Kind::FUNCTION_TYPE, tag.last_, tag.last_);
    Callable(index, *type, false);
    return type;
}

/**
 * @brief Read annotated parameters and an optional return type in source order.
 * @param index Introducing tag.
 * @param owner Declaration receiving the signature.
 * @param overload Keep the range of the overload keyword and omit implicit returns.
 */
void Documentation::Callable(size_t index, Node& owner, bool overload) {
    auto*       type    = &owner;
    const auto& tag     = tags_[index];
    bool        returns = false;
    size_t      i       = index + 1;
    for (; i < tags_.size() && tags_[i].comment_ == tag.comment_; ++i) {
        const auto& part = tags_[i];
        if (part.kind_ == Strings::kDocTemplate) {
            continue;
        }
        if (part.kind_ == Strings::kDocParam || part.kind_ == Strings::kDocArg ||
            part.kind_ == Strings::kDocThis) {
            if (part.name_.find('.') != part.name_.npos) {
                if (!overload) {
                    type->last_ = part.last_;
                    type->end_  = Position(part.last_);
                }
                continue;
            }
            auto* parameter = Make(Kind::PARAMETER, part.first_, part.last_);
            if (part.described_ || part.kind_ == Strings::kDocThis) {
                parameter->flags_ |= Flags::kHasJsDoc;
            }
            auto* annotation = part.kind_ == Strings::kDocThis ? Type(part.type_) : Object(i);
            if (annotation && annotation->kind_ == Kind::JSDOC_VARIADIC_TYPE) {
                parameter->Append(*Make(Kind::DOT_DOT_DOT_TOKEN, part.first_, part.last_));
                annotation = annotation->Detach(0);
                annotation->flags_ |= Flags::kReparsed;
            }
            if (part.kind_ == Strings::kDocThis) {
                auto* receiver  = Make(Kind::IDENTIFIER, part.first_, part.last_);
                receiver->text_ = Strings::kDocThis;
                parameter->Append(*receiver);
            } else if (!part.name_.empty()) {
                auto* identifier = Name(part.name_);
                if (part.name_.find('-') != part.name_.npos) {
                    identifier->flags_ &= ~Flags::kJsDoc;
                    identifier->flags_ |= Flags::kReparserTransformedLiteral;
                }
                parameter->Append(*identifier);
            }
            if (part.optional_) {
                parameter->Append(*Make(Kind::QUESTION_TOKEN, part.first_, part.last_));
            }
            if (annotation) {
                if (annotation->last_ > parameter->last_) {
                    parameter->last_ = annotation->last_;
                    parameter->end_  = annotation->end_;
                }
                parameter->Append(*annotation);
            }
            type->Append(*parameter);
        } else if (part.kind_ == Strings::kDocReturn || part.kind_ == Strings::kDocReturns) {
            if (auto* result = Type(part.type_)) {
                returns = true;
                type->Append(*result);
            }
        } else {
            break;
        }
        if (!overload) {
            type->last_ = part.last_;
            type->end_  = Position(part.last_);
        }
        if (returns) {
            break;
        }
    }
    if (!returns && !overload) {
        auto* result   = Make(Kind::ANY_KEYWORD, type->last_, type->last_);
        result->flags_ = 0;
        result->pos_ = result->start_ = result->end_ = Node::synthetic_position_;
        type->Append(*result);
    }
}

}
