/**
 * @file pp-expression.cc
 * @brief Strict GLSL integer expression parsing with host-width signedness and short circuiting.
 */

#include "pp-strings.h"

#include "pp-internal.h"
#include "pp-depth-guard.h"
#include "pp-integer.h"

#include <cerrno>
#include <cctype>
#include <climits>
#include <cstdlib>
#include <limits>

namespace XOS::TSCC::PP {

namespace {
/**
 * @brief Finds a binary operator's binding strength, in ascending precedence order.
 * @param token Preprocessing token code, including single-character punctuation.
 * @return Binding strength from 1 to 10, or zero for a non-binary token.
 */
int PrecedenceOf(int token) {
    switch (token) {
    case PP_ATOM_OR:    return 1;
    case PP_ATOM_AND:   return 2;
    case '|':           return 3;
    case '^':           return 4;
    case '&':           return 5;
    case PP_ATOM_EQ:
    case PP_ATOM_NE:    return 6;
    case '<':
    case '>':
    case PP_ATOM_LE:
    case PP_ATOM_GE:    return 7;
    case PP_ATOM_LEFT:
    case PP_ATOM_RIGHT: return 8;
    case '+':
    case '-':           return 9;
    case '*':
    case '/':
    case '%':           return 10;
    default:            return 0;
    }
}

/**
 * @brief Parses a complete integer spelling without narrowing to a shader integer type.
 * @param spelling Non-null NUL-terminated decimal, octal or hexadecimal integer spelling.
 * @param value Output integer; unchanged if the spelling or suffix is invalid or overflows.
 * @return True when the complete spelling is a host-width preprocessing integer.
 */
bool ParseInteger(const char* spelling, PpInteger& value) {
    if (!spelling[0] || spelling[0] == '+' || spelling[0] == '-') {
        return false;
    }
    char* end           = nullptr;
    errno               = 0;
    const uint64_t bits = std::strtoull(spelling, &end, 0);
    if (end == spelling || errno == ERANGE) {
        return false;
    }
    bool        isUnsigned = false;
    int         longCount  = 0;
    char        longCase   = 0;
    std::string suffix(end);
    std::string lower = suffix;
    for (char& ch : lower) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    if (lower != Text::kEmpty && lower != Text::kU && lower != Text::kL && lower != Text::kLl &&
        lower != Text::kUl && lower != Text::kUll && lower != Text::kLu && lower != Text::kLlu) {
        return false;
    }
    for (; *end; ++end) {
        if ((*end == 'u' || *end == 'U') && !isUnsigned) {
            isUnsigned = true;
        } else if (
            (*end == 'l' || *end == 'L') && longCount < 2 && (!longCase || *end == longCase)) {
            ++longCount;
            longCase = *end;
        } else {
            return false;
        }
    }
    value = PpInteger(bits, isUnsigned || bits > static_cast<uint64_t>(INT64_MAX));
    return true;
}

/**
 * @brief Computes one host-width binary operator without invoking signed-overflow UB.
 * @param token Binary operator code recognized by precedenceOf.
 * @param left Left operand, retained for shift signedness and usual arithmetic conversions.
 * @param right Right operand, converted with left except for shift counts.
 * @param problem Output error reason; null on a valid operation.
 * @return Computed value; error paths return zero and set problem.
 */
PpInteger BinaryInteger(int token, PpInteger left, PpInteger right, const char*& problem) {
    problem          = nullptr;
    const bool     u = left.unsigned_ || right.unsigned_;
    const uint64_t a = left.bits_, b = right.bits_;
    const int64_t  sa = left.SignedValue(), sb = right.SignedValue();
    switch (token) {
    case PP_ATOM_OR:   return PpInteger(a != 0 || b != 0);
    case PP_ATOM_AND:  return PpInteger(a != 0 && b != 0);
    case '|':          return PpInteger(a | b, u);
    case '^':          return PpInteger(a ^ b, u);
    case '&':          return PpInteger(a & b, u);
    case PP_ATOM_EQ:   return PpInteger(a == b);
    case PP_ATOM_NE:   return PpInteger(a != b);
    case '<':          return PpInteger(u ? a < b : sa < sb);
    case '>':          return PpInteger(u ? a > b : sa > sb);
    case PP_ATOM_LE:   return PpInteger(u ? a <= b : sa <= sb);
    case PP_ATOM_GE:   return PpInteger(u ? a >= b : sa >= sb);
    case PP_ATOM_LEFT:
    case PP_ATOM_RIGHT:
        if (b >= 64) {
            problem = Text::kShiftCountMustBeIn063;
            return {};
        }
        if (token == PP_ATOM_LEFT) {
            return PpInteger(a << b, left.unsigned_);
        }
        if (left.unsigned_ || sa >= 0 || b == 0) {
            return PpInteger(a >> b, left.unsigned_);
        }
        return PpInteger((a >> b) | (~uint64_t(0) << (64 - b)), false);
    case '+':
        if (!u && ((sb > 0 && sa > INT64_MAX - sb) || (sb < 0 && sa < INT64_MIN - sb))) {
            problem = Text::kSignedIntegerOverflow;
        }
        return PpInteger(a + b, u);
    case '-':
        if (!u && ((sb > 0 && sa < INT64_MIN + sb) || (sb < 0 && sa > INT64_MAX + sb))) {
            problem = Text::kSignedIntegerOverflow;
        }
        return PpInteger(a - b, u);
    case '*': {
        const uint64_t ma = sa < 0 ? 0 - a : a, mb = sb < 0 ? 0 - b : b;
        const uint64_t limit = (sa < 0) != (sb < 0) ? uint64_t(1) << 63 : INT64_MAX;
        if (!u && mb && ma > limit / mb) {
            problem = Text::kSignedIntegerOverflow;
        }
        return PpInteger(a * b, u);
    }
    case '/':
    case '%':
        if (!b) {
            problem = Text::kDivisionBy0;
            return {};
        }
        if (u) {
            return PpInteger(token == '/' ? a / b : a % b, true);
        }
        if (sa == INT64_MIN && sb == -1) {
            problem = Text::kSignedIntegerOverflow;
            return {};
        }
        return PpInteger(static_cast<uint64_t>(token == '/' ? sa / sb : sa % sb));
    default: problem = Text::kUnsupportedPreprocessingOperator; return {};
    }
}
}  // namespace

/**
 * @brief Expands a conditional token while respecting undefined identifiers in unselected operands.
 * @param token Current token code.
 * @param skip Whether this operand is parsed without evaluation.
 * @param error Output error flag; set after a malformed expansion or active ES undefined name.
 * @param ppToken Non-null token storage updated during expansion.
 * @return First expanded token code; defined operands remain unexpanded for the parser.
 */
int TPPContext::ExpandExpressionToken(int token, bool skip, bool& error, TPpToken* ppToken) {
    while (token == PP_ATOM_IDENTIFIER && strcmp(ppToken->name_, Text::kDefined) != 0) {
        MacroSymbol* definition = LookupMacroDef(atom_strings_.GetAtom(ppToken->name_));
        if ((!definition || definition->undef_) && (strcmp(ppToken->name_, Text::kTrue) == 0 ||
                                                    strcmp(ppToken->name_, Text::kFalse) == 0)) {
            parse_context_.PpError(
                ppToken->loc_,
                Text::kBooleanLiteralsAreNotPermittedInIntegerExpressions,
                Text::kPreprocessorEvaluation,
                Text::kEmpty);
            error = true;
            return token;
        }
        const MacroExpandResult status = MacroExpand(ppToken, true, false);
        if (status == MACRO_EXPAND_ERROR) {
            error = true;
            return EndOfInput;
        }
        if (status == MACRO_EXPAND_UNDEF || status == MACRO_EXPAND_NOT_STARTED) {
            if (!skip && parse_context_.IsEsProfile()) {
                parse_context_.PpError(
                    ppToken->loc_,
                    Text::kUndefinedMacroInExpressionNotAllowedInEs,
                    Text::kPreprocessorEvaluation,
                    Text::kStringFormat,
                    ppToken->name_);

                /*
                 * The diagnostic rejects the request; recover with zero so the conditional
                 * still selects the inactive branch and consumes its nesting consistently.
                 */
            }
            if (status == MACRO_EXPAND_NOT_STARTED) {
                snprintf(ppToken->name_, sizeof(ppToken->name_), Text::kZero);
                ppToken->i64val_ = 0;
                return PP_ATOM_CONST_INT;
            }
        }
        token = ScanToken(ppToken);
    }
    return token;
}

/**
 * @brief Parses strict preprocessing arithmetic using 64-bit signed or unsigned host integers.
 * @param token Initial token code; replacement streams may be consumed.
 * @param minimum Lowest allowed binding strength; zero accepts a complete expression.
 * @param skip Whether arithmetic and undefined-name evaluation must be skipped.
 * @param value Output typed integer result; meaningful only when error remains false.
 * @param error Output error flag; preserved once an earlier parse has failed.
 * @param ppToken Non-null token storage updated with the current token and source location.
 * @return First token after the expression, normally newline or a closing parenthesis.
 */
int TPPContext::EvalInteger(
    int        token,
    int        minimum,
    bool       skip,
    PpInteger& value,
    bool&      error,
    TPpToken*  ppToken) {
    if (expression_depth_ >= 200) {
        parse_context_.PpError(
            ppToken->loc_, Text::kExpressionNestingLimitExceeded, Text::kDirectiveIf, Text::kEmpty);
        error = true;
        return EndOfInput;
    }
    DepthGuard depth(expression_depth_);
    token                = TokenPaste(token, *ppToken);
    token                = ExpandExpressionToken(token, skip, error, ppToken);
    token                = TokenPaste(token, *ppToken);
    const TSourceLoc loc = ppToken->loc_;
    if (error) {
        return token;
    }
    if (token == PP_ATOM_IDENTIFIER && strcmp(ppToken->name_, Text::kDefined) == 0) {
        if (IsMacroInput() &&
            (parse_context_.preprocess_only_ || parse_context_.reject_macro_defined_)) {
            parse_context_.PpError(
                loc,
                Text::kCannotUseInPreprocessorExpressionWhenExpandedFrom,
                Text::kDefined,
                Text::kEmpty);
            error = true;
        }
        token                    = ScanToken(ppToken);
        const bool parenthesized = token == '(';
        if (parenthesized) {
            token = ScanToken(ppToken);
        }
        if (token != PP_ATOM_IDENTIFIER) {
            parse_context_.PpError(loc, Text::kExpectedIdentifier, Text::kDefined, Text::kEmpty);
            error = true;
            return token;
        }
        MacroSymbol* macro   = LookupMacroDef(atom_strings_.GetAtom(ppToken->name_));
        const int    builtin = atom_strings_.GetAtom(ppToken->name_);
        value                = PpInteger(
            macro ? !macro->undef_
                  : (builtin == PP_ATOM_LINE_MACRO || builtin == PP_ATOM_FILE_MACRO ||
                     builtin == PP_ATOM_VERSION_MACRO));
        token = ScanToken(ppToken);
        if (parenthesized) {
            if (token != ')') {
                parse_context_.PpError(
                    loc, Text::kExpectedCloseParen, Text::kDefined, Text::kEmpty);
                error = true;
                return token;
            }
            token = ScanToken(ppToken);
        }
    } else if (token == '(') {
        token = EvalInteger(ScanToken(ppToken), 0, skip, value, error, ppToken);
        if (token != ')') {
            parse_context_.PpError(
                loc, Text::kExpectedCloseParen, Text::kPreprocessorEvaluation, Text::kEmpty);
            error = true;
            return token;
        }
        token = ScanToken(ppToken);
    } else if (token == '+' || token == '-' || token == '!' || token == '~') {
        const int unary = token;
        token           = EvalInteger(ScanToken(ppToken), 11, skip, value, error, ppToken);
        if (!skip) {
            if (unary == '!') {
                value = PpInteger(!value.bits_);
            } else if (unary == '~') {
                value.bits_ = ~value.bits_;
            } else if (unary == '-') {
                if (!value.unsigned_ && value.SignedValue() == INT64_MIN) {
                    parse_context_.PpError(
                        loc,
                        Text::kSignedIntegerOverflow,
                        Text::kPreprocessorEvaluation,
                        Text::kEmpty);
                    error = true;
                }
                value.bits_ = 0 - value.bits_;
            }
        }
    } else if (
        token == PP_ATOM_CONST_INT || token == PP_ATOM_CONST_UINT || token == PP_ATOM_CONST_INT64 ||
        token == PP_ATOM_CONST_UINT64 || token == PP_ATOM_PP_NUMBER ||
        token == PP_ATOM_CONST_INT16 || token == PP_ATOM_CONST_UINT16) {
        if (!ParseInteger(ppToken->name_, value)) {
            parse_context_.PpError(
                loc,
                Text::kInvalidIntegerConstantInExpression,
                Text::kPreprocessorEvaluation,
                Text::kStringFormat,
                ppToken->name_);
            error = true;
        }
        token = ScanToken(ppToken);
    } else {
        parse_context_.PpError(
            loc, Text::kBadExpression, Text::kPreprocessorEvaluation, Text::kEmpty);
        error = true;
        return token;
    }
    while (!error) {
        token              = ExpandExpressionToken(token, skip, error, ppToken);
        const int strength = PrecedenceOf(token);
        if (strength <= minimum) {
            break;
        }
        const int       op   = token;
        const PpInteger left = value;
        const bool      skipRight =
            skip || (op == PP_ATOM_AND && !left.bits_) || (op == PP_ATOM_OR && left.bits_);
        PpInteger right;
        token = EvalInteger(ScanToken(ppToken), strength, skipRight, right, error, ppToken);
        if (!skip && !error) {
            const char* problem = nullptr;
            value               = BinaryInteger(op, left, right, problem);
            if (problem) {
                parse_context_.PpError(loc, problem, Text::kPreprocessorEvaluation, Text::kEmpty);
                error = true;
            }
        }
    }
    return token;
}
}  // namespace XOS::TSCC::PP
