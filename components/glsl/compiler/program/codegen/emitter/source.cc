/**
 * @file source.cc
 * @brief Coordinates independent textual backends over the typed frontend.
 */

#include "source.h"
#include "../literals.h"
#include "interface.h"
#include "statements.h"

#include <algorithm>
#include <charconv>
#include <span>

namespace XOS::Glsl::Detail::Source {

/**
 * @brief Identifies GLSL dialects with ordinary global interface declarations.
 * @param writer Current translation.
 * @return True for desktop or embedded GLSL.
 */
bool IsGlsl(const Writer& writer) noexcept {
    return writer.target_ == Target::GLSL || writer.target_ == Target::ESSL;
}

/**
 * @brief Checks whether interface variables need attribute and varying spellings.
 * @param writer Current translation.
 * @return True before desktop 130 or ES 300.
 */
bool IsLegacy(const Writer& writer) noexcept {
    return writer.target_ == Target::ESSL ? writer.version_ == 100
                                          : writer.target_ == Target::GLSL && writer.version_ < 130;
}

/**
 * @brief Rejects a construct without publishing incomplete text.
 * @param node Source node.
 * @param message Human-readable constraint.
 * @throws Codegen::Diagnostic Always, with the AST location.
 */
[[noreturn]] void Fail(const IrNode& node, const std::string& message) {
    const auto& loc = node.location_;
    throw Codegen::Diagnostic{
        message,
        loc.name_ ? *loc.name_ : Text::kEmpty,
        loc.string_,
        loc.line_,
        loc.column_,
        node.span_};
}

/**
 * @brief Resolves one required semantic child.
 * @param node Parent node.
 * @param role Required edge.
 * @return Borrowed child.
 * @throws Codegen::Diagnostic If the edge is absent.
 */
const IrNode& Operand(const IrNode& node, Role role) {
    if (const auto* child = node.GetChildTarget(role)) {
        return *child;
    }
    Fail(node, Message::kOperand);
}

/**
 * @brief Returns the type retained on a semantic expression.
 * @param node Typed AST node.
 * @return Borrowed type.
 * @throws Codegen::Diagnostic If a statement is used as a value.
 */
const IrType& TypeOf(const IrNode& node) {
    if (!node.IsTyped()) {
        Fail(node, Message::kTypedExpression);
    }
    return static_cast<const IrTyped&>(node).type_;
}

/**
 * @brief Appends indentation without allocating a temporary string.
 * @param writer Current translation.
 */
void Indent(Writer& writer) {
    writer.text_.append(4 * writer.depth_, Text::kSpace);
}

/**
 * @brief Appends an integer in decimal using stack storage.
 * @param writer Current translation.
 * @param number Signed value including resolver identities.
 */
void Number(Writer& writer, long long number) {
    char       digits[32];
    const auto result = std::to_chars(digits, digits + sizeof(digits), number);
    writer.text_.append(digits, result.ptr);
}

/**
 * @brief Checks profile-specific versions and stage availability before writing a header.
 * @param writer Current translation.
 * @throws Codegen::Diagnostic For an invalid output combination.
 */
static void Header(Writer& writer) {
    const auto& root    = *writer.program_.GetRoot();
    const auto  stage   = writer.program_.GetStage();
    const auto  version = writer.version_;
    const bool  es      = writer.target_ == Target::ESSL;
    if (!IsGlsl(writer)) {
        if (stage != Stage::EShLangVertex && stage != Stage::EShLangFragment &&
            stage != Stage::EShLangCompute) {
            Fail(root, Message::kNativeStage);
        }
        if (writer.target_ == Target::MSL) {
            writer.text_ += Text::kMetalHeader;
        }
        return;
    }

    /*
     * Desktop version 300 does not exist. ES 100 omits the profile suffix.
     */
    constexpr unsigned kDesktop[] = {
        110, 120, 130, 140, 150, 330, 400, 410, 420, 430, 440, 450, 460};
    constexpr unsigned kEmbedded[] = {100, 300, 310, 320};
    const auto         versions =
        es ? std::span<const unsigned>(kEmbedded) : std::span<const unsigned>(kDesktop);
    if (std::find(versions.begin(), versions.end(), version) == versions.end()) {
        Fail(root, Message::kGlslVersion);
    }
    unsigned minimum = es ? 100 : 110;
    switch (stage) {
    case Stage::EShLangVertex:
    case Stage::EShLangFragment:       break;
    case Stage::EShLangCompute:        minimum = es ? 310 : 430; break;
    case Stage::EShLangGeometry:       minimum = es ? 320 : 150; break;
    case Stage::EShLangTessControl:
    case Stage::EShLangTessEvaluation: minimum = es ? 320 : 400; break;
    default:                           Fail(root, Message::kGlslStage);
    }
    if (version < minimum) {
        Fail(root, Message::kStageVersion);
    }
    writer.text_ += Text::kVersionDirective;
    Number(writer, version);
    const auto* directives = writer.program_.GetDirectives();
    if (!es && version >= 150 && directives && directives->GetChild() &&
        directives->GetChild()->GetTarget()) {
        const auto line = writer.program_.GetText(*directives->GetChild()->GetTarget());
        if (line.find(Text::kVersionCommand) != std::string_view::npos &&
            line.find(Text::kCompatibility) != std::string_view::npos) {
            writer.compatibility_ = true;
            writer.text_ += Text::kSpace;
            writer.text_ += Text::kCompatibility;
        }
    }
    writer.text_ += es && version != 100 ? Text::kEsSuffix : Text::kNewline;
    /*
     * A same-profile round trip can reuse the original extension controls.
     * Keep their order and never copy version, macro or line directives.
     */
    if (directives && writer.program_.GetVersion() == int(version) &&
        writer.program_.IsEssl() == es) {
        for (auto* entry = directives->GetChild(); entry; entry = entry->GetSibling()) {
            if (!entry->GetTarget()) {
                continue;
            }
            const auto line = writer.program_.GetText(*entry->GetTarget());
            if (!line.starts_with(Text::kDirectiveMarker)) {
                continue;
            }
            const auto start = line.find_first_not_of(Text::kDirectiveSpace, 1);
            if (start != std::string_view::npos &&
                line.substr(start, line.find_first_of(Text::kDirectiveSpace, start) - start) ==
                    Text::kExtensionCommand) {
                writer.text_ += line;
                writer.text_ += Text::kLineFeed;
            }
        }
    }
    if (es) {
        /*
         * Fragment shaders have no implicit floating-point precision in ES.
         */
        writer.text_ += Text::kDefaultPrecision;
    }
}

/**
 * @brief Checks the AST and dispatches interface and statement lowering.
 * @param program Borrowed typed program.
 * @param target Requested source language.
 * @param version Resolved target version.
 * @param source Caller-owned result preserved on failure.
 * @param diagnostic Optional owned failure report.
 * @return True after committing a complete translation.
 * @throws std::bad_alloc If output allocation fails.
 */
bool Translate(
    const Program&       program,
    Target               target,
    unsigned             version,
    std::string&         source,
    Codegen::Diagnostic* diagnostic) {
    if (const auto error = Program::CheckLink(&program, 1)) {
        if (diagnostic) {
            *diagnostic = {
                error->message_,
                error->file_,
                error->source_index_,
                error->line_,
                error->column_,
                error->span_};
        }
        return false;
    }
    try {
        /*
         * A single growing string owns all generated fragments. No per-node strings are retained.
         */
        Writer writer{program, target, version};
        writer.text_.reserve(1024);
        Header(writer);
        Interfaces(writer);
        if (!IsGlsl(writer)) {
            for (const auto declaration : program) {
                if (declaration.GetKind() == Declaration::Kind::FUNCTION ||
                    declaration.GetKind() == Declaration::Kind::PROTOTYPE) {
                    WriteFunction(writer, declaration);
                }
            }
        }
        source.swap(writer.text_);
        if (diagnostic) {
            *diagnostic = {};
        }
        return true;
    } catch (Codegen::Diagnostic& failure) {
        if (diagnostic) {
            if (failure.file_.empty()) {
                failure.file_ = program.GetSourceName();
            }
            *diagnostic = std::move(failure);
        }
        return false;
    }
}

}
