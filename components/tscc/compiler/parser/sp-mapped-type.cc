/**
 * @file sp-mapped-type.cc
 * @brief MappedType recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the MappedType production.
 * @code
 * <MappedType> ::= "{" "[" <TypeParameter> "in" <Type> "]" <OptionalMark> <Annotation> "}"
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::MappedType() {
    auto* node = Begin(K::MAPPED_TYPE);
    ++index_;
    if (At(K::PLUS_TOKEN) || At(K::MINUS_TOKEN)) {
        Add(node, Leaf());
        Expect(K::READONLY_KEYWORD);
    } else if (At(K::READONLY_KEYWORD)) {
        Add(node, Leaf());
    }
    Expect(K::OPEN_BRACKET_TOKEN);
    auto* parameter = Begin(K::TYPE_PARAMETER);
    Add(parameter, Name());
    Expect(K::IN_KEYWORD);
    Add(parameter, Type());
    Add(node, Finish(parameter));

    if (Take(K::AS_KEYWORD)) {
        Add(node, Type());
    }
    Expect(K::CLOSE_BRACKET_TOKEN);
    if (At(K::PLUS_TOKEN) || At(K::MINUS_TOKEN)) {
        Add(node, Leaf());
        Expect(K::QUESTION_TOKEN);
    } else {
        OptionalMark(node);
    }
    Annotation(node);
    OptionalSemi();
    while (!At(K::END_OF_FILE) && !At(K::CLOSE_BRACE_TOKEN)) {
        const auto before = index_;
        Add(node, Member(true));
        Progress(before);
    }
    Expect(K::CLOSE_BRACE_TOKEN);
    return Finish(node);
}

}
