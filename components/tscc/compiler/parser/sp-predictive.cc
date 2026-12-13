/**
 * @file sp-predictive.cc
 * @brief Predictive statement dispatch and BNF binding powers.
 */

#include "sp-parser.h"
#include "sp-recognizer.h"
#include "sp-logical-or.h"
#include "sp-logical-and.h"
#include "sp-bit-or.h"
#include "sp-bit-xor.h"
#include "sp-bit-and.h"
#include "sp-equality.h"
#include "sp-relational.h"
#include "sp-type-relation.h"
#include "sp-shift.h"
#include "sp-additive.h"
#include "sp-multiplicative.h"
#include "sp-power.h"

namespace XOS::TSCC {

/**
 * @brief Select the production by its unambiguous leading terminal.
 * @return Parsed statement or null if contextual lookahead is needed.
 */
Node* Parser::PredictiveStatement() {
    switch (Peek().kind_) {
    case K::SEMICOLON_TOKEN:  return Recognizer::EmptyStatement(*this);
    case K::IF_KEYWORD:       return Recognizer::IfStatement(*this);
    case K::DO_KEYWORD:       return Recognizer::DoStatement(*this);
    case K::WHILE_KEYWORD:    return Recognizer::WhileStatement(*this);
    case K::WITH_KEYWORD:     return Recognizer::WithStatement(*this);
    case K::THROW_KEYWORD:    return Recognizer::ThrowStatement(*this);
    case K::DEBUGGER_KEYWORD: return Recognizer::DebuggerStatement(*this);
    default:                  return nullptr;
    }
}

/**
 * @brief Read the precedence declared by the grammar in the active expression context.
 * @param operatorKind Reassembled operator kind.
 * @return Operator binding power or zero for a grammar boundary.
 */
int Parser::Precedence(K operatorKind) const {
    if (operatorKind == K::IN_KEYWORD && (flags_ & Flags::kDisallowIn)) {
        return 0;
    }

    if (Detail::LogicalOr(operatorKind)) {
        return 4;
    }
    if (Detail::LogicalAnd(operatorKind)) {
        return 5;
    }
    if (Detail::BitOr(operatorKind)) {
        return 6;
    }
    if (Detail::BitXor(operatorKind)) {
        return 7;
    }
    if (Detail::BitAnd(operatorKind)) {
        return 8;
    }
    if (Detail::Equality(operatorKind)) {
        return 9;
    }
    if (Detail::Relational(operatorKind)) {
        return 10;
    }
    if (Detail::TypeRelation(operatorKind)) {
        return 10;
    }
    if (Detail::Shift(operatorKind)) {
        return 11;
    }
    if (Detail::Additive(operatorKind)) {
        return 12;
    }
    if (Detail::Multiplicative(operatorKind)) {
        return 13;
    }
    if (Detail::Power(operatorKind)) {
        return 14;
    }
    return 0;
}

}
