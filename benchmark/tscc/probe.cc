/**
 * @file probe.cc
 * @brief Emit comparable syntax records for the independent tsc test harness.
 */

#include "../../components/tscc/compiler/program/program.h"
#include "../../components/tscc/compiler/lexical/lex-scanner.h"

#include "../../components/tscc/compiler/ast/nodes/ir-binary-expression.h"
#include "../../components/tscc/compiler/ast/nodes/ir-source-file.h"

#include <stdexcept>
#include <iostream>
#include <iterator>

namespace {
using namespace XOS::TSCC;

/**
 * @brief Emit a subtree in preorder with child counts to preserve its structure.
 * @param node Root being inspected.
 * @param stage Parsed or optimized output selector.
 * @param compact Emit only the official structural fields for bulk comparison.
 */
void Write(const Node& node, char stage, bool compact = false) {
    if (node.kind_ == Kind::BINARY_EXPRESSION) {
        const auto& binary = dynamic_cast<const IR::BinaryExpression&>(node);
        if (!binary.Left() || !binary.Right() || !binary.Operator()) {
            throw std::logic_error("Missing operand");
        }
    }
    if (node.kind_ == Kind::SOURCE_FILE && !dynamic_cast<const IR::SourceFile*>(&node)) {
        throw std::logic_error("Invalid root type");
    }
    std::cout << stage << ' ' << int(node.kind_) << ' ' << static_cast<std::ptrdiff_t>(node.pos_)
              << ' ' << static_cast<std::ptrdiff_t>(node.start_) << ' '
              << static_cast<std::ptrdiff_t>(node.end_) << ' ' << node.flags_ << ' '
              << node.Children().size();
    if (!compact) {
        std::cout << ' ' << node.origin_ << ' ' << node.limit_ << ' '
                  << (node.kind_ == Kind::NUMERIC_LITERAL ? node.text_ : std::string_view{});
    }
    std::cout << '\n';
    for (const auto* child : node.Children()) {
        if (child->Parent() != &node) {
            throw std::logic_error("Invalid parent link");
        }
        Write(*child, stage, compact);
    }
}
}

/**
 * @brief Read a UTF-8 fixture from standard input and report both syntax trees.
 * @param argc Number of command line arguments.
 * @param argv Logical filename and optional --ast switch for the official corpus.
 * @return Zero after successful compilation or one on a preprocessing error.
 */
int main(int argc, char** argv) {
    try {
        const std::string      text(std::istreambuf_iterator<char>(std::cin), {});
        Program                program;
        const std::string_view name = argc > 1 ? argv[1] : "test.ts";

        /*
         * Official fixtures have no macro stage. Reject any unrequested source mutation
         * before comparing the original tree against the independent reference parser.
         */
        if (argc == 3 && std::string_view(argv[2]) == "--ast") {
            const auto& file = program.Compile(name, text, {}, [](const Node& raw) {
                Write(raw, 'A', true);
                std::cout << "BOUND\n";
            });
            if (std::string_view(file.source_.text_) != text) {
                throw std::logic_error("Preprocessing changed official input");
            }
            Write(*file.original_, 'A', true);
            for (const auto& error : file.diagnostics_) {
                std::cout << "D " << error.code_ << ' ' << error.start_ << ' ' << error.end_
                          << '\n';
            }
            return 0;
        }

        const auto&             file = program.Compile(name, text);
        std::pmr::vector<Token> raw;
        Scan(
            file.source_.text_,
            raw,
            false,
            true,
            file.name_.ends_with(".tsx") || file.name_.ends_with(".jsx"));
        for (const auto& token : raw) {
            std::cout << "T " << int(token.kind_) << ' ' << token.start_ << ' ' << token.end_
                      << '\n';
        }
        for (const auto& error : file.diagnostics_) {
            std::cout << "D " << error.code_ << ' ' << error.start_ << ' ' << error.end_ << '\n';
        }
        Write(*file.original_, 'A');
        Write(*file.optimized_, 'O');
        std::cout << "SOURCE\n" << file.source_.text_;
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what();
        return 1;
    }
}
