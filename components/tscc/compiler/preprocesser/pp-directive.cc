/**
 * @file pp-directive.cc
 * @brief Preprocessing directives, conditional evaluation and macro expansion.
 */

#include "pp-strings.h"

#include "pp-binary-operator.h"
#include "pp-depth-guard.h"
#include "pp-expression-scope.h"
#include "pp-unary-operator.h"

#include <cctype>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <sstream>

#include "pp-internal.h"
#include "pp-tokens.h"

namespace XOS::TSCC::PP {

/**
 * @brief Parses a macro definition and checks any previous definition for compatibility.
 *
 * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the active
 * operation determines which token fields are updated.
 * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
 * exhausted.
 */
int TPPContext::CPPdefine(TPpToken* ppToken) {
    ExpressionScope numberScope(
        parse_context_.expression_numbers_, !parse_context_.glslang_compatibility_);
    MacroSymbol mac;

    int token = ScanToken(ppToken);
    if (token != PP_ATOM_IDENTIFIER) {
        parse_context_.PpError(
            ppToken->loc_, Text::kMustBeFollowedByMacroName, Text::kDirectiveDefine, Text::kEmpty);
        return token;
    }

    if (ppToken->loc_.string_ >= 0) {
        parse_context_.ReservedPpErrorCheck(ppToken->loc_, ppToken->name_, Text::kDirectiveDefine);
    }

    const bool external = parse_context_.external_defines_.count(ppToken->name_) != 0;
    if (ppToken->loc_.string_ >= 0 && parse_context_.protected_defines_.count(ppToken->name_)) {
        parse_context_.PpError(
            ppToken->loc_,
            Text::kExternalMacroIsProtectedFromRedefinition,
            Text::kDirectiveDefine,
            Text::kStringFormat,
            ppToken->name_);
        while (token != '\n' && token != EndOfInput) {
            token = ScanToken(ppToken);
        }

        return token;
    }
    mac.external_ = ppToken->loc_.string_ < 0 && external;

    const int  defAtom   = atom_strings_.GetAddAtom(ppToken->name_);
    TSourceLoc defineLoc = ppToken->loc_;

    token = ScanToken(ppToken);
    if (token == '(' && !ppToken->space_) {
        mac.function_like_ = 1;
        do {
            token = ScanToken(ppToken);
            if (mac.args_.size() == 0 && token == ')') {
                break;
            }

            if (token != PP_ATOM_IDENTIFIER) {
                parse_context_.PpError(
                    ppToken->loc_, Text::kBadArgument, Text::kDirectiveDefine, Text::kEmpty);

                return token;
            }

            const int argAtom = atom_strings_.GetAddAtom(ppToken->name_);

            bool duplicate = false;
            for (size_t a = 0; a < mac.args_.size(); ++a) {
                if (mac.args_[a] == argAtom) {
                    parse_context_.PpError(
                        ppToken->loc_,
                        Text::kDuplicateMacroParameter,
                        Text::kDirectiveDefine,
                        Text::kEmpty);
                    duplicate = true;
                    break;
                }
            }

            if (!duplicate) {
                mac.args_.push_back(argAtom);
            }
            token = ScanToken(ppToken);
        } while (token == ',');
        if (token != ')') {
            parse_context_.PpError(
                ppToken->loc_, Text::kMissingParenthesis, Text::kDirectiveDefine, Text::kEmpty);

            return token;
        }

        token = ScanToken(ppToken);
    } else if (token != '\n' && token != EndOfInput && !ppToken->space_) {
        parse_context_.PpWarn(
            ppToken->loc_, Text::kMissingSpaceAfterMacroName, Text::kDirectiveDefine, Text::kEmpty);
        if (parse_context_.glslang_compatibility_) {
            return token;
        }
    }

    while (token != '\n' && token != EndOfInput) {
        mac.body_.PutToken(token, ppToken);
        token = ScanToken(ppToken);
        if (token != '\n' && ppToken->space_) {
            mac.body_.PutToken(' ', ppToken);
        }
    }

    MacroSymbol* existing = LookupMacroDef(defAtom);
    if (existing != nullptr) {
        if (!existing->undef_ && !existing->external_) {
            if (existing->function_like_ != mac.function_like_) {
                parse_context_.PpError(
                    defineLoc,
                    Text::kMacroRedefinedFunctionLikeVersusObjectLike,
                    Text::kDirectiveDefine,
                    atom_strings_.GetString(defAtom));
            } else if (existing->args_.size() != mac.args_.size()) {
                parse_context_.PpError(
                    defineLoc,
                    Text::kMacroRedefinedDifferentNumberOfArguments,
                    Text::kDirectiveDefine,
                    atom_strings_.GetString(defAtom));
            } else {
                if (existing->args_ != mac.args_) {
                    parse_context_.PpError(
                        defineLoc,
                        Text::kMacroRedefinedDifferentArgumentNames,
                        Text::kDirectiveDefine,
                        atom_strings_.GetString(defAtom));
                }

                existing->body_.Reset();
                mac.body_.Reset();
                int  newToken;
                bool firstToken = true;
                do {
                    int      oldToken;
                    TPpToken oldPpToken;
                    TPpToken newPpToken;
                    oldToken = existing->body_.GetToken(parse_context_, &oldPpToken);
                    newToken = mac.body_.GetToken(parse_context_, &newPpToken);

                    if (firstToken) {
                        newPpToken.space_ = oldPpToken.space_;
                        firstToken        = false;
                    }

                    if (oldToken != newToken || oldPpToken != newPpToken) {
                        parse_context_.PpError(
                            defineLoc,
                            Text::kMacroRedefinedDifferentSubstitutions,
                            Text::kDirectiveDefine,
                            atom_strings_.GetString(defAtom));
                        break;
                    }
                } while (newToken != EndOfInput);
            }
        }
        *existing = mac;
    } else {
        AddMacroDef(defAtom, mac);
    }

    return '\n';
}

/**
 * @brief Marks a named macro undefined and rejects trailing directive tokens.
 *
 * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the active
 * operation determines which token fields are updated.
 * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
 * exhausted.
 */
int TPPContext::CPPundef(TPpToken* ppToken) {
    int token = ScanToken(ppToken);
    if (token != PP_ATOM_IDENTIFIER) {
        parse_context_.PpError(
            ppToken->loc_, Text::kMustBeFollowedByMacroName, Text::kDirectiveUndef, Text::kEmpty);

        return token;
    }

    parse_context_.ReservedPpErrorCheck(ppToken->loc_, ppToken->name_, Text::kDirectiveUndef);

    if (parse_context_.protected_defines_.count(ppToken->name_)) {
        parse_context_.PpError(
            ppToken->loc_,
            Text::kExternalMacroIsProtectedFromUndefinition,
            Text::kDirectiveUndef,
            Text::kStringFormat,
            ppToken->name_);
    } else {
        MacroSymbol* macro = LookupMacroDef(atom_strings_.GetAtom(ppToken->name_), ppToken->name_);
        if (macro != nullptr) {
            macro->undef_ = 1;
        } else {
            const int atom = atom_strings_.GetAtom(ppToken->name_);
            if (atom == PP_ATOM_LINE_MACRO || atom == PP_ATOM_FILE_MACRO ||
                atom == PP_ATOM_VERSION_MACRO) {
                MacroSymbol removed;
                removed.undef_ = 1;
                AddMacroDef(atom, removed);
            }
        }
    }
    token = ScanToken(ppToken);
    if (token != '\n') {
        parse_context_.PpError(
            ppToken->loc_,
            Text::kCanOnlyBeFollowedByASingleMacro,
            Text::kDirectiveUndef,
            Text::kEmpty);
    }

    return token;
}

/**
 * @brief Skips an inactive conditional region to the matching branch or end directive.
 *
 * @param matchelse Whether a matching else or elif may end the skipped conditional region.
 * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the active
 * operation determines which token fields are updated.
 * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
 * exhausted.
 */
int TPPContext::CPPelse(int matchelse, TPpToken* ppToken) {
    in_else_skip_ = true;
    int depth     = 0;
    int token     = ScanToken(ppToken);

    while (token != EndOfInput) {
        if (token != '#') {
            while (token != '\n' && token != EndOfInput) {
                token = ScanToken(ppToken);
            }

            if (token == EndOfInput) {
                return token;
            }

            token = ScanToken(ppToken);
            continue;
        }

        if ((token = ScanToken(ppToken)) != PP_ATOM_IDENTIFIER) {
            continue;
        }

        int nextAtom = atom_strings_.GetAtom(ppToken->name_);
        if (nextAtom == PP_ATOM_IF || nextAtom == PP_ATOM_IFDEF || nextAtom == PP_ATOM_IFNDEF) {
            depth++;
            if (if_depth_ >= max_if_nesting_ - 1 || else_tracker_ >= max_if_nesting_ - 1) {
                parse_context_.PpError(
                    ppToken->loc_,
                    Text::kMaximumNestingDepthExceeded,
                    Text::kDirectiveIfIfdefIfndef,
                    Text::kEmpty);
                return EndOfInput;
            } else {
                if_depth_++;
                else_tracker_++;
            }
        } else if (nextAtom == PP_ATOM_ENDIF) {
            token                     = ExtraTokenCheck(nextAtom, ppToken, ScanToken(ppToken));
            else_seen_[else_tracker_] = false;
            --else_tracker_;
            if (depth == 0) {
                if (if_depth_ > 0) {
                    --if_depth_;
                }
                break;
            }
            --depth;
            --if_depth_;
        } else if (matchelse && depth == 0) {
            if (nextAtom == PP_ATOM_ELSE) {
                else_seen_[else_tracker_] = true;
                token                     = ExtraTokenCheck(nextAtom, ppToken, ScanToken(ppToken));

                break;
            } else if (nextAtom == PP_ATOM_ELIF) {
                if (else_seen_[else_tracker_]) {
                    parse_context_.PpError(
                        ppToken->loc_,
                        Text::kDirectiveElifAfterElse,
                        Text::kDirectiveElif,
                        Text::kEmpty);
                }

                if (if_depth_ > 0) {
                    --if_depth_;
                    else_seen_[else_tracker_] = false;
                    --else_tracker_;
                }
                in_else_skip_ = false;
                return CPPif(ppToken);
            }
        } else if (nextAtom == PP_ATOM_ELSE) {
            if (else_seen_[else_tracker_]) {
                parse_context_.PpError(
                    ppToken->loc_,
                    Text::kDirectiveElseAfterElse,
                    Text::kDirectiveElse,
                    Text::kEmpty);
            } else {
                else_seen_[else_tracker_] = true;
            }
            token = ExtraTokenCheck(nextAtom, ppToken, ScanToken(ppToken));
        } else if (nextAtom == PP_ATOM_ELIF) {
            if (else_seen_[else_tracker_]) {
                parse_context_.PpError(
                    ppToken->loc_,
                    Text::kDirectiveElifAfterElse,
                    Text::kDirectiveElif,
                    Text::kEmpty);
            }
        }
    }

    in_else_skip_ = false;
    return token;
}

/**
 * @brief Consumes and diagnoses unexpected tokens after a preprocessing directive.
 *
 * @param contextAtom Directive atom used to identify the diagnostic context.
 * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the active
 * operation determines which token fields are updated.
 * @param token Current token code; punctuation uses its character code and other tokens use PP_ATOM
 * values.
 * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
 * exhausted.
 */
int TPPContext::ExtraTokenCheck(int contextAtom, TPpToken* ppToken, int token) {
    if (token != '\n' && token != EndOfInput) {
        static const char* message = Text::kUnexpectedTokensFollowingDirective;

        const char* label;
        if (contextAtom == PP_ATOM_ELSE) {
            label = Text::kDirectiveElse;
        } else if (contextAtom == PP_ATOM_ELIF) {
            label = Text::kDirectiveElif;
        } else if (contextAtom == PP_ATOM_ENDIF) {
            label = Text::kDirectiveEndif;
        } else if (contextAtom == PP_ATOM_IF) {
            label = Text::kDirectiveIf;
        } else if (contextAtom == PP_ATOM_LINE) {
            label = Text::kDirectiveLine;
        } else {
            label = Text::kEmpty;
        }

        if (parse_context_.RelaxedErrors()) {
            parse_context_.PpWarn(ppToken->loc_, message, label, Text::kEmpty);
        } else {
            parse_context_.PpError(ppToken->loc_, message, label, Text::kEmpty);
        }

        while (token != '\n' && token != EndOfInput) {
            token = ScanToken(ppToken);
        }
    }

    return token;
}

/**
 * @brief Binary operator binding strengths, from lower to higher precedence.
 */
enum eval_prec {
    /**
     * @brief Lowest threshold accepted by the expression parser.
     */
    MIN_PRECEDENCE,

    /**
     * @brief Conditional-expression binding level retained from upstream.
     */
    COND,

    /**
     * @brief Logical OR precedence.
     */
    LOG_OR,

    /**
     * @brief Logical AND precedence.
     */
    LOG_AND,

    /**
     * @brief Bitwise OR precedence.
     */
    OR,

    /**
     * @brief Bitwise XOR precedence.
     */
    XOR,

    /**
     * @brief Bitwise AND precedence.
     */
    AND,

    /**
     * @brief Equality and inequality precedence.
     */
    EQUAL,

    /**
     * @brief Relational comparison precedence.
     */
    RELATION,

    /**
     * @brief Bit-shift precedence.
     */
    SHIFT,

    /**
     * @brief Addition and subtraction precedence.
     */
    ADD,

    /**
     * @brief Multiplication, division and remainder precedence.
     */
    MUL,

    /**
     * @brief Unary-operator precedence.
     */
    UNARY,

    /**
     * @brief Upper sentinel for the precedence range.
     */
    MAX_PRECEDENCE
};

namespace {

/**
 * @brief Evaluates logical OR for a preprocessing constant expression.
 *
 * @param a Left operand.
 * @param b Right operand.
 * @return Integer result of the operator; comparisons and logical operations yield zero or one.
 */
int OpLogor(int a, int b) {
    return a || b;
}

/**
 * @brief Evaluates logical AND for a preprocessing constant expression.
 *
 * @param a Left operand.
 * @param b Right operand.
 * @return Integer result of the operator; comparisons and logical operations yield zero or one.
 */
int OpLogand(int a, int b) {
    return a && b;
}

/**
 * @brief Evaluates bitwise OR for a preprocessing constant expression.
 *
 * @param a Left operand.
 * @param b Right operand.
 * @return Integer result of the operator; comparisons and logical operations yield zero or one.
 */
int OpOr(int a, int b) {
    return a | b;
}

/**
 * @brief Evaluates bitwise XOR for a preprocessing constant expression.
 *
 * @param a Left operand.
 * @param b Right operand.
 * @return Integer result of the operator; comparisons and logical operations yield zero or one.
 */
int OpXor(int a, int b) {
    return a ^ b;
}

/**
 * @brief Evaluates bitwise AND for a preprocessing constant expression.
 *
 * @param a Left operand.
 * @param b Right operand.
 * @return Integer result of the operator; comparisons and logical operations yield zero or one.
 */
int OpAnd(int a, int b) {
    return a & b;
}

/**
 * @brief Evaluates equality for a preprocessing constant expression.
 *
 * @param a Left operand.
 * @param b Right operand.
 * @return Integer result of the operator; comparisons and logical operations yield zero or one.
 */
int OpEq(int a, int b) {
    return a == b;
}

/**
 * @brief Evaluates inequality for a preprocessing constant expression.
 *
 * @param a Left operand.
 * @param b Right operand.
 * @return Integer result of the operator; comparisons and logical operations yield zero or one.
 */
int OpNe(int a, int b) {
    return a != b;
}

/**
 * @brief Evaluates greater-than-or-equal comparison for a preprocessing constant expression.
 *
 * @param a Left operand.
 * @param b Right operand.
 * @return Integer result of the operator; comparisons and logical operations yield zero or one.
 */
int OpGe(int a, int b) {
    return a >= b;
}

/**
 * @brief Evaluates less-than-or-equal comparison for a preprocessing constant expression.
 *
 * @param a Left operand.
 * @param b Right operand.
 * @return Integer result of the operator; comparisons and logical operations yield zero or one.
 */
int OpLe(int a, int b) {
    return a <= b;
}

/**
 * @brief Evaluates greater-than comparison for a preprocessing constant expression.
 *
 * @param a Left operand.
 * @param b Right operand.
 * @return Integer result of the operator; comparisons and logical operations yield zero or one.
 */
int OpGt(int a, int b) {
    return a > b;
}

/**
 * @brief Evaluates less-than comparison for a preprocessing constant expression.
 *
 * @param a Left operand.
 * @param b Right operand.
 * @return Integer result of the operator; comparisons and logical operations yield zero or one.
 */
int OpLt(int a, int b) {
    return a < b;
}

/**
 * @brief Evaluates left shift for a preprocessing constant expression.
 *
 * The shift count must be within the bit width of int, and operands must satisfy the C++
 * signed-shift requirements.
 *
 * @param a Left operand.
 * @param b Right operand.
 * @return Integer result of the operator; comparisons and logical operations yield zero or one.
 */
int OpShl(int a, int b) {
    return static_cast<int>(static_cast<unsigned>(a) << (static_cast<unsigned>(b) & 31u));
}

/**
 * @brief Evaluates right shift for a preprocessing constant expression.
 *
 * The shift count must be nonnegative and less than the bit width of int.
 *
 * @param a Left operand.
 * @param b Right operand.
 * @return Integer result of the operator; comparisons and logical operations yield zero or one.
 */
int OpShr(int a, int b) {
    return a >> (static_cast<unsigned>(b) & 31u);
}

/**
 * @brief Evaluates addition for a preprocessing constant expression.
 *
 * @param a Left operand.
 * @param b Right operand.
 * @return Integer result of the operator; comparisons and logical operations yield zero or one.
 */
int OpAdd(int a, int b) {
    return static_cast<int>(static_cast<unsigned>(a) + static_cast<unsigned>(b));
}

/**
 * @brief Evaluates subtraction for a preprocessing constant expression.
 *
 * @param a Left operand.
 * @param b Right operand.
 * @return Integer result of the operator; comparisons and logical operations yield zero or one.
 */
int OpSub(int a, int b) {
    return static_cast<int>(static_cast<unsigned>(a) - static_cast<unsigned>(b));
}

/**
 * @brief Evaluates multiplication for a preprocessing constant expression.
 *
 * @param a Left operand.
 * @param b Right operand.
 * @return Integer result of the operator; comparisons and logical operations yield zero or one.
 */
int OpMul(int a, int b) {
    return static_cast<int>(static_cast<unsigned>(a) * static_cast<unsigned>(b));
}

/**
 * @brief Evaluates integer division for a preprocessing constant expression.
 *
 * The divisor must be nonzero; the expression evaluator diagnoses division by zero before invoking
 * this helper.
 *
 * @param a Left operand.
 * @param b Right operand; must be nonzero for division or remainder.
 * @return Integer result; signed minimum divided by -1 is mapped to zero to avoid undefined
 * behavior.
 */
int OpDiv(int a, int b) {
    return a == INT_MIN && b == -1 ? 0 : a / b;
}

/**
 * @brief Evaluates integer remainder for a preprocessing constant expression.
 *
 * The divisor must be nonzero; the expression evaluator diagnoses division by zero before invoking
 * this helper.
 *
 * @param a Left operand.
 * @param b Right operand; must be nonzero for division or remainder.
 * @return Integer result; signed minimum divided by -1 is mapped to zero to avoid undefined
 * behavior.
 */
int OpMod(int a, int b) {
    return a == INT_MIN && b == -1 ? 0 : a % b;
}

/**
 * @brief Evaluates unary plus for a preprocessing constant expression.
 *
 * @param a Operand value.
 * @return Integer result of the operator; comparisons and logical operations yield zero or one.
 */
int OpPos(int a) {
    return a;
}

/**
 * @brief Evaluates unary negation for a preprocessing constant expression.
 *
 * @param a Operand value.
 * @return Integer result of the operator; comparisons and logical operations yield zero or one.
 */
int OpNeg(int a) {
    return a == INT_MIN ? INT_MIN : -a;
}

/**
 * @brief Evaluates bitwise complement for a preprocessing constant expression.
 *
 * @param a Operand value.
 * @return Integer result of the operator; comparisons and logical operations yield zero or one.
 */
int OpCmpl(int a) {
    return ~a;
}

/**
 * @brief Evaluates logical negation for a preprocessing constant expression.
 *
 * @param a Operand value.
 * @return Integer result of the operator; comparisons and logical operations yield zero or one.
 */
int OpNot(int a) {
    return !a;
}

/**
 * @brief Binary token-to-evaluator mapping ordered by the parser precedence table.
 */
TBinop binop[] = {
    {   PP_ATOM_OR,   LOG_OR,  OpLogor},
    {  PP_ATOM_AND,  LOG_AND, OpLogand},
    {          '|',       OR,     OpOr},
    {          '^',      XOR,    OpXor},
    {          '&',      AND,    OpAnd},
    {   PP_ATOM_EQ,    EQUAL,     OpEq},
    {   PP_ATOM_NE,    EQUAL,     OpNe},
    {          '>', RELATION,     OpGt},
    {   PP_ATOM_GE, RELATION,     OpGe},
    {          '<', RELATION,     OpLt},
    {   PP_ATOM_LE, RELATION,     OpLe},
    { PP_ATOM_LEFT,    SHIFT,    OpShl},
    {PP_ATOM_RIGHT,    SHIFT,    OpShr},
    {          '+',      ADD,    OpAdd},
    {          '-',      ADD,    OpSub},
    {          '*',      MUL,    OpMul},
    {          '/',      MUL,    OpDiv},
    {          '%',      MUL,    OpMod},
};

/**
 * @brief Unary token-to-evaluator mapping for conditional expression operands.
 */
TUnop unop[] = {
    {'+',  OpPos},
    {'-',  OpNeg},
    {'~', OpCmpl},
    {'!',  OpNot},
};

}

/**
 * @brief Counts elements in a fixed-size C++ array.
 *
 * @param A Array expression; passing a pointer produces an invalid count.
 * @return Compile-time number of array elements.
 */
#define NUM_ELEMENTS(A) (sizeof(A) / sizeof(A[0]))

/**
 * @brief Evaluates a conditional expression using the requested operator precedence.
 *
 * @param token Current token code; punctuation uses its character code and other tokens use PP_ATOM
 * values.
 * @param precedence Lowest binary-operator precedence accepted by this recursive evaluation step.
 * @param shortCircuit Whether this branch is parsed without evaluating its operators.
 * @param res Output integer expression value; consult err before using it after an error.
 * @param err Error flag set when expression parsing or evaluation encounters an error.
 * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the active
 * operation determines which token fields are updated.
 * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
 * exhausted.
 */
int TPPContext::Eval(
    int       token,
    int       precedence,
    bool      shortCircuit,
    int&      res,
    bool&     err,
    TPpToken* ppToken) {
    TSourceLoc loc = ppToken->loc_;

    /**
     * @brief Numeric replacement tokens can also be the left operand of a paste in #if or #line.
     */
    token = TokenPaste(token, *ppToken);
    if (token == PP_ATOM_IDENTIFIER) {
        if (strcmp(Text::kDefined, ppToken->name_) == 0) {
            if (!parse_context_.IsReadingHLSL() && !parse_context_.mesa_compatibility_ &&
                IsMacroInput()) {
                if (parse_context_.RelaxedErrors()) {
                    parse_context_.PpWarn(
                        ppToken->loc_,
                        Text::kNonportableWhenExpandedFromMacrosForPreprocessorExpression,
                        Text::kDefined,
                        Text::kEmpty);
                } else {
                    parse_context_.PpError(
                        ppToken->loc_,
                        Text::kCannotUseInPreprocessorExpressionWhenExpandedFrom,
                        Text::kDefined,
                        Text::kEmpty);
                }
            }
            bool needclose = 0;
            token          = ScanToken(ppToken);
            if (token == '(') {
                needclose = true;
                token     = ScanToken(ppToken);
            }

            if (token != PP_ATOM_IDENTIFIER) {
                parse_context_.PpError(
                    loc,
                    Text::kIncorrectDirectiveExpectedIdentifier,
                    Text::kPreprocessorEvaluation,
                    Text::kEmpty);
                err = true;
                res = 0;

                return token;
            }

            MacroSymbol* macro =
                LookupMacroDef(atom_strings_.GetAtom(ppToken->name_), ppToken->name_);
            res   = macro != nullptr ? !macro->undef_ : 0;
            token = ScanToken(ppToken);
            if (needclose) {
                if (token != ')') {
                    parse_context_.PpError(
                        loc,
                        Text::kExpectedCloseParen,
                        Text::kPreprocessorEvaluation,
                        Text::kEmpty);
                    err = true;
                    res = 0;

                    return token;
                }
                token = ScanToken(ppToken);
            }
        } else {
            token = TokenPaste(token, *ppToken);
            token = EvalToToken(token, shortCircuit, res, err, ppToken);
            return Eval(token, precedence, shortCircuit, res, err, ppToken);
        }
    } else if (token == PP_ATOM_CONST_INT) {
        res   = ppToken->ival_;
        token = ScanToken(ppToken);
    } else if (token == '(') {
        token = ScanToken(ppToken);
        token = Eval(token, MIN_PRECEDENCE, shortCircuit, res, err, ppToken);
        if (!err) {
            if (token != ')') {
                parse_context_.PpError(
                    loc, Text::kExpectedCloseParen, Text::kPreprocessorEvaluation, Text::kEmpty);
                err = true;
                res = 0;

                return token;
            }
            token = ScanToken(ppToken);
        }
    } else {
        int op = NUM_ELEMENTS(unop) - 1;
        for (; op >= 0; op--) {
            if (unop[op].token_ == token) {
                break;
            }
        }

        if (op >= 0) {
            token = ScanToken(ppToken);
            token = Eval(token, UNARY, shortCircuit, res, err, ppToken);
            res   = shortCircuit ? 0 : unop[op].op_(res);
        } else {
            parse_context_.PpError(
                loc, Text::kBadExpression, Text::kPreprocessorEvaluation, Text::kEmpty);
            err = true;
            res = 0;

            return token;
        }
    }

    token = EvalToToken(token, shortCircuit, res, err, ppToken);

    while (!err) {
        if (token == ')' || token == '\n') {
            break;
        }
        int op;
        for (op = NUM_ELEMENTS(binop) - 1; op >= 0; op--) {
            if (binop[op].token_ == token) {
                break;
            }
        }

        if (op < 0 || binop[op].precedence_ <= precedence) {
            break;
        }
        int leftSide = res;

        /**
         * @brief Only the right operand is skipped. Preserve the enclosing evaluation state so
         */

        /**
         * @brief a later lower-precedence operator can still evaluate its own right operand.
         */
        const bool skipRight = shortCircuit || (token == PP_ATOM_OR && leftSide != 0) ||
                               (token == PP_ATOM_AND && leftSide == 0);

        token = ScanToken(ppToken);
        token = Eval(token, binop[op].precedence_, skipRight, res, err, ppToken);
        if (shortCircuit && !parse_context_.mesa_compatibility_) {
            res = 0;
            continue;
        }

        if (binop[op].op_ == OpDiv || binop[op].op_ == OpMod) {
            if (res == 0) {
                parse_context_.PpError(
                    loc, Text::kDivisionBy0, Text::kPreprocessorEvaluation, Text::kEmpty);
                res = 1;
            }
        }
        res = binop[op].op_(leftSide, res);
    }

    return token;
}

/**
 * @brief Expands and evaluates one conditional-expression operand.
 *
 * @param token Current token code; punctuation uses its character code and other tokens use PP_ATOM
 * values.
 * @param shortCircuit Whether this branch is parsed without evaluating its operators.
 * @param res Output integer expression value; consult err before using it after an error.
 * @param err Error flag set when expression parsing or evaluation encounters an error.
 * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the active
 * operation determines which token fields are updated.
 * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
 * exhausted.
 */
int TPPContext::EvalToToken(int token, bool shortCircuit, int& res, bool& err, TPpToken* ppToken) {
    while (token == PP_ATOM_IDENTIFIER && strcmp(Text::kDefined, ppToken->name_) != 0) {
        switch (MacroExpand(ppToken, true, false)) {
        case MACRO_EXPAND_NOT_STARTED:
        case MACRO_EXPAND_ERROR:
            parse_context_.PpError(
                ppToken->loc_,
                Text::kCanTEvaluateExpression,
                Text::kPreprocessorEvaluation,
                Text::kEmpty);
            err = true;
            res = 0;
            break;
        case MACRO_EXPAND_STARTED: break;
        case MACRO_EXPAND_UNDEF:
            if (!shortCircuit && parse_context_.IsEsProfile()) {
                const char* message = Text::kUndefinedMacroInExpressionNotAllowedInEs;
                if (parse_context_.RelaxedErrors()) {
                    parse_context_.PpWarn(
                        ppToken->loc_, message, Text::kPreprocessorEvaluation, ppToken->name_);
                } else {
                    parse_context_.PpError(
                        ppToken->loc_, message, Text::kPreprocessorEvaluation, ppToken->name_);
                }
            }
            break;
        }
        token = ScanToken(ppToken);
        if (err) {
            break;
        }
    }

    return token;
}

/**
 * @brief Evaluates an if expression and enters or skips the corresponding conditional branch.
 *
 * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the active
 * operation determines which token fields are updated.
 * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
 * exhausted.
 */
int TPPContext::CPPif(TPpToken* ppToken) {
    ExpressionScope numberScope(
        parse_context_.expression_numbers_, !parse_context_.glslang_compatibility_);
    int token = ScanToken(ppToken);
    if (if_depth_ >= max_if_nesting_ - 1 || else_tracker_ >= max_if_nesting_ - 1) {
        parse_context_.PpError(
            ppToken->loc_, Text::kMaximumNestingDepthExceeded, Text::kDirectiveIf, Text::kEmpty);
        return EndOfInput;
    } else {
        else_tracker_++;
        if_depth_++;
    }
    int  res = 0;
    bool err = false;
    if (parse_context_.mesa_compatibility_ || parse_context_.glslang_compatibility_) {
        token = Eval(token, MIN_PRECEDENCE, false, res, err, ppToken);
    } else {
        PpInteger value;
        token = EvalInteger(token, 0, false, value, err, ppToken);
        res   = value.bits_ != 0;
    }
    token = ExtraTokenCheck(PP_ATOM_IF, ppToken, token);
    if (!res && !err) {
        token = CPPelse(1, ppToken);
    }

    return token;
}

/**
 * @brief Checks macro existence and enters or skips an ifdef or ifndef branch.
 *
 * @param defined Nonzero for ifdef; zero for the inverse ifndef test.
 * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the active
 * operation determines which token fields are updated.
 * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
 * exhausted.
 */
int TPPContext::CPPifdef(int defined, TPpToken* ppToken) {
    int token = ScanToken(ppToken);
    if (if_depth_ > max_if_nesting_ || else_tracker_ > max_if_nesting_) {
        parse_context_.PpError(
            ppToken->loc_, Text::kMaximumNestingDepthExceeded, Text::kDirectiveIfdef, Text::kEmpty);
        return EndOfInput;
    } else {
        else_tracker_++;
        if_depth_++;
    }

    if (token != PP_ATOM_IDENTIFIER) {
        if (defined) {
            parse_context_.PpError(
                ppToken->loc_,
                Text::kMustBeFollowedByMacroName,
                Text::kDirectiveIfdef,
                Text::kEmpty);
        } else {
            parse_context_.PpError(
                ppToken->loc_,
                Text::kMustBeFollowedByMacroName,
                Text::kDirectiveIfndef,
                Text::kEmpty);
        }
    } else {
        MacroSymbol* macro = LookupMacroDef(atom_strings_.GetAtom(ppToken->name_), ppToken->name_);
        token              = ScanToken(ppToken);
        if (token != '\n') {
            parse_context_.PpError(
                ppToken->loc_,
                Text::kUnexpectedTokensFollowingIfdefDirectiveExpectedANewline,
                Text::kDirectiveIfdef,
                Text::kEmpty);
            while (token != '\n' && token != EndOfInput) {
                token = ScanToken(ppToken);
            }
        }

        if (((macro != nullptr && !macro->undef_) ? 1 : 0) != defined) {
            token = CPPelse(1, ppToken);
        }
    }

    return token;
}

/**
 * @brief Parses an include directive and asks the host to resolve its contents.
 *
 * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the active
 * operation determines which token fields are updated.
 * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
 * exhausted.
 */
int TPPContext::CPPinclude(TPpToken* ppToken) {
    if (parse_context_.disable_includes_) {
        parse_context_.PpError(
            ppToken->loc_,
            Text::kIncludeDirectivesAreDisabledByConfiguration,
            Text::kDirectiveInclude,
            Text::kEmpty);
        int token = ScanToken(ppToken);
        while (token != '\n' && token != EndOfInput) {
            token = ScanToken(ppToken);
        }

        return token;
    }

    const TSourceLoc directiveLoc         = ppToken->loc_;
    bool             startWithLocalSearch = true;
    int              token;

    int ch = GetChar();
    while (ch == ' ' || ch == '\t') {
        ch = GetChar();
    }

    if (ch == '<') {
        startWithLocalSearch = false;
        token                = ScanHeaderName(ppToken, '>');
    } else if (ch == '"') {
        token = ScanHeaderName(ppToken, '"');
    } else {
        UngetChar();
        token = ScanToken(ppToken);
    }

    if (token != PP_ATOM_CONST_STRING) {
        parse_context_.PpError(
            directiveLoc,
            Text::kMustBeFollowedByAHeaderName,
            Text::kDirectiveInclude,
            Text::kEmpty);
        return token;
    }

    const std::string filename = ppToken->name_;

    token = ScanToken(ppToken);
    if (token != '\n') {
        if (token == EndOfInput) {
            parse_context_.PpError(
                ppToken->loc_,
                Text::kExpectedNewlineAfterHeaderName,
                Text::kDirectiveInclude,
                Text::kStringFormat,
                filename.c_str());
        } else {
            parse_context_.PpError(
                ppToken->loc_,
                Text::kExtraContentAfterHeaderName,
                Text::kDirectiveInclude,
                Text::kStringFormat,
                filename.c_str());
        }

        return token;
    }

    if (parse_context_.preprocess_only_ && include_stack_.empty() &&
        parse_context_.synthetic_newline_source_ >= 0 &&
        parse_context_.GetScanner()->Peek() == EndOfInput) {
        parse_context_.PpError(
            directiveLoc,
            Text::kExpectedNewlineAfterHeaderName,
            Text::kDirectiveInclude,
            Text::kStringFormat,
            filename.c_str());
        return token;
    }

    const char* including_file =
        include_stack_.empty() ? root_file_name_ : include_stack_.top()->header_name_.c_str();
    const auto                        depth = include_stack_.size() + 1;
    TShader::Includer::IncludeResult* res   = nullptr;
    if (startWithLocalSearch) {
        res = includer_.IncludeLocal(filename.c_str(), including_file, depth);
    }

    if (res == nullptr) {
        includer_.ReleaseInclude(res);
        res = includer_.IncludeSystem(filename.c_str(), including_file, depth);
    }

    if (res != nullptr && !res->header_name_.empty()) {
        if (res->header_data_ != nullptr && res->header_length_ > 0) {
            const bool         forNextLine = parse_context_.LineDirectiveShouldSetNextLine();
            std::ostringstream prologue;
            std::ostringstream epilogue;
            prologue << Text::kLinePrefix << forNextLine << Text::kSpace << Text::kQuote
                     << res->header_name_ << Text::kQuoteNewline;
            epilogue << (res->header_data_[res->header_length_ - 1] == '\n' ? Text::kEmpty
                                                                            : Text::kNewline)
                     << Text::kLinePrefix << directiveLoc.line_ + forNextLine << Text::kSpace
                     << directiveLoc.GetStringNameOrNum() << Text::kNewline;
            PushInput(new TokenizableIncludeFile(
                directiveLoc, prologue.str(), res, epilogue.str(), this));
            parse_context_.intermediate_.AddIncludeText(
                res->header_name_.c_str(), res->header_data_, res->header_length_);

            parse_context_.SetCurrentColumn(0);
        } else {
            includer_.ReleaseInclude(res);
        }
    } else {
        std::string message = res != nullptr ? std::string(res->header_data_, res->header_length_)
                                             : std::string(Text::kCouldNotProcessIncludeDirective);
        parse_context_.PpError(
            directiveLoc,
            message.c_str(),
            Text::kDirectiveInclude,
            Text::kForHeaderNameS,
            filename.c_str());
        includer_.ReleaseInclude(res);
    }

    return token;
}

/**
 * @brief Evaluates a line directive and updates logical source locations.
 *
 * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the active
 * operation determines which token fields are updated.
 * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
 * exhausted.
 */
int TPPContext::CPPline(TPpToken* ppToken) {
    const int       directiveSource = parse_context_.GetScanner()->GetLastValidSourceIndex();
    ExpressionScope numberScope(
        parse_context_.expression_numbers_, !parse_context_.glslang_compatibility_);
    int              token        = ScanToken(ppToken);
    const TSourceLoc directiveLoc = ppToken->loc_;
    if (token == '\n') {
        parse_context_.PpError(
            ppToken->loc_,
            Text::kMustByFollowedByAnIntegralLiteral,
            Text::kDirectiveLine,
            Text::kEmpty);
        return token;
    }

    int         lineRes    = 0;
    int         lineToken  = 0;
    bool        hasFile    = false;
    int         fileRes    = 0;
    const char* sourceName = nullptr;
    bool        lineErr    = false;
    bool        fileErr    = false;
    const bool  legacy_expression =
        parse_context_.mesa_compatibility_ || parse_context_.glslang_compatibility_;
    disable_escape_sequences_ = true;
    if (legacy_expression) {
        token = Eval(token, MIN_PRECEDENCE, false, lineRes, lineErr, ppToken);
    } else {
        PpInteger value;
        token = EvalInteger(token, 0, false, value, lineErr, ppToken);
        if (!lineErr && value.bits_ > INT_MAX) {
            parse_context_.PpError(
                directiveLoc, Text::kLineNumberOutOfRange, Text::kDirectiveLine, Text::kEmpty);
            lineErr = true;
        }
        lineRes = static_cast<int>(value.bits_);
    }
    disable_escape_sequences_ = false;
    if (!lineErr) {
        lineToken = lineRes;
        if (parse_context_.LineDirectiveShouldSetNextLine()) {
            if (token != '\n' && lineRes != INT_MIN) {
                --lineRes;
            }
        } else if (token == '\n') {
            if (lineRes == INT_MAX) {
                parse_context_.PpError(
                    directiveLoc, Text::kLineNumberOutOfRange, Text::kDirectiveLine, Text::kEmpty);
                lineErr = true;
            } else {
                ++lineRes;
            }
        }
        parse_context_.SetCurrentLine(lineRes, directiveSource);

        if (token != '\n') {
            if (token == PP_ATOM_CONST_STRING) {
                parse_context_.PpRequireExtensions(
                    directiveLoc,
                    1,
                    &E_GL_GOOGLE_cpp_style_line_directive,
                    Text::kFilenameBasedLine);

                sourceName = atom_strings_.GetString(atom_strings_.GetAddAtom(ppToken->name_));
                parse_context_.SetCurrentSourceName(sourceName, directiveSource);
                hasFile = true;
                token   = ScanToken(ppToken);
            } else {
                if (legacy_expression) {
                    token = Eval(token, MIN_PRECEDENCE, false, fileRes, fileErr, ppToken);
                } else {
                    PpInteger value;
                    token = EvalInteger(token, 0, false, value, fileErr, ppToken);
                    const int remaining =
                        parse_context_.GetScanner()->GetSourceCount() - 1 - directiveSource;
                    if (!fileErr && value.bits_ > static_cast<uint64_t>(INT_MAX - remaining)) {
                        parse_context_.PpError(
                            directiveLoc,
                            Text::kSourceNumberOutOfRange,
                            Text::kDirectiveLine,
                            Text::kEmpty);
                        fileErr = true;
                    }
                    fileRes = static_cast<int>(value.bits_);
                }

                if (!fileErr) {
                    parse_context_.SetCurrentString(fileRes, directiveSource);
                    hasFile = true;
                }
            }
        }
    }

    if (!fileErr && !lineErr) {
        parse_context_.NotifyLineDirective(
            directiveLoc.line_, lineToken, hasFile, fileRes, sourceName);
    }
    token = ExtraTokenCheck(PP_ATOM_LINE, ppToken, token);

    return token;
}

/**
 * @brief Collects an error-directive message and records a preprocessing error.
 *
 * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the active
 * operation determines which token fields are updated.
 * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
 * exhausted.
 */
int TPPContext::CPPerror(TPpToken* ppToken) {
    disable_escape_sequences_ = true;
    int token                 = ScanToken(ppToken);
    disable_escape_sequences_ = false;
    std::string message;
    TSourceLoc  loc = ppToken->loc_;

    while (token != '\n' && token != EndOfInput) {
        if (token == PP_ATOM_PP_NUMBER || token == PP_ATOM_CONST_INT16 ||
            token == PP_ATOM_CONST_UINT16 || token == PP_ATOM_CONST_INT ||
            token == PP_ATOM_CONST_UINT || token == PP_ATOM_CONST_INT64 ||
            token == PP_ATOM_CONST_UINT64 || token == PP_ATOM_CONST_FLOAT16 ||
            token == PP_ATOM_CONST_FLOAT || token == PP_ATOM_CONST_DOUBLE) {
            message.append(ppToken->name_);
        } else if (token == PP_ATOM_IDENTIFIER || token == PP_ATOM_CONST_STRING) {
            message.append(ppToken->name_);
        } else {
            message.append(atom_strings_.GetString(token));
        }
        message.append(Text::kSpace);
        token = ScanToken(ppToken);
    }
    parse_context_.NotifyErrorDirective(loc.line_, message.c_str());

    parse_context_.PpError(loc, message.c_str(), Text::kDirectiveError, Text::kEmpty);

    return '\n';
}

/**
 * @brief Collects pragma tokens and forwards the directive to the host.
 *
 * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the active
 * operation determines which token fields are updated.
 * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
 * exhausted.
 */
int TPPContext::CPPpragma(TPpToken* ppToken) {
    char             SrcStrName[2];
    TVector<TString> tokens;

    TSourceLoc loc   = ppToken->loc_;
    int        token = ScanToken(ppToken);
    while (token != '\n' && token != EndOfInput) {
        switch (token) {
        case PP_ATOM_BAD_TOKEN:
            if (parse_context_.glslang_compatibility_) {
                SrcStrName[0] = static_cast<char>(token);
                SrcStrName[1] = '\0';
                tokens.push_back(SrcStrName);
                break;
            }
            [[fallthrough]];
        case PP_ATOM_PP_NUMBER:
        case PP_ATOM_IDENTIFIER:
        case PP_ATOM_CONST_INT:
        case PP_ATOM_CONST_UINT:
        case PP_ATOM_CONST_INT64:
        case PP_ATOM_CONST_UINT64:
        case PP_ATOM_CONST_INT16:
        case PP_ATOM_CONST_UINT16:
        case PP_ATOM_CONST_FLOAT:
        case PP_ATOM_CONST_DOUBLE:
        case PP_ATOM_CONST_FLOAT16: tokens.push_back(ppToken->name_); break;
        default:
            SrcStrName[0] = (char)token;
            SrcStrName[1] = '\0';
            tokens.push_back(SrcStrName);
        }
        token = ScanToken(ppToken);
    }

    if (token == EndOfInput) {
        parse_context_.PpError(
            loc, Text::kDirectiveMustEndWithANewline, Text::kDirectivePragma, Text::kEmpty);
    } else {
        parse_context_.HandlePragma(loc, tokens);
    }

    return token;
}

/**
 * @brief Parses a language version directive and reports malformed or misplaced declarations.
 *
 * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the active
 * operation determines which token fields are updated.
 * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
 * exhausted.
 */
int TPPContext::CPPversion(TPpToken* ppToken) {
    int token = ScanToken(ppToken);

    if (error_on_version_ || version_seen_) {
        if (parse_context_.IsReadingHLSL()) {
            parse_context_.PpError(
                ppToken->loc_,
                Text::kInvalidPreprocessorCommand,
                Text::kDirectiveVersion,
                Text::kEmpty);
        } else {
            parse_context_.PpError(
                ppToken->loc_,
                Text::kMustOccurFirstInShader,
                Text::kDirectiveVersion,
                Text::kEmpty);
        }
    }
    version_seen_ = true;

    if (token == '\n') {
        parse_context_.PpError(
            ppToken->loc_,
            Text::kMustBeFollowedByVersionNumber,
            Text::kDirectiveVersion,
            Text::kEmpty);

        return token;
    }

    if (token != PP_ATOM_CONST_INT) {
        parse_context_.PpError(
            ppToken->loc_,
            Text::kMustBeFollowedByVersionNumber,
            Text::kDirectiveVersion,
            Text::kEmpty);
    }

    ppToken->ival_    = atoi(ppToken->name_);
    int versionNumber = ppToken->ival_;
    int line          = ppToken->loc_.line_;
    token             = ScanToken(ppToken);

    if (token == '\n') {
        parse_context_.NotifyVersion(line, versionNumber, nullptr);
        return token;
    } else {
        int profileAtom = atom_strings_.GetAtom(ppToken->name_);
        if (profileAtom != PP_ATOM_CORE && profileAtom != PP_ATOM_COMPATIBILITY &&
            profileAtom != PP_ATOM_ES) {
            parse_context_.PpError(
                ppToken->loc_,
                Text::kBadProfileNameUseEsCoreOrCompatibility,
                Text::kDirectiveVersion,
                Text::kEmpty);
        }
        parse_context_.NotifyVersion(line, versionNumber, ppToken->name_);
        token = ScanToken(ppToken);

        if (token == '\n') {
            return token;
        } else {
            parse_context_.PpError(
                ppToken->loc_,
                Text::kBadTokensFollowingProfileExpectedNewline,
                Text::kDirectiveVersion,
                Text::kEmpty);
        }
    }

    return token;
}

/**
 * @brief Parses an extension directive and updates its host-side behavior.
 *
 * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the active
 * operation determines which token fields are updated.
 * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
 * exhausted.
 */
int TPPContext::CPPextension(TPpToken* ppToken) {
    const TSourceLoc directiveLoc = ppToken->loc_;
    int              line         = directiveLoc.line_;
    int              token        = ScanToken(ppToken);
    char             extensionName[MaxTokenLength + 1];

    if (parse_context_.mesa_compatibility_) {
        std::string text = Text::kDirectiveExtension;
        while (token != '\n' && token != EndOfInput) {
            text += Text::kSpace;
            text += ppToken->name_[0] ? ppToken->name_ : atom_strings_.GetString(token);
            token = ScanToken(ppToken);
        }
        std::istringstream fields(text);
        std::string        marker, name, colon, behavior;
        if ((fields >> marker >> name >> colon >> behavior) && colon == Text::kColon) {
            parse_context_.extension_directives_.push_back(
                {name, behavior, directiveLoc.GetStringNameOrNum(false), directiveLoc.line_});
        }
        parse_context_.AlignOutput(line, ppToken->loc_.string_);
        parse_context_.Directive(text);
        return token;
    }

    if (token == '\n') {
        parse_context_.PpError(
            ppToken->loc_,
            Text::kExtensionNameNotSpecified,
            Text::kDirectiveExtension,
            Text::kEmpty);
        return token;
    }

    if (token != PP_ATOM_IDENTIFIER) {
        parse_context_.PpError(
            ppToken->loc_, Text::kExtensionNameExpected, Text::kDirectiveExtension, Text::kEmpty);
    }

    snprintf(extensionName, sizeof(extensionName), Text::kStringFormat, ppToken->name_);

    token = ScanToken(ppToken);
    if (token != ':') {
        parse_context_.PpError(
            ppToken->loc_,
            Text::kMissingAfterExtensionName,
            Text::kDirectiveExtension,
            Text::kEmpty);
        return token;
    }

    token = ScanToken(ppToken);
    if (token != PP_ATOM_IDENTIFIER) {
        parse_context_.PpError(
            ppToken->loc_,
            Text::kBehaviorForExtensionNotSpecified,
            Text::kDirectiveExtension,
            Text::kEmpty);
        return token;
    }

    parse_context_.UpdateExtensionBehavior(line, extensionName, ppToken->name_);
    parse_context_.NotifyExtensionDirective(directiveLoc, extensionName, ppToken->name_);

    token = ScanToken(ppToken);
    if (token == '\n') {
        return token;
    } else {
        parse_context_.PpError(
            ppToken->loc_,
            Text::kExtraTokensExpectedNewline,
            Text::kDirectiveExtension,
            Text::kEmpty);
    }

    return token;
}

/**
 * @brief Dispatches one directive after a number sign and consumes the rest of its line.
 *
 * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the active
 * operation determines which token fields are updated.
 * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
 * exhausted.
 */
int TPPContext::ReadCPPline(TPpToken* ppToken) {
    int token = ScanToken(ppToken);

    /**
     * @brief Even an empty directive counts as source before a later version directive.
     */
    if (ppToken->loc_.string_ >= 0 &&
        (token != PP_ATOM_IDENTIFIER || atom_strings_.GetAtom(ppToken->name_) != PP_ATOM_VERSION)) {
        error_on_version_ = true;
    }

    if (token == PP_ATOM_IDENTIFIER) {
        switch (atom_strings_.GetAtom(ppToken->name_)) {
        case PP_ATOM_DEFINE: token = CPPdefine(ppToken); break;
        case PP_ATOM_ELSE:
            if (else_seen_[else_tracker_]) {
                parse_context_.PpError(
                    ppToken->loc_,
                    Text::kDirectiveElseAfterElse,
                    Text::kDirectiveElse,
                    Text::kEmpty);
            }
            else_seen_[else_tracker_] = true;
            if (if_depth_ == 0 || (!include_conditional_depths_.empty() &&
                                   if_depth_ <= include_conditional_depths_.top().first)) {
                parse_context_.PpError(
                    ppToken->loc_, Text::kMismatchedStatements, Text::kDirectiveElse, Text::kEmpty);
            }
            token = ExtraTokenCheck(PP_ATOM_ELSE, ppToken, ScanToken(ppToken));
            token = CPPelse(0, ppToken);
            break;
        case PP_ATOM_ELIF:
            if (if_depth_ == 0 || (!include_conditional_depths_.empty() &&
                                   if_depth_ <= include_conditional_depths_.top().first)) {
                parse_context_.PpError(
                    ppToken->loc_, Text::kMismatchedStatements, Text::kDirectiveElif, Text::kEmpty);
            }

            if (else_seen_[else_tracker_]) {
                parse_context_.PpError(
                    ppToken->loc_,
                    Text::kDirectiveElifAfterElse,
                    Text::kDirectiveElif,
                    Text::kEmpty);
            }

            token = ScanToken(ppToken);
            while (token != '\n' && token != EndOfInput) {
                token = ScanToken(ppToken);
            }
            token = CPPelse(0, ppToken);
            break;
        case PP_ATOM_ENDIF:
            if (if_depth_ == 0 || (!include_conditional_depths_.empty() &&
                                   if_depth_ <= include_conditional_depths_.top().first)) {
                parse_context_.PpError(
                    ppToken->loc_,
                    Text::kMismatchedStatements,
                    Text::kDirectiveEndif,
                    Text::kEmpty);
            } else {
                else_seen_[else_tracker_] = false;
                --else_tracker_;
                --if_depth_;
            }
            token = ExtraTokenCheck(PP_ATOM_ENDIF, ppToken, ScanToken(ppToken));
            break;
        case PP_ATOM_IF:     token = CPPif(ppToken); break;
        case PP_ATOM_IFDEF:  token = CPPifdef(1, ppToken); break;
        case PP_ATOM_IFNDEF: token = CPPifdef(0, ppToken); break;
        case PP_ATOM_LINE:   token = CPPline(ppToken); break;
        case PP_ATOM_INCLUDE:
            if (!parse_context_.IsReadingHLSL()) {
                const std::array exts = {
                    E_GL_GOOGLE_include_directive, E_GL_ARB_shading_language_include};
                parse_context_.PpRequireExtensions(ppToken->loc_, exts, Text::kDirectiveInclude);
            }
            token = CPPinclude(ppToken);
            break;
        case PP_ATOM_PRAGMA:    token = CPPpragma(ppToken); break;
        case PP_ATOM_UNDEF:     token = CPPundef(ppToken); break;
        case PP_ATOM_ERROR:     token = CPPerror(ppToken); break;
        case PP_ATOM_VERSION:   token = CPPversion(ppToken); break;
        case PP_ATOM_EXTENSION: token = CPPextension(ppToken); break;
        default:
            parse_context_.PpError(
                ppToken->loc_, Text::kInvalidDirectiveLabel, Text::kHash, ppToken->name_);
            break;
        }
    } else if (token != '\n' && token != EndOfInput) {
        parse_context_.PpError(ppToken->loc_, Text::kInvalidDirective, Text::kHash, Text::kEmpty);
    }

    while (token != '\n' && token != EndOfInput) {
        token = ScanToken(ppToken);
    }

    return token;
}

/**
 * @brief Reads an include header name up to its closing delimiter.
 *
 * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the active
 * operation determines which token fields are updated.
 * @param delimit Closing quote or angle bracket that terminates the include header name.
 * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
 * exhausted.
 */
int TPPContext::ScanHeaderName(TPpToken* ppToken, char delimit) {
    bool tooLong = false;

    if (input_stack_.empty()) {
        return EndOfInput;
    }

    int len           = 0;
    ppToken->name_[0] = '\0';
    do {
        int ch = input_stack_.back()->Getch();

        if (ch == delimit) {
            ppToken->name_[len] = '\0';
            if (tooLong) {
                parse_context_.PpError(
                    ppToken->loc_, Text::kHeaderNameTooLong, Text::kEmpty, Text::kEmpty);
            }

            return PP_ATOM_CONST_STRING;
        } else if (ch == EndOfInput || ch == '\n') {
            return ch;
        }

        if (len < MaxTokenLength) {
            ppToken->name_[len++] = (char)ch;
        } else {
            tooLong = true;
        }
    } while (true);
}

/**
 * @brief Expands a macro argument into an independently owned token stream.
 *
 * The returned stream is released by the macro input that takes ownership of it. Diagnostics are
 * recorded in the host context.
 *
 * @param arg Borrowed argument token stream to prescan; its replay position is consumed.
 * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the active
 * operation determines which token fields are updated.
 * @param newLineOkay Whether macro argument scanning may consume newline tokens.
 * @return New token stream owned by the caller, or null if prescanning cannot complete.
 */
TPPContext::TokenStream*
TPPContext::PrescanMacroArg(TokenStream& arg, TPpToken* ppToken, bool newLineOkay) {
    /**
     * @brief A private marker separates the argument stream from its enclosing replacement input.
     */
    TokenStream* expandedArg = new TokenStream(true);
    PushInput(new TMarkerInput(this));
    PushTokenStreamInput(arg);
    int token;
    while ((token = ScanToken(ppToken)) != TMarkerInput::marker_ && token != EndOfInput) {
        token = TokenPaste(token, *ppToken);
        if (token == PP_ATOM_IDENTIFIER) {
            switch (MacroExpand(ppToken, false, newLineOkay)) {
            case MACRO_EXPAND_NOT_STARTED: break;
            case MACRO_EXPAND_ERROR:

                while ((token = ScanToken(ppToken)) != TMarkerInput::marker_ &&
                       token != EndOfInput) {
                }
                break;
            case MACRO_EXPAND_STARTED:
            case MACRO_EXPAND_UNDEF:   continue;
            }
        }

        if (token == TMarkerInput::marker_ || token == EndOfInput) {
            break;
        }
        expandedArg->PutToken(token, ppToken);
    }

    if (token != TMarkerInput::marker_) {
        delete expandedArg;
        expandedArg = nullptr;
    }

    return expandedArg;
}

/**
 * @brief Reads a macro replacement token and substitutes parameter streams as required.
 *
 * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the active
 * operation determines which token fields are updated.
 * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
 * exhausted.
 */
int TPPContext::TMacroInput::Scan(TPpToken* ppToken) {
    int token;
    do {
        token = mac_->body_.GetToken(pp_->parse_context_, ppToken);
    } while (token == ' ');

    bool pasting = false;
    if (postpaste_) {
        pasting    = true;
        postpaste_ = false;
    }

    if (prepaste_) {
        assert(token == PP_ATOM_PASTE);
        prepaste_  = false;
        postpaste_ = true;
    }

    if (mac_->body_.PeekUntokenizedPasting()) {
        prepaste_ = true;
        pasting   = true;
    }

    if (token == PP_ATOM_IDENTIFIER) {
        int i;
        for (i = (int)mac_->args_.size() - 1; i >= 0; i--) {
            if (strcmp(pp_->atom_strings_.GetString(mac_->args_[i]), ppToken->name_) == 0) {
                break;
            }
        }

        if (i >= 0) {
            TokenStream* arg      = expanded_args_[i];
            bool         expanded = !!arg && !pasting;

            if (arg == nullptr || (pasting && !pp_->parse_context_.IsReadingHLSL())) {
                arg = args_[i];
            }
            arg->Reset();
            if (pasting && arg->AtEnd()) {
                ppToken->Clear();
                ppToken->loc_ = pp_->parse_context_.GetCurrentLoc();
                return PP_ATOM_PLACEMARKER;
            }
            pp_->PushTokenStreamInput(*arg, prepaste_, expanded);

            return pp_->ScanToken(ppToken);
        }
    }

    if (token == EndOfInput) {
        mac_->busy_ = 0;
    }

    return token;
}

/**
 * @brief Emits one integer-zero token, then reports end of input.
 *
 * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the active
 * operation determines which token fields are updated.
 * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
 * exhausted.
 */
int TPPContext::TZeroInput::Scan(TPpToken* ppToken) {
    if (done_) {
        return EndOfInput;
    }

    ppToken->name_[0] = '0';
    ppToken->name_[1] = 0;
    ppToken->ival_    = 0;
    ppToken->space_   = false;
    done_             = true;

    return PP_ATOM_CONST_INT;
}

/**
 * @brief Expands a macro token, preserves recursion rules and enforces the nesting limit.
 *
 * A depth guard bounds recursive prescanning to max_macro_expand_depth_; exceeding the limit
 * records an error instead of recursing indefinitely.
 *
 * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the active
 * operation determines which token fields are updated.
 * @param expandUndef Whether an undefined identifier should expand to integer zero.
 * @param newLineOkay Whether macro argument scanning may consume newline tokens.
 * @return Expansion status distinguishing no match, expansion, undefined expansion and an error.
 */
MacroExpandResult TPPContext::MacroExpand(TPpToken* ppToken, bool expandUndef, bool newLineOkay) {
    ppToken->space_ = false;
    int macroAtom   = atom_strings_.GetAtom(ppToken->name_);

    if (macro_expand_depth_ >= max_macro_expand_depth_) {
        parse_context_.PpError(
            ppToken->loc_,
            Text::kMacroExpansionDepthLimitExceeded,
            Text::kMacroExpansion,
            Text::kStringFormat,
            ppToken->name_);
        return MACRO_EXPAND_NOT_STARTED;
    }

    /**
     * @brief Restore recursion depth on every return path, including argument-prescan errors.
     */
    DepthGuard guard(macro_expand_depth_);

    if (ppToken->fully_expanded_) {
        return MACRO_EXPAND_NOT_STARTED;
    }

    MacroSymbol* macro = LookupMacroDef(macroAtom, ppToken->name_);

    /**
     * @brief Explicit desktop redefinitions or removals override special builtin expansion.
     */
    switch (macro ? 0 : macroAtom) {
    case PP_ATOM_LINE_MACRO:

        if (ppToken->ival_ == 0) {
            ppToken->ival_ = ppToken->loc_.line_;
        }
        snprintf(ppToken->name_, sizeof(ppToken->name_), Text::kDecimalFormat, ppToken->ival_);
        UngetToken(PP_ATOM_CONST_INT, ppToken);
        return MACRO_EXPAND_STARTED;

    case PP_ATOM_FILE_MACRO: {
        if (ppToken->loc_.name_) {
            parse_context_.PpRequireExtensions(
                ppToken->loc_, 1, &E_GL_GOOGLE_cpp_style_line_directive, Text::kFilenameBasedFile);
        }
        ppToken->ival_ = ppToken->loc_.string_;
        snprintf(
            ppToken->name_,
            sizeof(ppToken->name_),
            Text::kStringFormat,
            ppToken->loc_.GetStringNameOrNum().c_str());
        UngetToken(PP_ATOM_CONST_INT, ppToken);
        return MACRO_EXPAND_STARTED;
    }

    case PP_ATOM_VERSION_MACRO:
        ppToken->ival_ = parse_context_.version_;
        snprintf(ppToken->name_, sizeof(ppToken->name_), Text::kDecimalFormat, ppToken->ival_);
        UngetToken(PP_ATOM_CONST_INT, ppToken);
        return MACRO_EXPAND_STARTED;

    default: break;
    }

    if (macro != nullptr && macro->busy_) {
        ppToken->fully_expanded_ = true;
        return MACRO_EXPAND_NOT_STARTED;
    }

    if ((macro == nullptr || macro->undef_) && !expandUndef) {
        return MACRO_EXPAND_NOT_STARTED;
    }

    if ((macro == nullptr || macro->undef_) && expandUndef) {
        PushInput(new TZeroInput(this));
        return MACRO_EXPAND_UNDEF;
    }

    TMacroInput* in = new TMacroInput(this);

    TSourceLoc loc = ppToken->loc_;
    in->mac_       = macro;
    if (macro->function_like_) {
        TPpToken parenToken;
        int      token = ScanToken(&parenToken);
        if (newLineOkay) {
            while (token == '\n') {
                token = ScanToken(&parenToken);
            }
        }

        if (token != '(') {
            UngetToken(token, &parenToken);
            delete in;
            return MACRO_EXPAND_NOT_STARTED;
        }
        in->args_.resize(in->mac_->args_.size());
        for (size_t i = 0; i < in->mac_->args_.size(); i++) {
            in->args_[i] = new TokenStream(true);
        }
        in->expanded_args_.resize(in->mac_->args_.size());
        for (size_t i = 0; i < in->mac_->args_.size(); i++) {
            in->expanded_args_[i] = nullptr;
        }
        size_t arg            = 0;
        bool   token_recorded = false;
        do {
            TVector<char> nestStack;
            while (true) {
                token = ScanToken(ppToken);
                if (token == EndOfInput || token == TMarkerInput::marker_) {
                    parse_context_.PpError(
                        loc,
                        Text::kEndOfInputInMacro,
                        Text::kMacroExpansion,
                        atom_strings_.GetString(macroAtom));
                    delete in;
                    return MACRO_EXPAND_ERROR;
                }

                if (token == '\n') {
                    if (!newLineOkay) {
                        parse_context_.PpError(
                            loc,
                            Text::kEndOfLineInMacroSubstitution,
                            Text::kMacroExpansion,
                            atom_strings_.GetString(macroAtom));
                        delete in;
                        return MACRO_EXPAND_ERROR;
                    }
                    continue;
                }

                if (token == '#') {
                    parse_context_.PpError(
                        ppToken->loc_,
                        Text::kUnexpectedHash,
                        Text::kMacroExpansion,
                        atom_strings_.GetString(macroAtom));
                    delete in;
                    return MACRO_EXPAND_ERROR;
                }

                if (in->mac_->args_.size() == 0 && token != ')') {
                    break;
                }

                if (nestStack.size() == 0 && (token == ',' || token == ')')) {
                    break;
                }

                if (token == '(') {
                    nestStack.push_back(')');
                } else if (token == '{' && parse_context_.IsReadingHLSL()) {
                    nestStack.push_back('}');
                } else if (nestStack.size() > 0 && token == nestStack.back()) {
                    nestStack.pop_back();
                }

                const int builtinAtom = atom_strings_.GetAtom(ppToken->name_);
                if (builtinAtom == PP_ATOM_LINE_MACRO) {
                    ppToken->ival_ = parse_context_.GetCurrentLoc().line_;
                }

                if (parse_context_.mesa_compatibility_ && token == PP_ATOM_IDENTIFIER &&
                    (builtinAtom == PP_ATOM_LINE_MACRO || builtinAtom == PP_ATOM_FILE_MACRO ||
                     builtinAtom == PP_ATOM_VERSION_MACRO)) {
                    ppToken->ival_ =
                        builtinAtom == PP_ATOM_LINE_MACRO   ? parse_context_.GetCurrentLoc().line_
                        : builtinAtom == PP_ATOM_FILE_MACRO ? parse_context_.GetCurrentLoc().string_
                                                            : parse_context_.version_;
                    snprintf(
                        ppToken->name_,
                        sizeof(ppToken->name_),
                        Text::kDecimalFormat,
                        ppToken->ival_);
                    token = PP_ATOM_CONST_INT;
                }

                /*
                 * A nested invocation prescans fresh identifiers. Keep an active
                 * recursive name inhibited if its replacement stream ends during collection.
                 */
                if (parse_context_.glslang_compatibility_ && token == PP_ATOM_IDENTIFIER &&
                    ppToken->fully_expanded_) {
                    const auto* active_macro = LookupMacroDef(builtinAtom);
                    ppToken->fully_expanded_ = active_macro != nullptr && active_macro->busy_;
                }
                in->args_[arg]->PutToken(token, ppToken);
                token_recorded = true;
            }

            if (token == ')') {
                if (parse_context_.glslang_compatibility_ && in->mac_->args_.size() == 1 &&
                    !token_recorded) {
                    break;
                }
                arg++;
                break;
            }
            arg++;
        } while (arg < in->mac_->args_.size());

        if (arg < in->mac_->args_.size()) {
            parse_context_.PpError(
                loc,
                Text::kTooFewArgsInMacro,
                Text::kMacroExpansion,
                atom_strings_.GetString(macroAtom));
        } else if (token != ')') {
            int depth = 0;
            while (token != EndOfInput && (depth > 0 || token != ')')) {
                if (token == ')' || token == '}') {
                    depth--;
                }
                token = ScanToken(ppToken);
                if (token == '(' || token == '{') {
                    depth++;
                }
            }

            if (token == EndOfInput) {
                parse_context_.PpError(
                    loc,
                    Text::kEndOfInputInMacro,
                    Text::kMacroExpansion,
                    atom_strings_.GetString(macroAtom));
                delete in;
                return MACRO_EXPAND_ERROR;
            }
            parse_context_.PpError(
                loc,
                Text::kTooManyArgsInMacro,
                Text::kMacroExpansion,
                atom_strings_.GetString(macroAtom));
        }

        for (size_t i = 0; i < in->mac_->args_.size(); i++) {
            in->expanded_args_[i] = PrescanMacroArg(*in->args_[i], ppToken, newLineOkay);
        }
    }

    PushInput(in);
    macro->busy_ = 1;
    macro->body_.Reset();

    return MACRO_EXPAND_STARTED;
}

}
