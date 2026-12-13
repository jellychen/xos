/**
 * @file pipeline.h
 * @brief Compile-time dependency graph for source processing and optimization.
 */

#ifndef TSCC_PROGRAM_PIPELINE_H
#define TSCC_PROGRAM_PIPELINE_H

#include <array>
#include <cstdint>

namespace XOS::TSCC::Detail {

/**
 * @brief Bit values identify completed stages and encode prerequisite edges.
 */
enum class Stage : std::uint8_t {
    /**
     * @brief Expand macros and establish the source map.
     */
    PREPROCESS = 1,

    /**
     * @brief Scan expanded source.
     */
    SCAN = 2,

    /**
     * @brief Build the original typed tree.
     */
    PARSE = 4,

    /**
     * @brief Resolve generated ranges to original file offsets.
     */
    MAP_ORIGINS = 8,

    /**
     * @brief Resolve diagnostics independently of tree traversal.
     */
    MAP_DIAGNOSTICS = 16,

    /**
     * @brief Apply the ordered pass chain only after both mapping steps.
     */
    OPTIMIZE = 32,
};

/**
 * @brief Topologically sort the fixed stage graph during compilation.
 * @return Execution order with no runtime scheduling or allocation.
 */
consteval auto Pipeline() {
    /*
     * Each stage waits for every bit in its prerequisite mask.
     */
    constexpr auto kParse = static_cast<unsigned>(Stage::PARSE);
    constexpr auto kMapped =
        static_cast<unsigned>(Stage::MAP_ORIGINS) | static_cast<unsigned>(Stage::MAP_DIAGNOSTICS);
    constexpr std::pair<Stage, unsigned> kEdges[] = {
        {       Stage::OPTIMIZE,                                  kMapped},
        {Stage::MAP_DIAGNOSTICS,                                   kParse},
        {    Stage::MAP_ORIGINS,                                   kParse},
        {          Stage::PARSE,       static_cast<unsigned>(Stage::SCAN)},
        {           Stage::SCAN, static_cast<unsigned>(Stage::PREPROCESS)},
        {     Stage::PREPROCESS,                                        0},
    };

    /*
     * A round with no ready stage means a cycle or an unregistered dependency.
     */
    std::array<Stage, std::size(kEdges)> order{};
    unsigned                             completed = 0;
    size_t                               count     = 0;
    while (count < order.size()) {
        const auto before = count;
        for (auto [stage, required] : kEdges) {
            const auto bit = static_cast<unsigned>(stage);
            if (!(completed & bit) && (completed & required) == required) {
                order[count++] = stage;
                completed |= bit;
            }
        }
        if (before == count) {
            throw Stage::PREPROCESS;
        }
    }
    return order;
}

}

#endif
