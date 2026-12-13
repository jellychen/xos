/**
 * @file sp-member-body.cc
 * @brief Callable member continuation.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Read type parameters, arguments, return annotation and an optional implementation.
 * @param node Callable member after its name or constructor keyword.
 */
void Parser::MemberBody(Node* node) {
    TypeParameters(node);

    /*
     * An exported class tail reserves await. Its methods inherit that context
     * only if the method itself is async.
     */
    const auto outer = flags_;
    flags_ &= ~(Flags::kAwaitContext | Flags::kYieldContext);
    for (const auto* child : node->Children()) {
        if (node->kind_ == K::METHOD_DECLARATION && child->kind_ == K::ASYNC_KEYWORD) {
            flags_ |= Flags::kAwaitContext;
        }
        if (child->kind_ == K::ASTERISK_TOKEN) {
            flags_ |= Flags::kYieldContext;
        }
    }

    const auto saved = parameter_flags_;
    parameter_flags_ = outer & Flags::kAwaitContext;
    Parameters(node);
    parameter_flags_ = saved;
    Annotation(node);
    if (At(K::OPEN_BRACE_TOKEN)) {
        if ((flags_ & (Flags::kAwaitContext | Flags::kYieldContext | Flags::kAmbient)) ==
            Flags::kAwaitContext) {
            binding_flags_ |= Flags::kHasAsyncFunctions;
        }
        FunctionBody(node);
    } else if (
        At(K::COMMA_TOKEN) && (lists_ & (1u << static_cast<unsigned>(List::PROPERTIES))) &&
        !class_members_ && (node->kind_ == K::GET_ACCESSOR || node->kind_ == K::SET_ACCESSOR)) {
        Error(1005);
        Add(node, Finish(Begin(K::BLOCK)));
    } else if (
        At(K::COMMA_TOKEN) && (node->kind_ == K::GET_ACCESSOR || node->kind_ == K::SET_ACCESSOR)) {
        ++index_;
    } else if (
        At(K::SEMICOLON_TOKEN) || At(K::END_OF_FILE) || At(K::CLOSE_BRACE_TOKEN) ||
        Peek().newline_) {
        Semi();
    } else {
        Error(
            (lists_ & (1u << static_cast<unsigned>(List::PROPERTIES))) && !class_members_ ? 1005
                                                                                          : 1144);
        Add(node, Finish(Begin(K::BLOCK)));
    }
    flags_ = outer;
}

}
