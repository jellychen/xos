/**
 * @file sp-doc-import.cc
 * @brief JavaScript documentation import declarations.
 */

#include "sp-documentation.h"
#include "../compiler-strings.h"

namespace XOS::TSCC {

/**
 * @brief Reuse the import grammar with a new cursor inside an import tag.
 * @param tag Source range starting at the tag marker.
 * @return Detached declaration with reparsed clause and module children.
 */
Node* Documentation::Import(const DocTag& tag) {
    auto first = tag.first_ + tag.kind_.size() + 1;
    while (first < tag.last_ && (source_[first] == ' ' || source_[first] == '\t')) {
        ++first;
    }
    auto tokens         = Tokens(source_.substr(first, tag.last_ - first));
    tokens.front().pos_ = tokens.front().start_;
    std::pmr::vector<Diagnostic> diagnostics(&pool_);
    Parser                       nested(tokens, parser_.arena_, diagnostics);
    nested.flags_     = Flags::kJavaScriptFile | Flags::kJsDoc;
    auto* declaration = Make(Kind::JSIMPORT_DECLARATION, tag.first_, tag.last_);
    nested.ImportBody(declaration);
    if (!nested.At(Kind::END_OF_FILE) && !nested.At(Kind::WITH_KEYWORD) &&
        !nested.At(Kind::ASSERT_KEYWORD)) {
        const auto end = source_.find(Strings::kDocEnd, tag.last_);
        if (end != source_.npos) {
            declaration->end_  = Position(end);
            declaration->last_ = end;
        }
    }
    if (declaration->Children().size() == 1 &&
        declaration->Child(0)->kind_ == Kind::IMPORT_CLAUSE) {
        declaration->Append(*nested.Missing(1141));
    }
    nested.OptionalAttributes(declaration);
    for (auto* child : declaration->Children()) {
        child->flags_ |= Flags::kReparsed;
    }
    return declaration;
}

}
