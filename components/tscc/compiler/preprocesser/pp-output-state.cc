/**
 * @file pp-output-state.cc
 * @brief Formats a preprocessing stream using compact, allocation-free synchronization metadata.
 */

#include "pp-strings.h"

#include "pp-output-state.h"
#include "pp-tokens.h"

#include <string_view>

namespace XOS::TSCC::PP {

/**
 * @brief Protects decoded literal contents from being interpreted a second time.
 * @param output Owning source buffer.
 * @param value Borrowed decoded payload.
 * @param escape Whether to produce safe lexical spelling.
 */
void PpAppendStringPayload(std::string& output, const char* value, bool escape) {
    if (!escape) {
        output += value;
        return;
    }

    for (; *value != '\0'; ++value) {
        const auto byte = static_cast<unsigned char>(*value);
        if (byte < 32 || byte >= 127) {
            const char octal[] = {
                '\\',
                static_cast<char>('0' + (byte >> 6)),
                static_cast<char>('0' + ((byte >> 3) & 7)),
                static_cast<char>('0' + (byte & 7))};
            output.append(octal, sizeof(octal));
        } else {
            if (byte == '"' || byte == '\\') {
                output += '\\';
            }

            output += static_cast<char>(byte);
        }
    }
}

/**
 * @brief Retains borrowed scanner and destination references for one preprocessing request.
 * @param scanner Root source scanner.
 * @param output Output text owned by the request context.
 * @param escape_strings Whether to quote payload bytes for lexical consumers.
 * @param separate_pragmas Whether the output is consumed by a downstream parser.
 */
PPOutputState::PPOutputState(
    TInputScanner& scanner,
    std::string&   output,
    bool           escape_strings,
    bool           separate_pragmas)
    : scanner_(scanner),
      output_(output),
      escape_strings_(escape_strings),
      separate_pragmas_(separate_pragmas) {
}

/**
 * @brief Resets line tracking when scanning advances to another physical source fragment.
 * @return Whether the physical source identity changed.
 */
bool PPOutputState::SynchronizeSource() {
    const int source = scanner_.GetLastValidSourceIndex();

    if (source == source_) {
        return false;
    }

    if (source_ != -1 || line_ != 0) {
        output_ += '\n';
    }

    source_ = source;
    line_   = -1;

    return true;
}

/**
 * @brief Updates the physical source and line before the directive callback appends text.
 * @param line Directive's logical line.
 */
void PPOutputState::SynchronizeDirective(int line) {
    SynchronizeSource();
    AdvanceLine(line);
}

/**
 * @brief Appends source newlines without changing a caller-supplied line-control interpretation.
 * @param line Logical destination line.
 * @return Whether line synchronization advanced.
 */
bool PPOutputState::AdvanceLine(int line) {
    const bool changed = line_ < line;

    while (line_ < line) {
        if (line_ > 0) {
            output_ += '\n';
        }

        ++line_;
    }

    if (pending_directive_break_) {
        /*
         * A bare CR terminates a directive without advancing the reference's line counter.
         * Its -E text can concatenate that directive with the next token on the same line.
         */
        if (output_.back() != '\n') {
            output_ += '\n';
            token_ = -1;
        }
        pending_directive_break_ = false;
    }

    return changed;
}

/**
 * @brief Reconstructs token spacing and leading byte columns while borrowing each spelling.
 * @param kind Preprocessing token kind.
 * @param token Current token spelling and logical coordinates.
 */
void PPOutputState::Token(int kind, const TPpToken& token) {
    const bool source_changed = SynchronizeSource();
    const bool line_changed   = AdvanceLine(token.loc_.line_);

    if (line_changed && token.loc_.column_ > 1) {
        output_.append(static_cast<std::size_t>(token.loc_.column_ - 1), ' ');
    }

    if (!source_changed && !line_changed && token_ != -1) {
        constexpr std::string_view before = Text::kNoSpaceBefore;
        constexpr std::string_view after  = Text::kNoSpaceAfter;

        if (kind == '(') {
            if (token_ != PP_ATOM_IDENTIFIER || control_identifier_) {
                output_ += ' ';
            }
        } else if (
            before.find(static_cast<char>(kind)) == std::string_view::npos &&
            after.find(static_cast<char>(token_)) == std::string_view::npos) {
            output_ += ' ';
        }
    }

    token_ = kind;

    if (kind == PP_ATOM_IDENTIFIER) {
        const std::string_view name(token.name_);
        control_identifier_ = name == Text::kIf || name == Text::kFor || name == Text::kWhile ||
                              name == Text::kSwitch;
        output_.append(name.data(), name.size());
    } else if (kind == PP_ATOM_CONST_STRING) {
        output_ += '"';
        PpAppendStringPayload(output_, token.name_, escape_strings_);
        output_ += '"';
    } else {
        output_ += token.name_;
    }
}

/**
 * @brief Retains a version callback without prematurely appending its following newline.
 * @param line Directive line.
 * @param version Numeric language version.
 * @param profile Optional explicit profile.
 */
void PPOutputState::Version(int line, int version, const char* profile) {
    SynchronizeDirective(line);
    output_ += Text::kVersionPrefix;
    output_ += std::to_string(version).c_str();

    if (profile) {
        output_ += ' ';
        output_ += profile;
    }
    pending_directive_break_ = separate_pragmas_;
}

/**
 * @brief Emits one extension callback while retaining its source-order position.
 * @param line Directive line.
 * @param name Case-sensitive extension name.
 * @param behavior Requested behavior.
 */
void PPOutputState::Extension(int line, const char* name, const char* behavior) {
    SynchronizeDirective(line);
    output_ += Text::kExtensionPrefix;
    output_ += name;
    output_ += Text::kExtensionSeparator;
    output_ += behavior;
    pending_directive_break_ = separate_pragmas_;
}

/**
 * @brief Applies line-control synchronization separately from physical source identity.
 * @param current Directive line before the change.
 * @param next Requested logical line.
 * @param has_file Whether a source identity was explicitly supplied.
 * @param file Numeric source identity.
 * @param name Optional named source identity.
 * @param sets_next Whether the language applies the number to the next physical line.
 */
void PPOutputState::Line(
    int         current,
    int         next,
    bool        has_file,
    int         file,
    const char* name,
    bool        sets_next) {
    SynchronizeDirective(current);
    output_ += Text::kLinePrefix;
    output_ += std::to_string(next).c_str();

    if (has_file) {
        output_ += ' ';

        if (name) {
            output_ += '"';
            output_ += name;
            output_ += '"';
        } else {
            output_ += std::to_string(file).c_str();
        }
    }

    output_ += '\n';
    line_ = static_cast<std::int64_t>(next) + (sets_next ? 0 : 1);
}

/**
 * @brief Emits pragma callback text with optional token separators.
 * @param line Directive line.
 * @param operands Borrowed pragma operands.
 */
void PPOutputState::Pragma(int line, const TVector<TString>& operands) {
    SynchronizeDirective(line);
    output_ += Text::kPragmaPrefix;

    bool first = true;
    for (const auto& operand : operands) {
        if (separate_pragmas_ && !first) {
            output_ += ' ';
        }
        output_.append(operand.data(), operand.size());
        first = false;
    }
    pending_directive_break_ = separate_pragmas_;
}

/**
 * @brief Retains the callback for an active error directive in partial output.
 * @param line Directive line.
 * @param message Collected directive body.
 */
void PPOutputState::Error(int line, const char* message) {
    SynchronizeDirective(line);
    output_ += Text::kErrorPrefix;
    output_ += message;
    pending_directive_break_ = separate_pragmas_;
}

}
