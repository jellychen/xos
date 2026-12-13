/**
 * @file sp-function-body.cc
 * @brief FunctionBody recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief A braced body starts here. The enclosing signature handles bodyless declarations.
 * @code
 * <FunctionBody> ::= <Block>
 *     | <Semi>
 * @endcode
 * @param owner Enclosing node.
 */
void Parser::FunctionBody(Node* owner) {
    Add(owner, Block());
}

}
