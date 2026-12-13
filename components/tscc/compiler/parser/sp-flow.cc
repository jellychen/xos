/**
 * @file sp-flow.cc
 * @brief Syntactic control-flow and receiver facts for the completed tree.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

namespace {

using K = Kind;

/**
 * @brief Possible outcomes of a statement before resolving jumps at the enclosing boundary.
 */
enum Outcome : unsigned {
    /**
     * @brief The following statement is reachable.
     */
    NEXT = 1,

    /**
     * @brief Control may leave the function with a return.
     */
    RETURN = 2,

    /**
     * @brief Control may exit the nearest loop or switch.
     */
    BREAK = 4,

    /**
     * @brief Control may advance to the next loop iteration.
     */
    CONTINUE = 8,

    /**
     * @brief Control may enter an exception handler.
     */
    THROW = 16,
};

/**
 * @brief Identify statements with an executable effect even after an unconditional jump.
 * @param node Child of the current statement list.
 * @return True if the unreachable flag applies.
 */
bool Executable(const Node& node) {
    if (node.kind_ == K::VARIABLE_STATEMENT) {
        const auto* list = node.Children().back();
        if (list->flags_ & (Flags::kConst | Flags::kLet | Flags::kUsing)) {
            return true;
        }
        for (const auto* declaration : list->Children()) {
            if (declaration->has_initializer_) {
                return true;
            }
        }
        return false;
    }
    return (node.kind_ >= K::VARIABLE_STATEMENT && node.kind_ <= K::DEBUGGER_STATEMENT) ||
           node.kind_ == K::CLASS_DECLARATION || node.kind_ == K::MODULE_DECLARATION ||
           node.kind_ == K::ENUM_DECLARATION;
}

/**
 * @brief Resolve a label only within the body that declared it.
 * @param node Candidate use or containing subtree.
 * @param label Source spelling of the active label.
 * @param breaksOnly Restrict the search to exits from the labeled statement.
 * @return True for a matching break or continue.
 */
bool ReferencesLabel(const Node& node, std::string_view label, bool breaksOnly = false) {
    if ((node.flags_ & Flags::kUnreachable) && Executable(node)) {
        return false;
    }
    if (node.kind_ == K::LABELED_STATEMENT && node.Child(0) && node.Child(0)->text_ == label) {
        return false;
    }
    if (node.kind_ == K::BREAK_STATEMENT || node.kind_ == K::CONTINUE_STATEMENT) {
        return (!breaksOnly || node.kind_ == K::BREAK_STATEMENT) && node.Child(0) &&
               node.Child(0)->text_ == label;
    }
    if (node.kind_ == K::FUNCTION_DECLARATION || node.kind_ == K::FUNCTION_EXPRESSION ||
        node.kind_ == K::ARROW_FUNCTION) {
        return false;
    }
    for (const auto* child : node.Children()) {
        if (ReferencesLabel(*child, label, breaksOnly)) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Find a callable executed at a call site, ignoring grouping parentheses.
 * @param call Candidate call expression.
 * @return Immediately invoked function, or null for an indirect call.
 */
Node* ImmediateFunction(Node& call) {
    if (call.kind_ != K::CALL_EXPRESSION || call.Children().empty()) {
        return nullptr;
    }
    auto* target = call.Children().front();
    while (target->kind_ == K::PARENTHESIZED_EXPRESSION && !target->Children().empty()) {
        target = target->Children().front();
    }
    return target->kind_ == K::FUNCTION_EXPRESSION || target->kind_ == K::ARROW_FUNCTION ? target
                                                                                         : nullptr;
}

/**
 * @brief Propagate unreachable flow into nested statements but stop at callable scopes.
 * @param node Root of a dead statement or clause.
 */
void MarkUnreachable(Node& node) {
    if (Executable(node)) {
        node.flags_ |= Flags::kUnreachable;
    }
    if (auto* function = ImmediateFunction(node)) {
        function->flags_ &= ~(Flags::kHasImplicitReturn | Flags::kHasExplicitReturn);
        MarkUnreachable(*function->Children().back());
    }
    switch (node.kind_) {
    case K::MODULE_DECLARATION:
    case K::FUNCTION_DECLARATION:
    case K::FUNCTION_EXPRESSION:
    case K::ARROW_FUNCTION:
    case K::METHOD_DECLARATION:
    case K::CONSTRUCTOR:
    case K::GET_ACCESSOR:
    case K::SET_ACCESSOR:         return;
    default:                      break;
    }
    for (auto* child : node.Children()) {
        MarkUnreachable(*child);
    }
}

/**
 * @brief Find the nearest legal jump target without crossing a function boundary.
 * @param jump Break or continue statement.
 * @return True if an enclosing construct accepts the jump.
 */
bool HasJumpTarget(const Node& jump) {
    const auto* label = jump.Child(0);
    for (auto* parent = jump.Parent(); parent; parent = parent->Parent()) {
        switch (parent->kind_) {
        case K::ARROW_FUNCTION:
        case K::FUNCTION_EXPRESSION:
        case K::FUNCTION_DECLARATION:
        case K::METHOD_DECLARATION:
        case K::CONSTRUCTOR:
        case K::GET_ACCESSOR:
        case K::SET_ACCESSOR:         return false;
        case K::LABELED_STATEMENT:
            if (label && parent->Child(0)->text_ == label->text_) {
                return true;
            }
            break;
        case K::SWITCH_STATEMENT:
            if (jump.kind_ == K::BREAK_STATEMENT && !label) {
                return true;
            }
            break;
        case K::WHILE_STATEMENT:
        case K::DO_STATEMENT:
        case K::FOR_STATEMENT:
        case K::FOR_IN_STATEMENT:
        case K::FOR_OF_STATEMENT:
            if (!label) {
                return true;
            }
            break;
        default: break;
        }
    }
    return false;
}

/**
 * @brief Combine the possible exits of one statement, stopping at nested function boundaries.
 * @param node Statement, case clause or braced body.
 * @return Bit set of syntactically possible outcomes.
 */
unsigned Exits(Node& node) {
    const auto children = node.Children();
    switch (node.kind_) {
    case K::RETURN_STATEMENT:   return RETURN;
    case K::THROW_STATEMENT:    return THROW;
    case K::CONTINUE_STATEMENT: return HasJumpTarget(node) ? CONTINUE : NEXT;
    case K::BREAK_STATEMENT:    return HasJumpTarget(node) ? (children.empty() ? BREAK : 0u) : NEXT;
    case K::BLOCK:
    case K::MODULE_BLOCK:
    case K::SOURCE_FILE:
    case K::CASE_CLAUSE:
    case K::DEFAULT_CLAUSE:     {
        /*
         * Retain earlier exits. Only paths reaching the next statement can acquire new exits.
         */
        unsigned paths = NEXT;
        for (auto* child : children) {
            if (paths & NEXT) {
                paths = (paths & ~NEXT) | Exits(*child);
            } else {
                MarkUnreachable(*child);
            }
        }
        return paths;
    }
    case K::IF_STATEMENT: {
        const auto yes = Exits(*children[1]);
        const auto no  = children.size() > 2 ? Exits(*children[2]) : NEXT;
        if (children[0]->kind_ == K::TRUE_KEYWORD) {
            if (children.size() > 2) {
                MarkUnreachable(*children[2]);
            }
            return yes;
        }
        if (children[0]->kind_ == K::FALSE_KEYWORD) {
            MarkUnreachable(*children[1]);
            return no;
        }
        return yes | no;
    }
    case K::SWITCH_STATEMENT: {
        /*
         * An unmatched input reaches the exit if no default exists. Within the switch,
         * only the last clause can fall out without a break.
         */
        unsigned paths      = 0;
        bool     hasDefault = false;
        for (auto* clause : children.back()->Children()) {
            hasDefault |= clause->kind_ == K::DEFAULT_CLAUSE;
            paths = (paths & ~NEXT) | Exits(*clause);
        }
        if (!hasDefault || (paths & BREAK)) {
            paths |= NEXT;
        }
        return paths & ~BREAK;
    }
    case K::TRY_STATEMENT: {
        unsigned paths = Exits(*children.front());
        for (auto* clause : children.subspan(1)) {
            if (clause->kind_ == K::CATCH_CLAUSE) {
                paths = (paths & ~THROW) | Exits(*clause->Children().back());
            } else {
                const auto finalPaths = Exits(*clause);
                paths                 = (finalPaths & ~NEXT) | ((finalPaths & NEXT) ? paths : 0);
            }
        }
        return paths;
    }
    case K::WHILE_STATEMENT:
    case K::DO_STATEMENT:
    case K::FOR_STATEMENT:
    case K::FOR_IN_STATEMENT:
    case K::FOR_OF_STATEMENT: {
        if (node.never_enters_ ||
            (node.kind_ == K::WHILE_STATEMENT && children.front()->kind_ == K::FALSE_KEYWORD)) {
            MarkUnreachable(*children.back());
            return NEXT;
        }
        if (node.has_increment_ && children.size() >= 3) {
            auto* condition = children[children.size() - 3];
            auto* function  = ImmediateFunction(*condition);
            if (function && !function->Children().empty() &&
                function->Children().back()->kind_ == K::BLOCK &&
                Exits(*function->Children().back()) == THROW) {
                MarkUnreachable(*children[children.size() - 2]);
                MarkUnreachable(*children.back());
                return THROW;
            }
        }
        const bool post = node.kind_ == K::DO_STATEMENT;
        const auto body = Exits(*(post ? children.front() : children.back()));
        const bool forever =
            (node.kind_ == K::WHILE_STATEMENT && children.front()->kind_ == K::TRUE_KEYWORD) ||
            (post && children.back()->kind_ == K::TRUE_KEYWORD) ||
            (node.kind_ == K::FOR_STATEMENT && node.unconditional_);
        unsigned paths = body & (RETURN | THROW);
        if ((body & BREAK) || (!forever && (!post || (body & (NEXT | CONTINUE))))) {
            paths |= NEXT;
        }
        return paths;
    }
    case K::WITH_STATEMENT:    return Exits(*children.back());
    case K::LABELED_STATEMENT: {
        auto* label = children.front();
        auto  paths = Exits(*children.back());
        if (!ReferencesLabel(*children.back(), label->text_)) {
            label->flags_ |= Flags::kUnreachable;
        } else if (ReferencesLabel(*children.back(), label->text_, true)) {
            paths |= NEXT;
        }
        return paths;
    }
    default: return NEXT;
    }
}

/**
 * @brief Determine whether this node creates a callable scope.
 * @param kind Syntax category.
 * @return True for functions, methods and accessors with executable bodies.
 */
bool Callable(K kind) {
    switch (kind) {
    case K::FUNCTION_EXPRESSION:
    case K::FUNCTION_DECLARATION:
    case K::METHOD_DECLARATION:
    case K::GET_ACCESSOR:
    case K::SET_ACCESSOR:
    case K::CONSTRUCTOR:
    case K::ARROW_FUNCTION:       return true;
    default:                      return false;
    }
}

}

/**
 * @brief Propagate lexical receiver use and resolve return paths after parsing each body.
 * @param node Completed subtree with stable parent pointers.
 * @return True if the enclosing scope also observes this receiver reference.
 */
bool Parser::BindFlow(Node& node) {
    if (node.flags_ & Flags::kNodeError) {
        node.flags_ |= Flags::kSubtreeError;
    }
    if (node.kind_ == K::SOURCE_FILE) {
        ExportContext(&node, &node);
    } else if (node.kind_ == K::MODULE_DECLARATION) {
        const auto* body = node.Children().empty() ? nullptr : node.Children().back();
        ExportContext(&node, body && body->kind_ == K::MODULE_BLOCK ? body : nullptr);
    }
    const auto kind     = node.kind_;
    bool       receiver = kind == K::THIS_KEYWORD || kind == K::THIS_TYPE;
    for (auto* child : node.Children()) {
        receiver |= BindFlow(*child);
        node.flags_ |= child->flags_ & Flags::kSubtreeError;
    }

    if (Callable(kind)) {
        auto* body = node.Children().empty() ? nullptr : node.Children().back();
        if (kind == K::ARROW_FUNCTION && body && body->kind_ != K::BLOCK &&
            body->end_ > body->pos_) {
            node.flags_ |= Flags::kHasImplicitReturn;
        }
        if (body && body->kind_ == K::BLOCK && body->end_ > body->pos_) {
            const auto paths = Exits(*body);
            if (paths & (NEXT | BREAK | CONTINUE)) {
                node.flags_ |= Flags::kHasImplicitReturn;
                if (paths & RETURN) {
                    node.flags_ |= Flags::kHasExplicitReturn;
                }
            }
        }
        if (receiver) {
            node.flags_ |= Flags::kContainsThis;
        }
        return receiver && kind == K::ARROW_FUNCTION;
    }

    switch (kind) {
    case K::MODULE_BLOCK:
    case K::SOURCE_FILE:
    case K::CLASS_STATIC_BLOCK_DECLARATION:
        Exits(kind == K::CLASS_STATIC_BLOCK_DECLARATION ? *node.Children().back() : node);
        [[fallthrough]];
    case K::INTERFACE_DECLARATION:
        if (receiver) {
            node.flags_ |= Flags::kContainsThis;
        }
        return false;
    case K::PROPERTY_DECLARATION:
        if (!node.has_initializer_) {
            return receiver;
        }
        if (receiver) {
            node.flags_ |= Flags::kContainsThis;
        }
        return false;
    case K::METHOD_SIGNATURE:
    case K::CALL_SIGNATURE:
    case K::CONSTRUCT_SIGNATURE:
    case K::FUNCTION_TYPE:
    case K::CONSTRUCTOR_TYPE:
        if (receiver) {
            node.flags_ |= Flags::kContainsThis;
        }
        break;
    default: break;
    }
    return receiver;
}

/**
 * @brief Complete source-level flow facts once all scope boundaries are known.
 * @param root Parsed file before optimization.
 */
void Parser::Bind(Node& root) {
    root.flags_ |= binding_flags_;
    BindFlow(root);
}

}
