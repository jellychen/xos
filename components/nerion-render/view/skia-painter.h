/**
 * @file skia-painter.h
 * @brief Signature shared by application painters and the GPU Skia pass.
 */

#ifndef NXR_RENDER_VIEW_SKIA_PAINTER_H
#define NXR_RENDER_VIEW_SKIA_PAINTER_H

#include <functional>

class SkCanvas;

namespace XOS::Nerion {

/**
 * @brief Paint the current layer in logical pixels while its native canvas is borrowed.
 */
using SkiaPainter = std::function<void(SkCanvas&)>;

}  // namespace XOS::Nerion
#endif
