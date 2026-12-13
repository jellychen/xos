/**
 * @file sp-function.cc
 * @brief Function recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Apply callable context to the parameters and implementation.
 * @param node Owner of the children in source order.
 */
void Parser::Function(Node* node) {
    if (At(K::ASTERISK_TOKEN)) {
        Add(node, Leaf());
    }
    if (!At(K::OPEN_PAREN_TOKEN) && !At(K::LESS_THAN_TOKEN)) {
        const auto context = flags_;
        if (node->kind_ == K::FUNCTION_EXPRESSION) {
            for (const auto* modifier : node->Children()) {
                if (modifier->kind_ == K::ASTERISK_TOKEN) {
                    flags_ |= Flags::kYieldContext;
                } else if (modifier->kind_ == K::ASYNC_KEYWORD) {
                    flags_ |= Flags::kAwaitContext;
                }
            }
        }
        Add(node,
            Peek().kind_ >= K::BREAK_KEYWORD && Peek().kind_ < K::IMPLEMENTS_KEYWORD ? Missing(1359)
                                                                                     : Name());
        flags_ = context;
    } else if (node->kind_ == K::FUNCTION_DECLARATION) {
        bool anonymous = false;
        for (const auto* modifier : node->Children()) {
            anonymous |= modifier->kind_ == K::DEFAULT_KEYWORD;
        }
        if (!anonymous) {
            Add(node, Missing(1003));
        }
    }
    TypeParameters(node);

    /*
     * Await is contextual inside an async function, including its parameter list.
     */
    const unsigned outer = flags_;
    flags_ &= ~(Flags::kAwaitContext | Flags::kYieldContext);
    for (const auto* modifier : node->Children()) {
        if (modifier->kind_ == K::ASTERISK_TOKEN) {
            flags_ |= Flags::kYieldContext;
        }
        if (modifier->kind_ == K::ASYNC_KEYWORD) {
            flags_ |= Flags::kAwaitContext;
        }
    }
    if ((flags_ & (Flags::kAwaitContext | Flags::kYieldContext | Flags::kAmbient)) ==
        Flags::kAwaitContext) {
        binding_flags_ |= Flags::kHasAsyncFunctions;
    }
    const auto saved = parameter_flags_;
    parameter_flags_ = outer & Flags::kAwaitContext;
    Parameters(node);
    parameter_flags_ = saved;
    const auto body  = flags_;
    flags_           = outer;
    for (const auto* modifier : node->Children()) {
        if (modifier->kind_ == K::EXPORT_KEYWORD) {
            flags_ |= Flags::kAwaitContext;
            break;
        }
    }
    Annotation(node);
    flags_ = body;
    if (At(K::OPEN_BRACE_TOKEN)) {
        FunctionBody(node);
    } else if (At(K::UNKNOWN)) {
        CheckToken();
        pending_error_ = true;
        Add(node, Finish(Begin(K::BLOCK)));
    } else if (
        At(K::SEMICOLON_TOKEN) || At(K::END_OF_FILE) || At(K::CLOSE_BRACE_TOKEN) ||
        Peek().newline_) {
        Semi();
    } else {
        Error(1144);
        Add(node, Finish(Begin(K::BLOCK)));
    }
    flags_ = outer;
}

}
