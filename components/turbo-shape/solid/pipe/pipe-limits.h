/**
 * @file pipe-limits.h
 * @brief Shares the control and sampling limits of pipe operations.
 * @details Adapted from SolidCore form_pipe. See solid/NOTICE.
 */

#ifndef TS_SOLID_PIPE_PIPE_LIMITS_H
#define TS_SOLID_PIPE_PIPE_LIMITS_H

#include <cstddef>

namespace XOS::TS::Solid {

namespace Detail {

/**
 * @brief Terminal distance at which two source paths share a node.
 */
inline constexpr double kPipeJoin = 1.e-7;

/**
 * @brief Maximum number of authored points for a single input batch.
 */
inline constexpr std::size_t kPipeSamples = 32768;

/**
 * @brief Maximum number of ordered chains per network.
 */
inline constexpr std::size_t kPipePaths = 128;

/**
 * @brief Maximum number of controls in a complete assembled cage.
 */
inline constexpr std::size_t kPipeControls = 40000;

/**
 * @brief Maximum number of quads in a complete assembled cage.
 */
inline constexpr std::size_t kPipeFaces = 30000;

}

}

#endif
