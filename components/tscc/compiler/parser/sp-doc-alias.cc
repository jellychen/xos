/**
 * @file sp-doc-alias.cc
 * @brief JSDoc typedef statements and object property annotations.
 */

#include "sp-documentation.h"
#include "../compiler-strings.h"

namespace XOS::TSCC {

/**
 * @brief Collect successive property declarations under a typedef or parameter.
 * @param index Tag introducing the object.
 * @return Detached object literal type or a directly annotated type.
 */
Node* Documentation::Object(size_t index) {
    const auto& parent = tags_[index];
    auto        shape  = parent.type_;
    const bool  array  = shape.ends_with(Strings::kDocArraySuffix);
    if (array) {
        shape.remove_suffix(Strings::kDocArraySuffix.size());
    }
    if (!shape.empty() && shape != Strings::kDocObject && shape != Strings::kDocObjectKeyword) {
        return Type(parent.type_);
    }

    Node*      result = nullptr;
    const bool alias  = parent.kind_ == Strings::kDocTypedef;
    for (size_t i = index + 1; i < tags_.size(); ++i) {
        const auto& property = tags_[i];
        if (property.comment_ != parent.comment_) {
            break;
        }
        if (property.kind_ == Strings::kDocTemplate) {
            continue;
        }
        if (property.kind_ == Strings::kDocType && alias) {
            tags_[i].consumed_ = true;
            if ((property.type_ == Strings::kDocObject ||
                 property.type_ == Strings::kDocObjectKeyword) &&
                i + 1 < tags_.size() && tags_[i + 1].comment_ == parent.comment_ &&
                tags_[i + 1].kind_ == Strings::kDocProperty) {
                continue;
            }
            return Type(property.type_);
        }
        if (property.kind_ == Strings::kDocThis && !result) {
            result = Make(Kind::TYPE_LITERAL, property.first_, property.last_);
            continue;
        }
        if (property.kind_ != Strings::kDocProperty && property.kind_ != Strings::kDocProp &&
            (alias || property.kind_ != Strings::kDocParam)) {
            break;
        }

        /*
         * Only immediate children belong here. A missing intermediate field
         * cannot be inferred from a deeper dotted name.
         */
        auto path = property.name_;
        if (!alias) {
            if (!path.starts_with(parent.name_)) {
                break;
            }
            path.remove_prefix(parent.name_.size());
            if (array && path.starts_with(Strings::kDocArraySuffix)) {
                path.remove_prefix(Strings::kDocArraySuffix.size());
            }
            if (!path.starts_with('.')) {
                break;
            }
            path.remove_prefix(1);
        }
        if (path.find('.') != path.npos) {
            continue;
        }
        auto* member = Make(Kind::PROPERTY_SIGNATURE, property.first_, property.last_);
        if (property.described_) {
            member->flags_ |= Flags::kHasJsDoc;
        }
        if (path.empty() || path.find('-') != path.npos) {
            const auto byte = static_cast<size_t>(path.data() - source_.data());
            auto*      name = Make(Kind::STRING_LITERAL, byte, byte + path.size());
            name->flags_ |= Flags::kReparserTransformedLiteral;
            name->text_ = path;
            member->Append(*name);
        } else {
            member->Append(*Name(path));
        }
        if (property.optional_) {
            member->Append(*Make(Kind::QUESTION_TOKEN, property.first_, property.last_));
        }
        if (auto* type = Object(i)) {
            member->Append(*type);
            if (type->last_ > member->last_) {
                member->last_ = type->last_;
                member->end_  = type->end_;
                while (i + 1 < tags_.size() && tags_[i + 1].first_ < type->last_) {
                    ++i;
                }
            }
        }
        if (!result) {
            result = Make(Kind::TYPE_LITERAL, property.first_, property.last_);
        }
        result->end_  = member->end_;
        result->last_ = member->last_;
        result->Append(*member);
    }
    if (result && array) {
        auto* wrapper = Make(Kind::ARRAY_TYPE, result->first_, result->last_);
        wrapper->Append(*result);
        return wrapper;
    }
    return result ? result : Type(parent.type_);
}

/**
 * @brief Turn a named typedef into a declaration before the annotated statement.
 * @param index Index of the typedef.
 * @return Arena-owned alias node.
 */
Node* Documentation::Alias(size_t index) {
    const auto& tag   = tags_[index];
    auto*       alias = Make(Kind::JSTYPE_ALIAS_DECLARATION, tag.first_, tag.last_);
    alias->flags_ |= Flags::kHasJsDoc;
    auto*      type = tag.kind_ == Strings::kDocCallback ? Callback(index) : Object(index);
    Node*      identifier;
    const auto limit = tag.type_.empty() ? 0
                                         : static_cast<size_t>(tag.type_.data() - source_.data()) +
                                               tag.type_.size();
    if (type && type->last_ && type->last_ < limit &&
        source_.substr(type->last_, limit - type->last_)
                .find_first_not_of(Strings::kDocWhitespace) != source_.npos) {
        identifier = Make(Kind::IDENTIFIER, type->last_, type->last_);
        identifier->flags_ |= Flags::kJsDoc | Flags::kNodeError;
        parser_.pending_error_ = true;
        parser_.errors_.push_back({1003, type->end_ - 1, type->end_, type->last_ - 1});
        while (alias->last_ < source_.size() &&
               Strings::kDocWhitespace.find(source_[alias->last_]) != source_.npos &&
               !source_.substr(alias->last_).starts_with(Strings::kDocEnd)) {
            ++alias->last_;
        }
        alias->end_ = Position(alias->last_);
    } else if (tag.name_.empty()) {
        const auto brace =
            static_cast<size_t>(tag.type_.data() - source_.data()) + tag.type_.size();
        alias->last_ = brace + 1;
        alias->end_  = Position(alias->last_);
        identifier   = Make(Kind::IDENTIFIER, alias->last_, alias->last_);
        identifier->flags_ |= Flags::kJsDoc | Flags::kNodeError;
        parser_.pending_error_ = true;
        parser_.errors_.push_back({1003, alias->end_ - 1, alias->end_, brace});
    } else {
        identifier =
            Name(tag.name_.ends_with('.') ? tag.name_.substr(0, tag.name_.size() - 1) : tag.name_);
    }
    if (!tag.name_.ends_with('.') && tag.name_.find('.') != tag.name_.npos) {
        identifier->flags_ |= Flags::kIdentifierIsInJsDocNamespace;
    }
    alias->Append(*identifier);
    auto first = index;
    while (first && tags_[first - 1].comment_ == tag.comment_ &&
           tags_[first - 1].kind_ == Strings::kDocTemplate) {
        --first;
    }
    auto end = index + 1;
    while (end < tags_.size() && tags_[end].comment_ == tag.comment_ &&
           tags_[end].kind_ == Strings::kDocTemplate) {
        ++end;
    }
    Templates(*alias, first, tag.type_.empty() ? index : end);
    if (type) {
        alias->Append(*type);
        if (type->last_ > alias->last_) {
            alias->last_ = type->last_;
            if (type->last_ < source_.size() && source_[type->last_] == '}' &&
                type->kind_ != Kind::TYPE_LITERAL) {
                ++alias->last_;
            }
            alias->end_ = Position(alias->last_);
        }
    }
    return Qualify(alias, tag.name_);
}

}
