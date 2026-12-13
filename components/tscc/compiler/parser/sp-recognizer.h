/**
 * @file sp-recognizer.h
 * @brief Generated statement recognizers with disjoint prefixes.
 */

#ifndef TSCC_PARSER_SP_RECOGNIZER_H
#define TSCC_PARSER_SP_RECOGNIZER_H

#include "../ast/ir-node.h"

namespace XOS::TSCC {

class Parser;

/**
 * @brief Stateless grammar recognizers using the calling parser's cursor and node arena.
 */
class Recognizer {
public:

    /**
     * @brief Recognize the EmptyStatement production after checking its leading token.
     * @code
     * <EmptyStatement> ::= ";"
     * @endcode
     * @param parser Shared cursor, node arena and diagnostic sink.
     * @return Detached syntax subtree owned by the program.
     */
    static Node* EmptyStatement(Parser& parser);

    /**
     * @brief Recognize the IfStatement production after checking its leading token.
     * @code
     * <IfStatement> ::= "if" "(" <Expression> ")" <Statement> <Else>
     * @endcode
     * @param parser Shared cursor, node arena and diagnostic sink.
     * @return Detached syntax subtree owned by the program.
     */
    static Node* IfStatement(Parser& parser);

    /**
     * @brief Recognize the DoStatement production after checking its leading token.
     * @code
     * <DoStatement> ::= "do" <Statement> "while" "(" <Expression> ")" <OptionalSemi>
     * @endcode
     * @param parser Shared cursor, node arena and diagnostic sink.
     * @return Detached syntax subtree owned by the program.
     */
    static Node* DoStatement(Parser& parser);

    /**
     * @brief Recognize the WhileStatement production after checking its leading token.
     * @code
     * <WhileStatement> ::= "while" "(" <Expression> ")" <Statement>
     * @endcode
     * @param parser Shared cursor, node arena and diagnostic sink.
     * @return Detached syntax subtree owned by the program.
     */
    static Node* WhileStatement(Parser& parser);

    /**
     * @brief Recognize the WithStatement production after checking its leading token.
     * @code
     * <WithStatement> ::= "with" "(" <Expression> ")" <Statement>
     * @endcode
     * @param parser Shared cursor, node arena and diagnostic sink.
     * @return Detached syntax subtree owned by the program.
     */
    static Node* WithStatement(Parser& parser);

    /**
     * @brief Recognize the ThrowStatement production after checking its leading token.
     * @code
     * <ThrowStatement> ::= "throw" <Expression> <Semi>
     * @endcode
     * @param parser Shared cursor, node arena and diagnostic sink.
     * @return Detached syntax subtree owned by the program.
     */
    static Node* ThrowStatement(Parser& parser);

    /**
     * @brief Recognize the DebuggerStatement production after checking its leading token.
     * @code
     * <DebuggerStatement> ::= "debugger" <Semi>
     * @endcode
     * @param parser Shared cursor, node arena and diagnostic sink.
     * @return Detached syntax subtree owned by the program.
     */
    static Node* DebuggerStatement(Parser& parser);
};

}

#endif
