/**
 * @file sp-depth.h
 * @brief Bounds recursive productions on malformed and unusually nested input.
 */

#ifndef GLSL_SP_DEPTH_H
#define GLSL_SP_DEPTH_H

#include <cstddef>

namespace GLSL {

/**
 * @brief Releases one nesting entry when a grammar call returns or fails.
 */
class ParserDepth final {
public:

    /**
     * @brief Enters an already validated nesting level.
     * @param depth Mutable recursion counter.
     */
    explicit ParserDepth(std::size_t& depth) noexcept : depth_(depth) {
        ++depth_;
    }

    /**
     * @brief Exits the current recursive production.
     */
    ~ParserDepth() {
        --depth_;
    }

    ParserDepth(const ParserDepth&)            = delete;
    ParserDepth& operator=(const ParserDepth&) = delete;

private:

    /**
     * @brief Counter owned by the current parse.
     */
    std::size_t& depth_;
};

}

#endif
