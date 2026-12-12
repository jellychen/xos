/**
 * @file lex-test.cc
 * @brief Prints token coordinates for inspection; I/O ownership is separate from lexical scanning.
 */

#include "lexical-cxxwrap.h"
#include <charconv>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

namespace GLSL {

/**
 * @brief Runs the optional JSON-lines inspection CLI using only the public lexer interface.
 * @param argc Argument count including the executable name.
 * @param argv Flags and an optional input filename; stdin is used when the filename is absent.
 * @return Zero for valid tokens, one for lexical errors, or two for CLI/I/O errors.
 */
int LexMain(int argc, char** argv) {
    LexOptions  options;
    std::string filename;
    bool        explicit_version = false;
    for (int i = 1; i < argc; ++i) {
        const std::string_view argument(argv[i]);
        if (argument == "--es") {
            options.profile_ = LexProfile::ESSL;
        } else if (argument == "--trivia") {
            options.emit_trivia_ = true;
        } else if (argument == "--no-directives") {
            options.allow_directives_ = false;
        } else if (argument == "--no-continuations") {
            options.splice_lines_ = false;
        } else if (argument == "--strict-core") {
            options.glslang_compatible_ = false;
        } else if (argument == "--non-vertex") {
            options.vertex_stage_ = false;
        } else if (argument == "--extension" && i + 1 < argc) {
            options.extensions_.Set(LexFindExtension(argv[++i]));
        } else if (argument == "--version" && i + 1 < argc) {
            const std::string_view value(argv[++i]);
            unsigned               version = 0;
            const auto result = std::from_chars(value.data(), value.data() + value.size(), version);
            if (result.ec != std::errc{} || result.ptr != value.data() + value.size() ||
                version > UINT16_MAX) {
                std::cerr << "Invalid version\n";
                return 2;
            }
            options.version_ = static_cast<std::uint16_t>(version);
            explicit_version = true;
        } else if (argument == "--help") {
            std::cout << "Usage: glsl-lex [--es] [--version N] [--trivia] [--no-directives] "
                         "[--no-continuations] [--strict-core] [FILE|-]\n";
            return 0;
        } else if (
            filename.empty() && (argument == "-" || argument.empty() || argument[0] != '-')) {
            filename = argument;
        } else {
            std::cerr << "Unknown argument: " << argument << '\n';
            return 2;
        }
    }

    if (options.profile_ == LexProfile::ESSL && !explicit_version) {
        options.version_ = 320;
    }

    std::ifstream file;
    std::istream* input = &std::cin;
    if (!filename.empty() && filename != "-") {
        file.open(filename, std::ios::binary);
        if (!file) {
            std::cerr << "Cannot open " << filename << '\n';
            return 2;
        }
        input = &file;
    }

    /**
     * @brief The CLI owns one input buffer; the library borrows it and never builds a token vector.
     */
    const std::string source((std::istreambuf_iterator<char>(*input)), {});
    if (input->bad()) {
        std::cerr << "Cannot read input\n";
        return 2;
    }
    LexicalAnalyzer lexer(options);
    lexer.Reset(source);
    for (;;) {
        const auto token = lexer.Next();
        std::cout << "{\"type\":\"" << LexTokenKindName(token.kind_)
                  << "\",\"offset\":" << token.offset_ << ",\"length\":" << token.length_
                  << ",\"line\":" << token.line_ << ",\"line_offset\":" << token.line_offset_
                  << "}\n";
        if (token.kind_ == LexTokenKind::END_OF_INPUT) {
            break;
        }
    }

    return lexer.GetErrorCount() ? 1 : 0;
}

}

/**
 * @brief Provides the language-required global executable entry point.
 * @param argc Argument count.
 * @param argv Arguments forwarded to the namespace-scoped implementation.
 * @return Lexical inspection result.
 */
int main(int argc, char** argv) {
    return GLSL::LexMain(argc, argv);
}
