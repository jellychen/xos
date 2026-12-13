/**
 * @file sp-doc-template.cc
 * @brief Attach type parameters from JavaScript template tags.
 */

#include "sp-documentation.h"
#include "../compiler-strings.h"

namespace XOS::TSCC {

/**
 * @brief Place template tags between declaration names and value parameters.
 * @param owner Documented declaration.
 * @param begin First tag to consider.
 * @param end Exclusive end of the tag range.
 */
void Documentation::Templates(Node& owner, size_t begin, size_t end) {
    size_t offset = 0;
    for (auto* child : owner.Children()) {
        if (child->kind_ == Kind::PARAMETER || child->kind_ == Kind::BLOCK ||
            child->kind_ == Kind::EQUALS_GREATER_THAN_TOKEN) {
            break;
        }
        ++offset;
        if (child->kind_ == Kind::IDENTIFIER || child->kind_ == Kind::PRIVATE_IDENTIFIER) {
            break;
        }
    }
    for (size_t i = begin; i < end; ++i) {
        const auto& tag = tags_[i];
        if (tag.kind_ != Strings::kDocTemplate || tag.name_.empty()) {
            continue;
        }
        if (tag.type_.empty()) {
            auto                         tokens = Tokens(tag.parameters_);
            std::pmr::vector<Diagnostic> diagnostics(&pool_);
            Parser                       nested(tokens, parser_.arena_, diagnostics);
            nested.flags_ =
                Flags::kJavaScriptFile | Flags::kJsDoc | (parser_.flags_ & Flags::kAwaitContext);
            do {
                const auto& open      = nested.Peek();
                const bool  bracketed = nested.Take(Kind::OPEN_BRACKET_TOKEN);
                if (nested.Peek().kind_ < Kind::IDENTIFIER) {
                    break;
                }
                auto* parameter = nested.TypeParameter();
                if (bracketed) {
                    if (nested.Take(Kind::CLOSE_BRACKET_TOKEN)) {
                        parameter->first_ = open.byte_;
                        parameter->start_ = open.start_;
                        nested.Finish(parameter);
                    }
                }
                parameter->pos_ = parameter->start_;
                for (auto* child : parameter->Children()) {
                    if (child->kind_ == Kind::IDENTIFIER) {
                        child->pos_ = child->start_;
                        break;
                    }
                }
                parameter->flags_ |= Flags::kReparsed;
                owner.Insert(offset++, *parameter);
            } while (nested.Take(Kind::COMMA_TOKEN));
            parser_.source_flags_ |= nested.source_flags_;
            continue;
        }
        auto       tokens   = Tokens(tag.parameters_);
        const bool constant = tokens.size() > 2 && tokens.front().kind_ == Kind::CONST_KEYWORD;
        auto*      name     = Name(constant ? tokens[1].text_ : tag.name_);
        auto*      parameter =
            Make(Kind::TYPE_PARAMETER, constant ? tokens.front().byte_ : name->first_, name->last_);
        if (constant) {
            auto* modifier = Make(
                Kind::CONST_KEYWORD,
                tokens.front().byte_,
                tokens.front().byte_ + tokens.front().text_.size());
            modifier->flags_ =
                Flags::kJsDoc | Flags::kJavaScriptFile | (parser_.flags_ & Flags::kAwaitContext);
            parameter->Append(*modifier);
        }
        parameter->Append(*name);
        if (auto* constraint = Type(tag.type_)) {
            parameter->Append(*constraint);
        }
        /*
         * An array or tuple default can contain its own square brackets.
         * Match the outer bracket before parsing the default type.
         */
        if (tag.optional_) {
            size_t depth = 0;
            auto   close = tag.parameters_.npos;
            for (size_t j = 0; j < tag.parameters_.size(); ++j) {
                if (tag.parameters_[j] == '[') {
                    ++depth;
                }
                if (tag.parameters_[j] == ']' && depth && !--depth) {
                    close = j;
                    break;
                }
            }
            const auto equals = tag.parameters_.find('=');
            if (close != tag.parameters_.npos) {
                const auto begin  = static_cast<size_t>(tag.parameters_.data() - source_.data());
                parameter->first_ = begin;
                parameter->pos_ = parameter->start_ = Position(begin);
                parameter->last_                    = begin + close + 1;
                parameter->end_                     = Position(parameter->last_);
                if (equals < close && equals + 1 < close) {
                    parameter->Append(
                        *Type(tag.parameters_.substr(equals + 1, close - equals - 1)));
                } else {
                    auto* reference = Make(Kind::TYPE_REFERENCE, begin + close, begin + close);
                    reference->flags_ |= Flags::kJsDoc;
                    auto* missing   = Make(Kind::IDENTIFIER, begin + close, begin + close);
                    missing->flags_ = Flags::kJavaScriptFile | Flags::kJsDoc | Flags::kNodeError;
                    reference->Append(*missing);
                    parameter->Append(*reference);
                }
            }
        }
        owner.Insert(offset++, *parameter);
        for (size_t j = constant ? 2 : 1;
             j + 1 < tokens.size() && tokens[j].kind_ == Kind::COMMA_TOKEN &&
             tokens[j + 1].kind_ >= Kind::IDENTIFIER;
             j += 2) {
            const auto& next = tokens[j + 1];
            auto* extra = Make(Kind::TYPE_PARAMETER, next.byte_, next.byte_ + next.text_.size());
            extra->flags_ |= Flags::kJsDoc;
            auto* identifier = Name(next.text_);
            identifier->flags_ &= ~Flags::kReparsed;
            extra->Append(*identifier);
            owner.Insert(offset++, *extra);
        }
    }
}

}
