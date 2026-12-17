/**
 * @file unwrap-data.h
 * @brief Owns a construction session, its edge constraints and independent charts.
 */

#ifndef TS_UNFOLD_UNWRAP_DATA_H
#define TS_UNFOLD_UNWRAP_DATA_H

#include "corner.h"

#include <unordered_set>

namespace XOS::TS::Detail {

/**
 * @brief Owns construction buffers and independent UV islands for one solve.
 */
struct UnwrapData {
    /**
     * @brief Corner indices in polygon order.
     */
    std::vector<Corner> corners_;

    /**
     * @brief Offsets in storage order.
     */
    std::vector<int> offsets_{0};

    /**
     * @brief Face keys in storage order.
     */
    std::vector<UV::Key> face_keys_;

    /**
     * @brief Submitted.
     */
    std::unordered_set<UV::Key> submitted_;

    /**
     * @brief Seams.
     */
    std::unordered_set<std::uint64_t> seams_;

    /**
     * @brief Charts in storage order.
     */
    std::vector<Chart> charts_;

    /**
     * @brief Aspect.
     */
    float aspect_ = 1;

    /**
     * @brief Failed.
     */
    size_t failed_ = 0;

    /**
     * @brief Skipped.
     */
    size_t skipped_ = 0;

    /**
     * @brief Flag controlling constructed.
     */
    bool constructed_ = false;

    /**
     * @brief Flag controlling solved.
     */
    bool solved_ = false;
};

/**
 * @brief Packs the two endpoint indices into one undirected edge identifier.
 * @param a First operand.
 * @param b Second operand.
 * @return Edge key.
 */
inline std::uint64_t EdgeKey(std::uint32_t a, std::uint32_t b) {
    return (std::uint64_t(std::min(a, b)) << 32) | std::max(a, b);
}

/**
 * @brief Builds the charts.
 * @param input Input.
 * @param fillHoles Flag controlling fill holes.
 * @param topologyFromUvs Flag controlling topology from uvs.
 */
void BuildCharts(UnwrapData& input, bool fillHoles, bool topologyFromUvs);
}

#endif
