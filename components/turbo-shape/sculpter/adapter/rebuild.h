/**
 * @file rebuild.h
 * @brief Budgeted sparse reconstruction of a polygon soup.
 */
#ifndef TS_SCULPTER_ADAPTER_REBUILD_H
#define TS_SCULPTER_ADAPTER_REBUILD_H

#include <glm/mat3x3.hpp>
#include <memory>
#include <stop_token>

namespace XOS::TS {
class Soup;

namespace Surface {
class Mesh;
}
}

namespace XOS::TS::Sculpter {

/** @brief Private, checked candidate and the actual cell spacing used for it. */
struct RebuildResult {
    enum class Error {
        NONE,
        INVALID,
        OPEN,
        BUDGET,
        EXTRACTION,
        CHANNELS
    };
    std::shared_ptr<Surface::Mesh> mesh_;
    float                          spacing_  = 0;
    Error                          error_    = Error::INVALID;
    bool                           filtered_ = false;
};

/**
 * @brief Sample a sparse distance field with bounded resolution and deterministic grid retries.
 * @param soup World-scaled input, supporting either packed polygons or explicit face starts.
 * @param spacing Requested cell spacing in the same units as the input.
 * @param closeOpen Permit sampling an open input. Every successful output is closed.
 * @param fillCavities Use exterior flooding to fill enclosed cavities.
 * @param stop Cancellation discards the private candidate.
 * @param toLocal Positive-determinant transform from field coordinates to object space.
 * @return Empty candidate on failure. The input is never modified.
 */
[[nodiscard]] RebuildResult Rebuild(
    const Soup&     soup,
    float           spacing,
    bool            closeOpen,
    bool            fillCavities = false,
    std::stop_token stop         = {},
    glm::mat3       toLocal      = glm::mat3(1.f));
}
#endif
