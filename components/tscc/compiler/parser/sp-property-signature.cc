/**
 * @file sp-property-signature.cc
 * @brief PropertySignature recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief The member name is attached. Read its annotation and the remaining field syntax.
 * @code
 * <PropertySignature> ::= <Modifiers> <Name> <OptionalMark> <Annotation> <Default> <MemberEnd>
 * @endcode
 * @param node Owner of the children in source order.
 * @return Arena-owned subtree.
 */
Node* Parser::PropertySignature(Node* node) {
    Annotation(node);
    Default(node);
    MemberEnd();
    return Finish(node);
}

}
