/**
 * @file program.h
 * @brief Program-scoped compilation and resource ownership.
 */

#ifndef TSCC_PROGRAM_PROGRAM_H
#define TSCC_PROGRAM_PROGRAM_H

#include "source-file.h"
#include "../ast/ir-arena.h"

#include <span>

namespace XOS::TSCC {

/**
 * @brief A pass produces an arena-owned root and borrows its immutable predecessor.
 */
using Pass = const Node* (*)(const Node&, Arena&);

/**
 * @brief Inspect a borrowed raw tree before binding augments its flags.
 */
using ParseObserver = void (*)(const Node&);

/**
 * @brief Single-threaded compiler instance. Independent programs may run concurrently.
 */
class Program {
public:

    /**
     * @brief Select an upstream allocator for compiler pages.
     * @param upstream Resource that must outlive this program.
     */
    explicit Program(std::pmr::memory_resource& upstream = *std::pmr::get_default_resource())
        : pool_(&upstream) {
    }

    /**
     * @brief Compile one file with the default optimization pipeline.
     * @param name Logical path used for diagnostics.
     * @param input UTF-8 source copied into program storage.
     * @return Borrowed file with stable addresses until program destruction.
     * @throws std::runtime_error On preprocessing failure.
     */
    [[nodiscard]] const SourceFile& Compile(std::string_view name, std::string_view input);

    /**
     * @brief Run the specified passes after successful parsing.
     * @param name Source path.
     * @param input UTF-8 source copied into program storage.
     * @param passes Ordered transformations, empty to retain the original tree.
     * @param onParsed Optional synchronous inspection of the unbound tree.
     * @return Borrowed file owned by this program.
     * @throws std::runtime_error On preprocessing failure.
     */
    [[nodiscard]] const SourceFile& Compile(
        std::string_view      name,
        std::string_view      input,
        std::span<const Pass> passes,
        ParseObserver         onParsed = nullptr);

private:

    /**
     * @brief Bulk allocation resource and stable node and file pools in lifetime order.
     */
    std::pmr::monotonic_buffer_resource pool_;
    Arena                               arena_{&pool_};
    std::pmr::deque<SourceFile>         files_{&pool_};
};
}

#endif
