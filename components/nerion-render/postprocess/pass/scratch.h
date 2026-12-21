/**
 * @file scratch.h
 * @brief Shared intermediate allocation for the ordered post-process stack.
 */

#ifndef NXR_RENDER_POSTPROCESS_SCRATCH_H
#define NXR_RENDER_POSTPROCESS_SCRATCH_H

#include "../../core/pixel-size.h"

#include <span>

namespace XOS::Nerion::Detail {

struct Frame;

/**
 * @brief Acquire a compatible transient target disjoint from this stage's live images.
 * @param frame Frame being recorded.
 * @param size Physical texture extent.
 * @param hdr Selects floating-point color storage.
 * @param occupied Image indices that must remain available to this stage.
 * @return Index into the frame attachment table.
 */
[[nodiscard]] unsigned
AcquireScratch(Frame& frame, PixelSize size, bool hdr, std::span<const unsigned> occupied);

}  // namespace XOS::Nerion::Detail
#endif
