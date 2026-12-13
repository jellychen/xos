/**
 * @file program.cc
 * @brief Sequence preprocessing, scanning, parsing and optimization.
 */

#include "program.h"
#include "pipeline.h"
#include "../compiler-strings.h"
#include "../lexical/lex-scanner.h"
#include "../parser/sp-parser.h"
#include "../opt/constant-fold.h"

#include <algorithm>
#include <stdexcept>

namespace XOS::TSCC {

namespace {
/**
 * @brief Attach invocation positions before any pass replaces syntax.
 * @param node Parsed subtree.
 * @param source Expanded source and its input range table.
 */
void MapOrigins(Node& node, const Source& source) {
    node.origin_ = source.Trace(node.first_);
    node.limit_  = source.Trace(node.last_, true);
    for (auto* child : node.Children()) {
        MapOrigins(*child, source);
    }
}
}

/**
 * @brief Compile with safe integer folding.
 * @param name Logical source path.
 * @param input UTF-8 source.
 * @return Program-owned unit.
 * @throws std::runtime_error On preprocessing failure.
 */
const SourceFile& Program::Compile(std::string_view name, std::string_view input) {
    constexpr Pass kPasses[] = {FoldConstants};
    return Compile(name, input, kPasses);
}

/**
 * @brief Retain each input, map syntax locations and optimize only valid trees.
 * @param name Logical source path.
 * @param input UTF-8 source.
 * @param passes Borrowed ordered optimization functions.
 * @param onParsed Optional synchronous observer before binding.
 * @return Program-owned unit valid until program destruction.
 * @throws std::runtime_error On preprocessing failure or invalid pass results.
 */
const SourceFile& Program::Compile(
    std::string_view      name,
    std::string_view      input,
    std::span<const Pass> passes,
    ParseObserver         onParsed) {
    using Detail::Stage;

    /*
     * The graph is sorted once at compile time. Only the current root changes between
     * transformations. Original text and previously returned files remain stable.
     */
    constexpr auto kOrder  = Detail::Pipeline();
    auto&          file    = files_.emplace_back(name, input, &pool_);
    Node*          root    = nullptr;
    const auto     matches = [name](std::string_view suffix) { return name.ends_with(suffix); };

    for (const auto stage : kOrder) {
        switch (stage) {
        case Stage::PREPROCESS: Preprocess(file.input_, file.source_); break;

        case Stage::SCAN:
            Scan(
                file.source_.text_,
                file.tokens_,
                true,
                false,
                std::ranges::any_of(Strings::kJsxFiles, matches));
            break;

        case Stage::PARSE: {
            /*
             * Declaration files start in ambient context even without a declare modifier.
             */
            const auto marker = name.rfind(Strings::kDeclarationMarker);
            const bool ambient =
                std::ranges::any_of(Strings::kDeclarations, matches) ||
                (name.ends_with(Strings::kTypeScriptSuffix) && marker != name.npos &&
                 name.find_first_of(
                     Strings::kPathSeparators, marker + Strings::kDeclarationMarker.size()) ==
                     name.size() - Strings::kTypeScriptSuffix.size());
            Parser parser(
                file.tokens_,
                arena_,
                file.diagnostics_,
                ambient,
                std::ranges::any_of(Strings::kJsxFiles, matches),
                std::ranges::any_of(Strings::kJavaScriptFiles, matches),
                file.source_.text_);
            root = parser.Parse();
            if (onParsed) {
                onParsed(*root);
            }
            parser.Bind(*root);
            file.original_ = file.optimized_ = root;
            break;
        }

        case Stage::MAP_ORIGINS: MapOrigins(*root, file.source_); break;

        case Stage::MAP_DIAGNOSTICS:
            for (auto& error : file.diagnostics_) {
                error.origin_ = file.source_.Trace(error.origin_);
            }
            break;

        case Stage::OPTIMIZE:
            if (!file.diagnostics_.empty()) {
                break;
            }

            for (const auto pass : passes) {
                if (!pass) {
                    throw std::runtime_error(Strings::kMissingPass);
                }

                file.optimized_ = pass(*file.optimized_, arena_);
                if (!file.optimized_) {
                    throw std::runtime_error(Strings::kMissingRoot);
                }
            }
            break;
        }
    }

    return file;
}

}
