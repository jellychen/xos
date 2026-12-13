/**
 * @file sp-doc-heritage.cc
 * @brief JavaScript class heritage annotations.
 */

#include "sp-documentation.h"
#include "../compiler-strings.h"

namespace XOS::TSCC {

/**
 * @brief Supply erased base arguments and group implemented types in a synthetic clause.
 * @param owner Parsed class.
 * @param first First tag attached to this class.
 */
void Documentation::Heritage(Node& owner, size_t first) {
    Node* interfaces = nullptr;
    for (size_t i = first; i < tags_.size(); ++i) {
        const auto& tag         = tags_[i];
        const bool  implemented = tag.kind_ == Strings::kDocImplements;
        if (!implemented && tag.kind_ != Strings::kDocExtends &&
            tag.kind_ != Strings::kDocAugments) {
            continue;
        }
        if (tag.type_.empty()) {
            if (implemented && !interfaces) {
                const auto pos = tag.first_ + 1 + tag.kind_.size();
                interfaces     = Make(Kind::HERITAGE_CLAUSE, pos, pos);
                auto* base     = Make(Kind::EXPRESSION_WITH_TYPE_ARGUMENTS, pos, pos);
                auto* missing  = Make(Kind::IDENTIFIER, pos, pos);
                base->flags_ |= Flags::kJsDoc;
                missing->flags_ = Flags::kJsDoc | Flags::kJavaScriptFile | Flags::kNodeError;
                base->Append(*missing);
                interfaces->Append(*base);
            }
            continue;
        }

        auto                         tokens = Tokens(tag.type_);
        std::pmr::vector<Diagnostic> diagnostics(&pool_);
        Parser                       nested(tokens, parser_.arena_, diagnostics);
        nested.flags_       = Flags::kJavaScriptFile | Flags::kJsDoc;
        auto* base          = nested.Begin(Kind::EXPRESSION_WITH_TYPE_ARGUMENTS);
        tokens.front().pos_ = tokens.front().start_;
        nested.Add(base, nested.MemberPath());
        nested.Take(Kind::DOT_TOKEN);
        nested.TypeArguments(base);
        nested.Finish(base);
        base->flags_ |= Flags::kReparsed;
        if (implemented) {
            if (!interfaces) {
                interfaces        = Make(Kind::HERITAGE_CLAUSE, base->first_, base->last_);
                interfaces->text_ = tag.kind_;
                interfaces->pos_  = base->pos_;
            }
            interfaces->Append(*base);
            continue;
        }

        for (auto* clause : owner.Children()) {
            if (clause->kind_ != Kind::HERITAGE_CLAUSE || clause->Children().empty()) {
                continue;
            }
            auto* actual = clause->Children().front();
            while (base->Children().size() > 1) {
                auto* argument = base->Detach(1);
                argument->flags_ |= Flags::kReparsed;
                actual->Append(*argument);
            }
            break;
        }
    }
    if (interfaces) {
        size_t offset = 0;
        for (auto* child : owner.Children()) {
            if (child->kind_ >= Kind::PROPERTY_DECLARATION && child->kind_ <= Kind::SET_ACCESSOR) {
                break;
            }
            ++offset;
        }
        owner.Insert(offset, *interfaces);
    }
}

}
