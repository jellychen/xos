/**
 * @file pp-scanner.cc
 * @brief Source-token scanning, token pasting and preprocessing dispatch.
 */

#include "pp-strings.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

#include "pp-internal.h"
#include "pp-expression-scope.h"
#include "pp-scan.h"
#include "pp-tokens.h"

namespace XOS::TSCC::PP {

/**
 * @brief Consumes escaped line endings and normalizes a physical carriage return.
 * @param ch Character already read from the scanner.
 * @return Next visible character in the token stream.
 */
int TPPContext::TStringInput::NormalizeSpecialCharacter(int ch) {
    if (!pp_->parse_context_.disable_line_continuations_) {
        while (ch == '\\') {
            const int peek = input_->Peek();
            if (peek != '\r' && peek != '\n') {
                return '\\';
            }
            const bool allowed =
                pp_->parse_context_.LineContinuationCheck(input_->GetSourceLoc(), pp_->in_comment_);
            if (!allowed && pp_->in_comment_) {
                return '\\';
            }

            const int newline = input_->Get();
            ch                = input_->Get();
            if (newline == '\r' && ch == '\n') {
                ch = input_->Get();
            }
        }
    }

    if (ch == '\r') {
        if (input_->Peek() == '\n') {
            input_->Get();
        }
        return '\n';
    }

    return ch;
}

/**
 * @brief Validates and records the spelling of a floating-point literal.
 *
 * The parser converts the emitted spelling when it builds a typed AST constant.
 *
 * @param len Number of literal characters already stored in the token spelling buffer.
 * @param ch Current character code, or EndOfInput when the source is exhausted.
 * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the active
 * operation determines which token fields are updated.
 * @return PP_ATOM_CONST_FLOAT, PP_ATOM_CONST_DOUBLE or PP_ATOM_CONST_FLOAT16 according to the
 * parsed suffix; malformed spelling also records diagnostics.
 */
int TPPContext::TStringInput::ScanFloat(int len, int ch, TPpToken* ppToken) {
    auto&      context      = pp_->parse_context_;
    const bool check_suffix = pp_->if_depth_ == 0;

    /**
     * @brief Appends a literal character while preserving the bounded token buffer.
     *
     * @param ch Character appended when the spelling buffer still has room.
     */
    const auto saveName = [&](int ch) {
        if (len <= MaxTokenLength) {
            ppToken->name_[len++] = static_cast<char>(ch);
        }
    };

    bool hasDecimalOrExponent = false;
    if (ch == '.') {
        hasDecimalOrExponent = true;
        saveName(ch);
        ch = Getch();

#ifdef ENABLE_HLSL

        if (ch == '#' &&
            (ifdepth > 0 || parseContext.intermediate.getSource() == E_SH_SOURCE_HLSL)) {
            if ((len < 2) || (len == 2 && ppToken->name[0] != '1') ||
                (len == 3 && ppToken->name[1] != '1' &&
                 !(ppToken->name[0] == '-' || ppToken->name[0] == '+')) ||
                (len > 3)) {
                parseContext.ppError(
                    ppToken->loc, Text::kUnexpectedUseOf, Text::kHash, Text::kEmpty);
            } else {
                if ((ch = getChar()) != 'I' || (ch = getChar()) != 'N' || (ch = getChar()) != 'F') {
                    parseContext.ppError(
                        ppToken->loc, Text::kExpectedInf, Text::kHash, Text::kEmpty);
                } else {
                    saveName('I');
                    saveName('N');
                    saveName('F');
                    ppToken->name[len] = '\0';
                    if (ppToken->name[0] == '-') {
                        ppToken->i64val = 0xfff0000000000000;
                    } else {
                        ppToken->i64val = 0x7ff0000000000000;
                    }

                    return PP_ATOM_CONST_FLOAT;
                }
            }
        }
#endif

        while (ch >= '0' && ch <= '9') {
            saveName(ch);
            ch = Getch();
        }
    }

    if (ch == 'e' || ch == 'E') {
        hasDecimalOrExponent = true;
        saveName(ch);
        ch = Getch();
        if (ch == '+' || ch == '-') {
            saveName(ch);
            ch = Getch();
        }

        if (ch < '0' || ch > '9') {
            context.PpError(
                ppToken->loc_, Text::kBadCharacterInFloatExponent, Text::kEmpty, Text::kEmpty);
        }
        while (ch >= '0' && ch <= '9') {
            saveName(ch);
            ch = Getch();
        }
    }

    bool isDouble  = false;
    bool isFloat16 = false;
    if (ch == 'l' || ch == 'L') {
        if (check_suffix && context.intermediate_.GetSource() == E_SH_SOURCE_GLSL) {
            context.DoubleCheck(ppToken->loc_, Text::kDoubleFloatingPointSuffix);
        }

        if (check_suffix && !hasDecimalOrExponent) {
            context.PpError(
                ppToken->loc_,
                Text::kFloatLiteralNeedsADecimalPointOrExponent,
                Text::kEmpty,
                Text::kEmpty);
        }

        if (context.intermediate_.GetSource() == E_SH_SOURCE_GLSL) {
            int ch2 = Getch();
            if (ch2 != 'f' && ch2 != 'F') {
                Ungetch();
                Ungetch();
            } else {
                saveName(ch);
                saveName(ch2);
                isDouble = true;
            }
        } else if (context.intermediate_.GetSource() == E_SH_SOURCE_HLSL) {
            saveName(ch);
            isDouble = true;
        }
    } else if (ch == 'h' || ch == 'H') {
        if (check_suffix && context.intermediate_.GetSource() == E_SH_SOURCE_GLSL) {
            context.Float16Check(ppToken->loc_, Text::kHalfFloatingPointSuffix);
        }

        if (check_suffix && !hasDecimalOrExponent) {
            context.PpError(
                ppToken->loc_,
                Text::kFloatLiteralNeedsADecimalPointOrExponent,
                Text::kEmpty,
                Text::kEmpty);
        }

        if (context.intermediate_.GetSource() == E_SH_SOURCE_GLSL) {
            int ch2 = Getch();
            if (ch2 != 'f' && ch2 != 'F') {
                Ungetch();
                Ungetch();
            } else {
                saveName(ch);
                saveName(ch2);
                isFloat16 = true;
            }
        } else if (context.intermediate_.GetSource() == E_SH_SOURCE_HLSL) {
            saveName(ch);
            isFloat16 = true;
        }
    } else if (ch == 'f' || ch == 'F') {
        if (check_suffix) {
            context.ProfileRequires(
                ppToken->loc_, E_ES_PROFILE, 300, nullptr, Text::kFloatingPointSuffix);
        }

        if (check_suffix && !context.RelaxedErrors()) {
            context.ProfileRequires(
                ppToken->loc_, ~E_ES_PROFILE, 120, nullptr, Text::kFloatingPointSuffix);
        }

        if (check_suffix && !hasDecimalOrExponent) {
            context.PpError(
                ppToken->loc_,
                Text::kFloatLiteralNeedsADecimalPointOrExponent,
                Text::kEmpty,
                Text::kEmpty);
        }
        saveName(ch);
    } else {
        Ungetch();
    }

    if (len > MaxTokenLength) {
        len = MaxTokenLength;
        context.PpError(ppToken->loc_, Text::kFloatLiteralTooLong, Text::kEmpty, Text::kEmpty);
    }
    ppToken->name_[len] = '\0';

    if (isDouble) {
        return PP_ATOM_CONST_DOUBLE;
    } else if (isFloat16) {
        return PP_ATOM_CONST_FLOAT16;
    } else {
        return PP_ATOM_CONST_FLOAT;
    }
}

/**
 * @brief Returns a quote token in GLSL mode; retains upstream character decoding for the unused
 * HLSL mode.
 *
 * Retained upstream hook; GLSL character literals are not enabled by the standalone entry point.
 *
 * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the active
 * operation determines which token fields are updated.
 * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
 * exhausted.
 */
int TPPContext::CharacterLiteral(TPpToken* ppToken) {
    ppToken->name_[0] = 0;
    ppToken->ival_    = 0;

    if (parse_context_.intermediate_.GetSource() != E_SH_SOURCE_HLSL) {
        return '\'';
    }

    int ch = GetChar();
    switch (ch) {
    case '\'':

        parse_context_.PpError(ppToken->loc_, Text::kUnexpected, Text::kApostrophe, Text::kEmpty);
        return PP_ATOM_CONST_INT;
    case '\\':

        switch (ch = GetChar()) {
        case 'a': ppToken->ival_ = 7; break;
        case 'b': ppToken->ival_ = 8; break;
        case 't': ppToken->ival_ = 9; break;
        case 'n': ppToken->ival_ = 10; break;
        case 'v': ppToken->ival_ = 11; break;
        case 'f': ppToken->ival_ = 12; break;
        case 'r': ppToken->ival_ = 13; break;
        case 'x':
        case '0':
            parse_context_.PpError(
                ppToken->loc_,
                Text::kOctalAndHexSequencesNotSupported,
                Text::kBackslash,
                Text::kEmpty);
            break;
        default: ppToken->ival_ = ch; break;
        }
        break;
    default: ppToken->ival_ = ch; break;
    }
    ppToken->name_[0] = (char)ppToken->ival_;
    ppToken->name_[1] = '\0';
    ch                = GetChar();
    if (ch != '\'') {
        parse_context_.PpError(ppToken->loc_, Text::kExpected, Text::kApostrophe, Text::kEmpty);

        do {
            ch = GetChar();
        } while (ch != '\'' && ch != EndOfInput && ch != '\n');
    }

    return PP_ATOM_CONST_INT;
}

/**
 * @brief Scans one source token, handling comments, literals and line continuations.
 *
 * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the active
 * operation determines which token fields are updated.
 * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
 * exhausted.
 */
int TPPContext::TStringInput::Scan(TPpToken* ppToken) {
    int                AlreadyComplained = 0;
    int                len               = 0;
    int                ch                = 0;
    int                ii                = 0;
    unsigned long long ival              = 0;

    /**
     * @brief Checks characters that may continue a numeric spelling.
     *
     * Parameter ch Character code to classify.
     * Returns: True for a decimal point, exponent marker or float/half suffix character; digits are
     * handled separately.
     */
    const auto floatingPointChar = [&](int ch) {
        return ch == '.' || ch == 'e' || ch == 'E' || ch == 'f' || ch == 'F' || ch == 'h' ||
               ch == 'H';
    };

    static const char* const Int64_Extensions[] = {
        E_GL_ARB_gpu_shader_int64,
        E_GL_EXT_shader_explicit_arithmetic_types,
        E_GL_NV_gpu_shader5,
        E_GL_EXT_shader_explicit_arithmetic_types_int64};
    static const int Num_Int64_Extensions = sizeof(Int64_Extensions) / sizeof(Int64_Extensions[0]);

    static const char* const Int16_Extensions[] = {
        E_GL_AMD_gpu_shader_int16,
        E_GL_EXT_shader_explicit_arithmetic_types,
        E_GL_EXT_shader_explicit_arithmetic_types_int16};
    static const int Num_Int16_Extensions = sizeof(Int16_Extensions) / sizeof(Int16_Extensions[0]);

    ppToken->Clear();
    ch = Getch();
    for (;;) {
        while (ch == ' ' || ch == '\t' || ch == '\v' || ch == '\f') {
            if (ch == '\v' || ch == '\f') {
                ppToken->leading_non_horizontal_ = true;
            }
            ppToken->space_ = true;
            ch              = Getch();
        }

        ppToken->loc_ = pp_->parse_context_.GetCurrentLoc();
        len           = 0;
        if ((pp_->parse_context_.mesa_compatibility_ || pp_->parse_context_.expression_numbers_) &&
            ((ch >= '0' && ch <= '9') ||
             (ch == '.' && input_->Peek() >= '0' && input_->Peek() <= '9'))) {
            bool tooLong  = false;
            int  previous = 0;
            do {
                if (len < MaxTokenLength) {
                    ppToken->name_[len++] = static_cast<char>(ch);
                } else {
                    tooLong = true;
                }
                previous = ch;
                ch       = Getch();
            } while ((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') ||
                     (ch >= 'A' && ch <= 'Z') || ch == '_' || ch == '.' ||
                     ((ch == '+' || ch == '-') &&
                      (previous == 'e' || previous == 'E' || previous == 'p' || previous == 'P')));
            Ungetch();
            ppToken->name_[len] = '\0';
            if (tooLong) {
                pp_->parse_context_.PpError(
                    ppToken->loc_, Text::kPreprocessingNumberTooLong, Text::kEmpty, Text::kEmpty);
            }
            char* end      = nullptr;
            ppToken->ival_ = static_cast<int>(std::strtoull(ppToken->name_, &end, 0));
            return end != ppToken->name_ && *end == '\0' ? PP_ATOM_CONST_INT : PP_ATOM_PP_NUMBER;
        }
        switch (ch) {
        default:

            if (ch > PP_ATOM_MAX_SINGLE) {
                if (pp_->parse_context_.glslang_compatibility_) {
                    return PP_ATOM_BAD_TOKEN;
                }
                do {
                    if (len < MaxTokenLength) {
                        ppToken->name_[len++] = static_cast<char>(ch);
                    }
                    ch = Getch();
                } while (ch > PP_ATOM_MAX_SINGLE);
                Ungetch();
                ppToken->name_[len] = '\0';
                return PP_ATOM_BAD_TOKEN;
            }

            return ch;

        case 'A':
        case 'B':
        case 'C':
        case 'D':
        case 'E':
        case 'F':
        case 'G':
        case 'H':
        case 'I':
        case 'J':
        case 'K':
        case 'L':
        case 'M':
        case 'N':
        case 'O':
        case 'P':
        case 'Q':
        case 'R':
        case 'S':
        case 'T':
        case 'U':
        case 'V':
        case 'W':
        case 'X':
        case 'Y':
        case 'Z':
        case '_':
        case 'a':
        case 'b':
        case 'c':
        case 'd':
        case 'e':
        case 'f':
        case 'g':
        case 'h':
        case 'i':
        case 'j':
        case 'k':
        case 'l':
        case 'm':
        case 'n':
        case 'o':
        case 'p':
        case 'q':
        case 'r':
        case 's':
        case 't':
        case 'u':
        case 'v':
        case 'w':
        case 'x':
        case 'y':
        case 'z':
            do {
                if (len < MaxTokenLength) {
                    ppToken->name_[len++] = (char)ch;
                    ch                    = Getch();
                } else {
                    if (!AlreadyComplained) {
                        pp_->parse_context_.PpError(
                            ppToken->loc_, Text::kNameTooLong, Text::kEmpty, Text::kEmpty);
                        AlreadyComplained = 1;
                    }
                    ch = Getch();
                }
            } while ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                     (ch >= '0' && ch <= '9') || ch == '_');

            if (len == 0) {
                continue;
            }

            ppToken->name_[len] = '\0';
            Ungetch();
            return PP_ATOM_IDENTIFIER;
        case '0':
            ppToken->name_[len++] = (char)ch;
            ch                    = Getch();
            if (ch == 'x' || ch == 'X') {
                bool isUnsigned       = false;
                bool isInt64          = false;
                bool isInt16          = false;
                ppToken->name_[len++] = (char)ch;
                ch                    = Getch();
                if ((ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'F') ||
                    (ch >= 'a' && ch <= 'f')) {
                    ival = 0;
                    do {
                        if (len < MaxTokenLength && ival <= 0x7fffffffffffffffull) {
                            ppToken->name_[len++] = (char)ch;
                            if (ch >= '0' && ch <= '9') {
                                ii = ch - '0';
                            } else if (ch >= 'A' && ch <= 'F') {
                                ii = ch - 'A' + 10;
                            } else if (ch >= 'a' && ch <= 'f') {
                                ii = ch - 'a' + 10;
                            } else {
                                pp_->parse_context_.PpError(
                                    ppToken->loc_,
                                    Text::kBadDigitInHexadecimalLiteral,
                                    Text::kEmpty,
                                    Text::kEmpty);
                            }
                            ival = (ival << 4) | ii;
                        } else {
                            if (!AlreadyComplained) {
                                if (len < MaxTokenLength) {
                                    pp_->parse_context_.PpError(
                                        ppToken->loc_,
                                        Text::kHexadecimalLiteralTooBig,
                                        Text::kEmpty,
                                        Text::kEmpty);
                                } else {
                                    pp_->parse_context_.PpError(
                                        ppToken->loc_,
                                        Text::kHexadecimalLiteralTooLong,
                                        Text::kEmpty,
                                        Text::kEmpty);
                                }
                                AlreadyComplained = 1;
                            }
                            ival = 0xffffffffffffffffull;
                        }
                        ch = Getch();
                    } while ((ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'F') ||
                             (ch >= 'a' && ch <= 'f'));
                } else {
                    pp_->parse_context_.PpError(
                        ppToken->loc_,
                        Text::kBadDigitInHexadecimalLiteral,
                        Text::kEmpty,
                        Text::kEmpty);
                }

                if (ch == 'u' || ch == 'U') {
                    if (len < MaxTokenLength) {
                        ppToken->name_[len++] = (char)ch;
                    }
                    isUnsigned = true;

                    int nextCh = Getch();
                    if (nextCh == 'l' || nextCh == 'L') {
                        if (len < MaxTokenLength) {
                            ppToken->name_[len++] = (char)nextCh;
                        }
                        isInt64 = true;
                    } else {
                        Ungetch();
                    }

                    nextCh = Getch();
                    if ((nextCh == 's' || nextCh == 'S') &&
                        pp_->parse_context_.intermediate_.GetSource() == E_SH_SOURCE_GLSL) {
                        if (len < MaxTokenLength) {
                            ppToken->name_[len++] = (char)nextCh;
                        }
                        isInt16 = true;
                    } else {
                        Ungetch();
                    }
                } else if (ch == 'l' || ch == 'L') {
                    if (len < MaxTokenLength) {
                        ppToken->name_[len++] = (char)ch;
                    }
                    isInt64 = true;
                } else if (
                    (ch == 's' || ch == 'S') &&
                    pp_->parse_context_.intermediate_.GetSource() == E_SH_SOURCE_GLSL) {
                    if (len < MaxTokenLength) {
                        ppToken->name_[len++] = (char)ch;
                    }
                    isInt16 = true;
                } else {
                    Ungetch();
                }
                ppToken->name_[len] = '\0';

                if (isInt64 && pp_->parse_context_.intermediate_.GetSource() == E_SH_SOURCE_GLSL) {
                    if (pp_->if_depth_ == 0) {
                        pp_->parse_context_.RequireProfile(
                            ppToken->loc_, ~E_ES_PROFILE, Text::k64BitHexadecimalLiteral);
                        pp_->parse_context_.ProfileRequires(
                            ppToken->loc_,
                            ~E_ES_PROFILE,
                            0,
                            Num_Int64_Extensions,
                            Int64_Extensions,
                            Text::k64BitHexadecimalLiteral);
                    }
                    ppToken->i64val_ = ival;
                    return isUnsigned ? PP_ATOM_CONST_UINT64 : PP_ATOM_CONST_INT64;
                } else if (isInt16) {
                    if (pp_->if_depth_ == 0) {
                        if (pp_->parse_context_.intermediate_.GetSource() == E_SH_SOURCE_GLSL) {
                            pp_->parse_context_.RequireProfile(
                                ppToken->loc_, ~E_ES_PROFILE, Text::k16BitHexadecimalLiteral);
                            pp_->parse_context_.ProfileRequires(
                                ppToken->loc_,
                                ~E_ES_PROFILE,
                                0,
                                Num_Int16_Extensions,
                                Int16_Extensions,
                                Text::k16BitHexadecimalLiteral);
                        }
                    }
                    ppToken->ival_ = (int)ival;
                    return isUnsigned ? PP_ATOM_CONST_UINT16 : PP_ATOM_CONST_INT16;
                } else {
                    if (ival > 0xffffffffu && !AlreadyComplained) {
                        pp_->parse_context_.PpError(
                            ppToken->loc_,
                            Text::kHexadecimalLiteralTooBig,
                            Text::kEmpty,
                            Text::kEmpty);
                    }
                    ppToken->ival_ = (int)ival;
                    return isUnsigned ? PP_ATOM_CONST_UINT : PP_ATOM_CONST_INT;
                }
            } else if (
                (ch == 'b' || ch == 'B') &&
                pp_->parse_context_.intermediate_.GetSource() == E_SH_SOURCE_HLSL) {
                bool isUnsigned       = false;
                bool isInt64          = false;
                bool isInt16          = false;
                ppToken->name_[len++] = (char)ch;
                ch                    = Getch();

                if ((ch == '0' || ch == '1')) {
                    ival = 0;
                    do {
                        if (len < MaxTokenLength && ival <= 0x7fffffffffffffffull) {
                            ppToken->name_[len++] = (char)ch;
                            if (ch == '0' || ch == '1') {
                                ii = ch - '0';
                            } else {
                                pp_->parse_context_.PpError(
                                    ppToken->loc_,
                                    Text::kBadDigitInBinaryLiteral,
                                    Text::kEmpty,
                                    Text::kEmpty);
                            }
                            ival = (ival << 1) | ii;
                        } else {
                            if (!AlreadyComplained) {
                                if (len < MaxTokenLength) {
                                    pp_->parse_context_.PpError(
                                        ppToken->loc_,
                                        Text::kBinaryLiteralTooBig,
                                        Text::kEmpty,
                                        Text::kEmpty);
                                } else {
                                    pp_->parse_context_.PpError(
                                        ppToken->loc_,
                                        Text::kBinaryLiteralTooLong,
                                        Text::kEmpty,
                                        Text::kEmpty);
                                }
                                AlreadyComplained = 1;
                            }
                            ival = 0xffffffffffffffffull;
                        }
                        ch = Getch();
                    } while (ch == '0' || ch == '1');
                } else {
                    pp_->parse_context_.PpError(
                        ppToken->loc_, Text::kBadDigitInBinaryLiteral, Text::kEmpty, Text::kEmpty);
                }

                if (ch == 'u' || ch == 'U') {
                    if (len < MaxTokenLength) {
                        ppToken->name_[len++] = (char)ch;
                    }
                    isUnsigned = true;

                    int nextCh = Getch();
                    if (nextCh == 'l' || nextCh == 'L') {
                        if (len < MaxTokenLength) {
                            ppToken->name_[len++] = (char)nextCh;
                        }
                        isInt64 = true;
                    } else {
                        Ungetch();
                    }

                    nextCh = Getch();
                    if ((nextCh == 's' || nextCh == 'S') &&
                        pp_->parse_context_.intermediate_.GetSource() == E_SH_SOURCE_GLSL) {
                        if (len < MaxTokenLength) {
                            ppToken->name_[len++] = (char)nextCh;
                        }
                        isInt16 = true;
                    } else {
                        Ungetch();
                    }
                } else if (ch == 'l' || ch == 'L') {
                    if (len < MaxTokenLength) {
                        ppToken->name_[len++] = (char)ch;
                    }
                    isInt64 = true;
                } else if (
                    (ch == 's' || ch == 'S') &&
                    pp_->parse_context_.intermediate_.GetSource() == E_SH_SOURCE_GLSL) {
                    if (len < MaxTokenLength) {
                        ppToken->name_[len++] = (char)ch;
                    }
                    isInt16 = true;
                } else {
                    Ungetch();
                }
                ppToken->name_[len] = '\0';

                if (isInt64 && pp_->parse_context_.intermediate_.GetSource() == E_SH_SOURCE_GLSL) {
                    if (pp_->if_depth_ == 0) {
                        pp_->parse_context_.RequireProfile(
                            ppToken->loc_, ~E_ES_PROFILE, Text::k64BitBinaryLiteral);
                        pp_->parse_context_.ProfileRequires(
                            ppToken->loc_,
                            ~E_ES_PROFILE,
                            0,
                            Num_Int64_Extensions,
                            Int64_Extensions,
                            Text::k64BitBinaryLiteral);
                    }
                    ppToken->i64val_ = ival;
                    return isUnsigned ? PP_ATOM_CONST_UINT64 : PP_ATOM_CONST_INT64;
                } else if (isInt16) {
                    if (pp_->if_depth_ == 0) {
                        if (pp_->parse_context_.intermediate_.GetSource() == E_SH_SOURCE_GLSL) {
                            pp_->parse_context_.RequireProfile(
                                ppToken->loc_, ~E_ES_PROFILE, Text::k16BitBinaryLiteral);
                            pp_->parse_context_.ProfileRequires(
                                ppToken->loc_,
                                ~E_ES_PROFILE,
                                0,
                                Num_Int16_Extensions,
                                Int16_Extensions,
                                Text::k16BitBinaryLiteral);
                        }
                    }
                    ppToken->ival_ = (int)ival;
                    return isUnsigned ? PP_ATOM_CONST_UINT16 : PP_ATOM_CONST_INT16;
                } else {
                    ppToken->ival_ = (int)ival;
                    return isUnsigned ? PP_ATOM_CONST_UINT : PP_ATOM_CONST_INT;
                }
            } else {
                bool isUnsigned    = false;
                bool isInt64       = false;
                bool isInt16       = false;
                bool octalOverflow = false;
                bool nonOctal      = false;
                ival               = 0;

                while (ch >= '0' && ch <= '7') {
                    if (len < MaxTokenLength) {
                        ppToken->name_[len++] = (char)ch;
                    } else if (!AlreadyComplained) {
                        pp_->parse_context_.PpError(
                            ppToken->loc_,
                            Text::kNumericLiteralTooLong,
                            Text::kEmpty,
                            Text::kEmpty);
                        AlreadyComplained = 1;
                    }

                    if (ival <= 0x1fffffffffffffffull) {
                        ii   = ch - '0';
                        ival = (ival << 3) | ii;
                    } else {
                        octalOverflow = true;
                    }
                    ch = Getch();
                }

                if (ch == '8' || ch == '9') {
                    nonOctal = true;
                    do {
                        if (len < MaxTokenLength) {
                            ppToken->name_[len++] = (char)ch;
                        } else if (!AlreadyComplained) {
                            pp_->parse_context_.PpError(
                                ppToken->loc_,
                                Text::kNumericLiteralTooLong,
                                Text::kEmpty,
                                Text::kEmpty);
                            AlreadyComplained = 1;
                        }
                        ch = Getch();
                    } while (ch >= '0' && ch <= '9');
                }

                if (floatingPointChar(ch)) {
                    return ScanFloat(len, ch, ppToken);
                }

                if (nonOctal) {
                    pp_->parse_context_.PpError(
                        ppToken->loc_,
                        Text::kOctalLiteralDigitTooLarge,
                        Text::kEmpty,
                        Text::kEmpty);
                }

                if (ch == 'u' || ch == 'U') {
                    if (len < MaxTokenLength) {
                        ppToken->name_[len++] = (char)ch;
                    }
                    isUnsigned = true;

                    int nextCh = Getch();
                    if (nextCh == 'l' || nextCh == 'L') {
                        if (len < MaxTokenLength) {
                            ppToken->name_[len++] = (char)nextCh;
                        }
                        isInt64 = true;
                    } else {
                        Ungetch();
                    }

                    nextCh = Getch();
                    if ((nextCh == 's' || nextCh == 'S') &&
                        pp_->parse_context_.intermediate_.GetSource() == E_SH_SOURCE_GLSL) {
                        if (len < MaxTokenLength) {
                            ppToken->name_[len++] = (char)nextCh;
                        }
                        isInt16 = true;
                    } else {
                        Ungetch();
                    }
                } else if (ch == 'l' || ch == 'L') {
                    if (len < MaxTokenLength) {
                        ppToken->name_[len++] = (char)ch;
                    }
                    isInt64 = true;
                } else if (
                    (ch == 's' || ch == 'S') &&
                    pp_->parse_context_.intermediate_.GetSource() == E_SH_SOURCE_GLSL) {
                    if (len < MaxTokenLength) {
                        ppToken->name_[len++] = (char)ch;
                    }
                    isInt16 = true;
                } else {
                    Ungetch();
                }
                ppToken->name_[len] = '\0';

                if (!isInt64 && ival > 0xffffffffu) {
                    octalOverflow = true;
                }

                if (octalOverflow) {
                    pp_->parse_context_.PpError(
                        ppToken->loc_, Text::kOctalLiteralTooBig, Text::kEmpty, Text::kEmpty);
                }

                if (isInt64 && pp_->parse_context_.intermediate_.GetSource() == E_SH_SOURCE_GLSL) {
                    if (pp_->if_depth_ == 0) {
                        pp_->parse_context_.RequireProfile(
                            ppToken->loc_, ~E_ES_PROFILE, Text::k64BitOctalLiteral);
                        pp_->parse_context_.ProfileRequires(
                            ppToken->loc_,
                            ~E_ES_PROFILE,
                            0,
                            Num_Int64_Extensions,
                            Int64_Extensions,
                            Text::k64BitOctalLiteral);
                    }
                    ppToken->i64val_ = ival;
                    return isUnsigned ? PP_ATOM_CONST_UINT64 : PP_ATOM_CONST_INT64;
                } else if (isInt16) {
                    if (pp_->if_depth_ == 0) {
                        if (pp_->parse_context_.intermediate_.GetSource() == E_SH_SOURCE_GLSL) {
                            pp_->parse_context_.RequireProfile(
                                ppToken->loc_, ~E_ES_PROFILE, Text::k16BitOctalLiteral);
                            pp_->parse_context_.ProfileRequires(
                                ppToken->loc_,
                                ~E_ES_PROFILE,
                                0,
                                Num_Int16_Extensions,
                                Int16_Extensions,
                                Text::k16BitOctalLiteral);
                        }
                    }
                    ppToken->ival_ = (int)ival;
                    return isUnsigned ? PP_ATOM_CONST_UINT16 : PP_ATOM_CONST_INT16;
                } else {
                    ppToken->ival_ = (int)ival;
                    return isUnsigned ? PP_ATOM_CONST_UINT : PP_ATOM_CONST_INT;
                }
            }
            break;
        case '1':
        case '2':
        case '3':
        case '4':
        case '5':
        case '6':
        case '7':
        case '8':
        case '9':

            do {
                if (len < MaxTokenLength) {
                    ppToken->name_[len++] = (char)ch;
                } else if (!AlreadyComplained) {
                    pp_->parse_context_.PpError(
                        ppToken->loc_, Text::kNumericLiteralTooLong, Text::kEmpty, Text::kEmpty);
                    AlreadyComplained = 1;
                }
                ch = Getch();
            } while (ch >= '0' && ch <= '9');
            if (floatingPointChar(ch)) {
                return ScanFloat(len, ch, ppToken);
            } else {
                int  numericLen = len;
                bool isUnsigned = false;
                bool isInt64    = false;
                bool isInt16    = false;
                if (ch == 'u' || ch == 'U') {
                    if (len < MaxTokenLength) {
                        ppToken->name_[len++] = (char)ch;
                    }
                    isUnsigned = true;

                    int nextCh = Getch();
                    if (nextCh == 'l' || nextCh == 'L') {
                        if (len < MaxTokenLength) {
                            ppToken->name_[len++] = (char)nextCh;
                        }
                        isInt64 = true;
                    } else {
                        Ungetch();
                    }

                    nextCh = Getch();
                    if ((nextCh == 's' || nextCh == 'S') &&
                        pp_->parse_context_.intermediate_.GetSource() == E_SH_SOURCE_GLSL) {
                        if (len < MaxTokenLength) {
                            ppToken->name_[len++] = (char)nextCh;
                        }
                        isInt16 = true;
                    } else {
                        Ungetch();
                    }
                } else if (ch == 'l' || ch == 'L') {
                    if (len < MaxTokenLength) {
                        ppToken->name_[len++] = (char)ch;
                    }
                    isInt64 = true;
                } else if (
                    (ch == 's' || ch == 'S') &&
                    pp_->parse_context_.intermediate_.GetSource() == E_SH_SOURCE_GLSL) {
                    if (len < MaxTokenLength) {
                        ppToken->name_[len++] = (char)ch;
                    }
                    isInt16 = true;
                } else {
                    Ungetch();
                }

                ppToken->name_[len]                       = '\0';
                ival                                      = 0;
                const unsigned           oneTenthMaxInt   = 0xFFFFFFFFu / 10;
                const unsigned           remainderMaxInt  = 0xFFFFFFFFu - 10 * oneTenthMaxInt;
                const unsigned long long oneTenthMaxInt64 = 0xFFFFFFFFFFFFFFFFull / 10;
                const unsigned long long remainderMaxInt64 =
                    0xFFFFFFFFFFFFFFFFull - 10 * oneTenthMaxInt64;
                const unsigned short oneTenthMaxInt16  = 0xFFFFu / 10;
                const unsigned short remainderMaxInt16 = 0xFFFFu - 10 * oneTenthMaxInt16;
                for (int i = 0; i < numericLen; i++) {
                    ch            = ppToken->name_[i] - '0';
                    bool overflow = false;
                    if (isInt64) {
                        overflow =
                            (ival > oneTenthMaxInt64 ||
                             (ival == oneTenthMaxInt64 &&
                              (unsigned long long)ch > remainderMaxInt64));
                    } else if (isInt16) {
                        overflow =
                            (ival > oneTenthMaxInt16 ||
                             (ival == oneTenthMaxInt16 && (unsigned short)ch > remainderMaxInt16));
                    } else {
                        overflow =
                            (ival > oneTenthMaxInt ||
                             (ival == oneTenthMaxInt && (unsigned)ch > remainderMaxInt));
                    }

                    if (overflow) {
                        pp_->parse_context_.PpError(
                            ppToken->loc_, Text::kNumericLiteralTooBig, Text::kEmpty, Text::kEmpty);
                        ival = 0xFFFFFFFFFFFFFFFFull;
                        break;
                    } else {
                        ival = ival * 10 + ch;
                    }
                }

                if (isInt64 && pp_->parse_context_.intermediate_.GetSource() == E_SH_SOURCE_GLSL) {
                    if (pp_->if_depth_ == 0) {
                        pp_->parse_context_.RequireProfile(
                            ppToken->loc_, ~E_ES_PROFILE, Text::k64BitLiteral);
                        pp_->parse_context_.ProfileRequires(
                            ppToken->loc_,
                            ~E_ES_PROFILE,
                            0,
                            Num_Int64_Extensions,
                            Int64_Extensions,
                            Text::k64BitLiteral);
                    }
                    ppToken->i64val_ = ival;
                    return isUnsigned ? PP_ATOM_CONST_UINT64 : PP_ATOM_CONST_INT64;
                } else if (isInt16) {
                    if (pp_->if_depth_ == 0 &&
                        pp_->parse_context_.intermediate_.GetSource() == E_SH_SOURCE_GLSL) {
                        pp_->parse_context_.RequireProfile(
                            ppToken->loc_, ~E_ES_PROFILE, Text::kPadded16BitLiteral);
                        pp_->parse_context_.ProfileRequires(
                            ppToken->loc_,
                            ~E_ES_PROFILE,
                            0,
                            Num_Int16_Extensions,
                            Int16_Extensions,
                            Text::k16BitLiteral);
                    }
                    ppToken->ival_ = (int)ival;
                    return isUnsigned ? PP_ATOM_CONST_UINT16 : PP_ATOM_CONST_INT16;
                } else {
                    ppToken->ival_ = (int)ival;
                    return isUnsigned ? PP_ATOM_CONST_UINT : PP_ATOM_CONST_INT;
                }
            }
            break;
        case '-':
            ch = Getch();
            if (ch == '-') {
                return PP_ATOM_DECREMENT;
            } else if (ch == '=') {
                return PP_ATOM_SUB_ASSIGN;
            } else {
                Ungetch();
                return '-';
            }
        case '+':
            ch = Getch();
            if (ch == '+') {
                return PP_ATOM_INCREMENT;
            } else if (ch == '=') {
                return PP_ATOM_ADD_ASSIGN;
            } else {
                Ungetch();
                return '+';
            }
        case '*':
            ch = Getch();
            if (ch == '=') {
                return PP_ATOM_MUL_ASSIGN;
            } else {
                Ungetch();
                return '*';
            }
        case '%':
            ch = Getch();
            if (ch == '=') {
                return PP_ATOM_MOD_ASSIGN;
            } else {
                Ungetch();
                return '%';
            }
        case '^':
            ch = Getch();
            if (ch == '^') {
                return PP_ATOM_XOR;
            } else {
                if (ch == '=') {
                    return PP_ATOM_XOR_ASSIGN;
                } else {
                    Ungetch();
                    return '^';
                }
            }

        case '=':
            ch = Getch();
            if (ch == '=') {
                return PP_ATOM_EQ;
            } else {
                Ungetch();
                return '=';
            }
        case '!':
            ch = Getch();
            if (ch == '=') {
                return PP_ATOM_NE;
            } else {
                Ungetch();
                return '!';
            }
        case '|':
            ch = Getch();
            if (ch == '|') {
                return PP_ATOM_OR;
            } else if (ch == '=') {
                return PP_ATOM_OR_ASSIGN;
            } else {
                Ungetch();
                return '|';
            }
        case '&':
            ch = Getch();
            if (ch == '&') {
                return PP_ATOM_AND;
            } else if (ch == '=') {
                return PP_ATOM_AND_ASSIGN;
            } else {
                Ungetch();
                return '&';
            }
        case '<':
            ch = Getch();
            if (ch == '<') {
                ch = Getch();
                if (ch == '=') {
                    return PP_ATOM_LEFT_ASSIGN;
                } else {
                    Ungetch();
                    return PP_ATOM_LEFT;
                }
            } else if (ch == '=') {
                return PP_ATOM_LE;
            } else {
                Ungetch();
                return '<';
            }
        case '>':
            ch = Getch();
            if (ch == '>') {
                ch = Getch();
                if (ch == '=') {
                    return PP_ATOM_RIGHT_ASSIGN;
                } else {
                    Ungetch();
                    return PP_ATOM_RIGHT;
                }
            } else if (ch == '=') {
                return PP_ATOM_GE;
            } else {
                Ungetch();
                return '>';
            }
        case '.':
            ch = Getch();
            if (ch >= '0' && ch <= '9') {
                Ungetch();
                return ScanFloat(0, '.', ppToken);
            } else {
                Ungetch();
                return '.';
            }
        case '/':
            ch = Getch();
            if (ch == '/') {
                pp_->in_comment_ = true;
                do {
                    input_->SkipLineCommentBytes(!pp_->parse_context_.disable_line_continuations_);
                    ch = Getch();
                } while (ch != '\n' && ch != EndOfInput);
                ppToken->space_  = true;
                pp_->in_comment_ = false;

                return ch;
            } else if (ch == '*') {
                ch = Getch();
                do {
                    while (ch != '*') {
                        if (ch == EndOfInput) {
                            pp_->parse_context_.PpError(
                                ppToken->loc_,
                                Text::kEndOfInputInComment,
                                Text::kComment,
                                Text::kEmpty);
                            return ch;
                        }
                        ch = Getch();
                    }
                    ch = Getch();
                    if (ch == EndOfInput) {
                        pp_->parse_context_.PpError(
                            ppToken->loc_,
                            Text::kEndOfInputInComment,
                            Text::kComment,
                            Text::kEmpty);
                        return ch;
                    }
                } while (ch != '/');
                ppToken->space_ = true;

                break;
            } else if (ch == '=') {
                return PP_ATOM_DIV_ASSIGN;
            } else {
                Ungetch();
                return '/';
            }
            break;
        case '\'': return pp_->CharacterLiteral(ppToken);
        case '"':

            ch = Getch();
            while (ch != '"' && ch != '\n' && ch != EndOfInput) {
                if (len < MaxTokenLength) {
                    if (ch == '\\' && !pp_->disable_escape_sequences_) {
                        int nextCh = Getch();
                        switch (nextCh) {
                        case '\'': ch = 0x27; break;
                        case '"':  ch = 0x22; break;
                        case '?':  ch = 0x3f; break;
                        case '\\': ch = 0x5c; break;
                        case 'a':  ch = 0x07; break;
                        case 'b':  ch = 0x08; break;
                        case 'f':  ch = 0x0c; break;
                        case 'n':  ch = 0x0a; break;
                        case 'r':  ch = 0x0d; break;
                        case 't':  ch = 0x09; break;
                        case 'v':  ch = 0x0b; break;
                        case 'x':

                        {
                            int numDigits = 0;
                            ch            = 0;
                            while (true) {
                                nextCh = Getch();
                                if (nextCh >= '0' && nextCh <= '9') {
                                    nextCh -= '0';
                                } else if (nextCh >= 'A' && nextCh <= 'F') {
                                    nextCh -= 'A' - 10;
                                } else if (nextCh >= 'a' && nextCh <= 'f') {
                                    nextCh -= 'a' - 10;
                                } else {
                                    Ungetch();
                                    break;
                                }
                                numDigits++;
                                ch = ch * 0x10 + nextCh;
                            }

                            if (numDigits == 0) {
                                pp_->parse_context_.PpError(
                                    ppToken->loc_,
                                    Text::kExpectedHexValueInEscapeSequence,
                                    Text::kString,
                                    Text::kEmpty);
                            }
                            break;
                        }
                        case '0':
                        case '1':
                        case '2':
                        case '3':
                        case '4':
                        case '5':
                        case '6':
                        case '7':

                        {
                            int numDigits = 1;
                            ch            = nextCh - '0';
                            while (numDigits < 3) {
                                nextCh = Getch();
                                if (nextCh >= '0' && nextCh <= '7') {
                                    nextCh -= '0';
                                } else {
                                    Ungetch();
                                    break;
                                }
                                numDigits++;
                                ch = ch * 8 + nextCh;
                            }
                            break;
                        }
                        default:
                            pp_->parse_context_.PpError(
                                ppToken->loc_,
                                Text::kInvalidEscapeSequence,
                                Text::kString,
                                Text::kEmpty);
                            break;
                        }
                    }
                    ppToken->name_[len] = (char)ch;
                    len++;
                    ch = Getch();
                } else {
                    break;
                }
            };
            ppToken->name_[len] = '\0';
            if (ch != '"') {
                Ungetch();
                pp_->parse_context_.PpError(
                    ppToken->loc_, Text::kEndOfLineInString, Text::kString, Text::kEmpty);
            }

            return PP_ATOM_CONST_STRING;
        case ':':
            ch = Getch();
            if (ch == ':') {
                return PP_ATOM_COLON_COLON;
            }
            Ungetch();
            return ':';
        }

        ch = Getch();
    }
}

/**
 * @brief Expands macros and dispatches directives until the next output token is available.
 *
 * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the active
 * operation determines which token fields are updated.
 * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
 * exhausted.
 */
int TPPContext::Tokenize(TPpToken& ppToken) {
    for (;;) {
        int token = ScanToken(&ppToken);

        token = TokenPaste(token, ppToken);

        if (token == EndOfInput) {
            MissingEndifCheck();
            return EndOfInput;
        }

        if (token == '#') {
            if (ppToken.leading_non_horizontal_ && !parse_context_.mesa_compatibility_ &&
                !parse_context_.preprocess_only_) {
                parse_context_.PpError(
                    ppToken.loc_,
                    Text::kDirectivePermitsOnlySpacesOrHorizontalTabs,
                    Text::kHash,
                    Text::kEmpty);
            }

            if (previous_token_ == '\n') {
                token = ReadCPPline(&ppToken);
                if (token == EndOfInput) {
                    MissingEndifCheck();
                    return EndOfInput;
                }
                continue;
            } else {
                parse_context_.PpError(
                    ppToken.loc_,
                    Text::kPreprocessorDirectiveCannotBePrecededByAnotherToken,
                    Text::kHash,
                    Text::kEmpty);
                return EndOfInput;
            }
        }
        previous_token_ = token;

        if (token == '\n') {
            continue;
        }

        if (token == PP_ATOM_IDENTIFIER) {
            switch (MacroExpand(&ppToken, false, true)) {
            case MACRO_EXPAND_NOT_STARTED: break;
            case MACRO_EXPAND_ERROR:       return EndOfInput;
            case MACRO_EXPAND_STARTED:
            case MACRO_EXPAND_UNDEF:       continue;
            }
        }

        switch (token) {
        case PP_ATOM_PLACEMARKER:  continue;
        case PP_ATOM_PP_NUMBER:
        case PP_ATOM_IDENTIFIER:
        case PP_ATOM_CONST_INT:
        case PP_ATOM_CONST_UINT:
        case PP_ATOM_CONST_FLOAT:
        case PP_ATOM_CONST_INT64:
        case PP_ATOM_CONST_UINT64:
        case PP_ATOM_CONST_INT16:
        case PP_ATOM_CONST_UINT16:
        case PP_ATOM_CONST_DOUBLE:
        case PP_ATOM_CONST_FLOAT16:
            if (ppToken.name_[0] == '\0') {
                continue;
            }
            break;
        case PP_ATOM_CONST_STRING:
            if (!parse_context_.preprocess_only_ && !parse_context_.mesa_compatibility_ &&
                !parse_context_.ExtensionTurnedOn(E_GL_EXT_debug_printf) &&
                !parse_context_.ExtensionTurnedOn(E_GL_EXT_spirv_intrinsics)) {
                parse_context_.PpError(
                    ppToken.loc_,
                    Text::kStringLiteralsAreNotSupportedInCoreGlsl,
                    Text::kStringLiteral,
                    Text::kEmpty);
                continue;
            }

            if (if_depth_ == 0 && parse_context_.intermediate_.GetSource() != E_SH_SOURCE_HLSL) {
                const char* const string_literal_EXTs[] = {
                    E_GL_EXT_debug_printf, E_GL_EXT_spirv_intrinsics};
                parse_context_.RequireExtensions(
                    ppToken.loc_, 2, string_literal_EXTs, Text::kStringLiteral);
                if (!parse_context_.ExtensionTurnedOn(E_GL_EXT_debug_printf) &&
                    !parse_context_.ExtensionTurnedOn(E_GL_EXT_spirv_intrinsics)) {
                    continue;
                }
            }
            break;
        case '\'':
            parse_context_.PpError(
                ppToken.loc_,
                Text::kCharacterLiteralsNotSupported,
                Text::kApostrophe,
                Text::kEmpty);
            continue;
        default: {
            if (!parse_context_.mesa_compatibility_ && !parse_context_.preprocess_only_ &&
                !parse_context_.glslang_compatibility_ &&
                (token == PP_ATOM_BAD_TOKEN ||
                 (token <= PP_ATOM_MAX_SINGLE && !strchr(Text::kAllowedPunctuation, token)))) {
                parse_context_.PpError(
                    ppToken.loc_,
                    Text::kInvalidCharacterInOutputToken,
                    Text::kPreprocessor,
                    Text::kEmpty);
                continue;
            }
            const auto spelling = atom_strings_.GetSpelling(token);
            const auto length   = std::min(spelling.size(), sizeof(ppToken.name_) - 1);
            std::memcpy(ppToken.name_, spelling.data(), length);
            ppToken.name_[length] = '\0';
            break;
        }
        }

        if (ppToken.loc_.string_ >= 0) {
            parse_context_.seen_source_token_ = true;
        }

        return token;
    }
}

/**
 * @brief Combines adjacent replacement tokens around a paste operator and rescans the result.
 *
 * @param token Current token code; punctuation uses its character code and other tokens use PP_ATOM
 * values.
 * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the active
 * operation determines which token fields are updated.
 * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
 * exhausted.
 */
int TPPContext::TokenPaste(int token, TPpToken& ppToken) {
    if (parse_context_.glslang_compatibility_) {
        return TokenPasteCompatible(token, ppToken);
    }

    if (token == PP_ATOM_PASTE) {
        parse_context_.PpError(ppToken.loc_, Text::kUnexpectedLocation, Text::kPaste, Text::kEmpty);
        return ScanToken(&ppToken);
    }

    int resultToken = token;
    while (PeekPasting()) {
        TPpToken right;
        token = ScanToken(&right);
        assert(token == PP_ATOM_PASTE);
        if (EndOfReplacementList()) {
            parse_context_.PpError(
                ppToken.loc_,
                Text::kUnexpectedLocationEndOfReplacementList,
                Text::kPaste,
                Text::kEmpty);
            break;
        }
        token = ScanToken(&right);
        if (token == EndOfInput || token == TMarkerInput::marker_) {
            parse_context_.PpError(
                ppToken.loc_, Text::kMissingRightOperand, Text::kPaste, Text::kEmpty);
            break;
        }

        /**
         * @brief Empty arguments are identities, rather than missing paste operands.
         */
        if (resultToken == PP_ATOM_PLACEMARKER) {
            ppToken     = right;
            resultToken = token;
        } else if (token != PP_ATOM_PLACEMARKER) {
            if (resultToken <= PP_ATOM_MAX_SINGLE) {
                ppToken.name_[0] = static_cast<char>(resultToken);
                ppToken.name_[1] = '\0';
            }

            if (token <= PP_ATOM_MAX_SINGLE) {
                right.name_[0] = static_cast<char>(token);
                right.name_[1] = '\0';
            }

            if (!ppToken.name_[0]) {
                snprintf(
                    ppToken.name_,
                    sizeof(ppToken.name_),
                    Text::kStringFormat,
                    atom_strings_.GetString(resultToken));
            }

            if (!right.name_[0]) {
                snprintf(
                    right.name_,
                    sizeof(right.name_),
                    Text::kStringFormat,
                    atom_strings_.GetString(token));
            }

            const std::string combined = std::string(ppToken.name_) + right.name_;
            if (combined.size() > MaxTokenLength) {
                parse_context_.PpError(
                    ppToken.loc_, Text::kCombinedTokensAreTooLong, Text::kPaste, Text::kEmpty);
                return resultToken;
            }
            resultToken = ScanPastedToken(combined.c_str(), ppToken);
        }
    }

    return resultToken;
}

/**
 * @brief Matches the reference's paste token classes and adjacent argument-token accumulation.
 * @param token Left token code.
 * @param ppToken Mutable left spelling and location; its fixed buffer bounds every append.
 * @return Combined kind or a diagnosed surviving token, without temporary string allocation.
 */
int TPPContext::TokenPasteCompatible(int token, TPpToken& ppToken) {
    if (token == PP_ATOM_PASTE) {
        parse_context_.PpError(ppToken.loc_, Text::kUnexpectedLocation, Text::kPaste, Text::kEmpty);
        return ScanToken(&ppToken);
    }

    int result = token;

    while (PeekPasting()) {
        TPpToken right;
        token = ScanToken(&right);
        assert(token == PP_ATOM_PASTE);

        if (EndOfReplacementList()) {
            parse_context_.PpError(
                ppToken.loc_,
                Text::kUnexpectedLocationEndOfReplacementList,
                Text::kPaste,
                Text::kEmpty);
            break;
        }

        do {
            token = ScanToken(&right);

            if (token == TMarkerInput::marker_) {
                parse_context_.PpError(
                    ppToken.loc_,
                    Text::kUnexpectedLocationEndOfArgument,
                    Text::kPaste,
                    Text::kEmpty);
                return result;
            }

            switch (result) {
            case PP_ATOM_IDENTIFIER: break;
            case '=':
            case '!':
            case '-':
            case '~':
            case '+':
            case '*':
            case '/':
            case '%':
            case '<':
            case '>':
            case '|':
            case '^':
            case '&':
            case PP_ATOM_RIGHT:
            case PP_ATOM_LEFT:
            case PP_ATOM_AND:
            case PP_ATOM_OR:
            case PP_ATOM_XOR:
                snprintf(
                    ppToken.name_,
                    sizeof(ppToken.name_),
                    Text::kStringFormat,
                    atom_strings_.GetString(result));
                snprintf(
                    right.name_,
                    sizeof(right.name_),
                    Text::kStringFormat,
                    atom_strings_.GetString(token));
                break;
            default:
                parse_context_.PpError(
                    ppToken.loc_, Text::kNotSupportedForTheseTokens, Text::kPaste, Text::kEmpty);
                return result;
            }

            const std::size_t length = std::strlen(ppToken.name_);
            const std::size_t added  = std::strlen(right.name_);

            if (length + added > MaxTokenLength) {
                parse_context_.PpError(
                    ppToken.loc_, Text::kCombinedTokensAreTooLong, Text::kPaste, Text::kEmpty);
                return result;
            }

            std::memcpy(ppToken.name_ + length, right.name_, added + 1);

            if (result != PP_ATOM_IDENTIFIER) {
                const int combined = atom_strings_.GetAtom(ppToken.name_);

                if (combined > 0) {
                    result = combined;
                } else {
                    parse_context_.PpError(
                        ppToken.loc_, Text::kCombinedTokenIsInvalid, Text::kPaste, Text::kEmpty);
                }
            }
        } while (PeekContinuedPasting(result));
    }

    return result;
}

/**
 * @brief Rescans a pasted spelling and rejects text that does not form exactly one token.
 *
 * @param spelling Non-null NUL-terminated concatenated token spelling, borrowed during this call.
 * @param ppToken Output token whose source location and leading spacing are preserved.
 * @return Relexed token kind, or PP_ATOM_BAD_TOKEN after recording an invalid-paste error.
 */
int TPPContext::ScanPastedToken(const char* spelling, TPpToken& ppToken) {
    ExpressionScope  numberScope(parse_context_.expression_numbers_);
    const TSourceLoc loc    = ppToken.loc_;
    const bool       space  = ppToken.space_;
    size_t           length = strlen(spelling);
    TInputScanner    scanner(1, &spelling, &length);
    TInputScanner*   previousScanner = parse_context_.GetScanner();
    parse_context_.SetScanner(&scanner);
    auto* input = new TStringInput(this, scanner);
    PushInput(input);
    TPpToken  trailing;
    int       token = input->Scan(&ppToken);
    const int next  = input->Scan(&trailing);
    PopInput();
    parse_context_.SetScanner(previousScanner);
    ppToken.loc_   = loc;
    ppToken.space_ = space;
    if (token == EndOfInput || next != EndOfInput || token == PP_ATOM_BAD_TOKEN ||
        spelling[0] == '/' && (spelling[1] == '*' || spelling[1] == '/')) {
        parse_context_.PpError(
            loc, Text::kCombinedTokenIsInvalid, Text::kPaste, Text::kStringFormat, spelling);
        return PP_ATOM_BAD_TOKEN;
    }

    if (token <= PP_ATOM_MAX_SINGLE) {
        snprintf(ppToken.name_, sizeof(ppToken.name_), Text::kCharacterFormat, token);
    } else if (!ppToken.name_[0]) {
        snprintf(ppToken.name_, sizeof(ppToken.name_), Text::kStringFormat, spelling);
    }

    return token;
}

/**
 * @brief Reports an unterminated conditional group at end of input.
 */
void TPPContext::MissingEndifCheck() {
    if (if_depth_ > 0) {
        parse_context_.PpError(
            parse_context_.GetCurrentLoc(), Text::kMissingEndif, Text::kEmpty, Text::kEmpty);
    }
}

}
