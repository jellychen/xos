/**
 * @file sp-debugger-statement.cc
 * @brief Predictive DebuggerStatement recognizer generated from typescript.bnf.
 */

#include "sp-recognizer.h"
#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the DebuggerStatement production after checking its leading token.
 * @code
 * <DebuggerStatement> ::= "debugger" <Semi>
 * @endcode
 * @param parser Shared cursor, node arena and diagnostic sink.
 * @return Detached syntax subtree owned by the program.
 */
Node* Recognizer::DebuggerStatement(Parser& parser) {
    /*
     * Preserve the leading terminal's position before consuming it.
     */
    auto* node = parser.Begin(Kind::DEBUGGER_STATEMENT);
    ++parser.index_;

    parser.Semi();
    return parser.Finish(node);
}

}
