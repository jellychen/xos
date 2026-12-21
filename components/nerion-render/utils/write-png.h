/**
 * @file write-png.h
 * @brief Writes a composited RGBA image as a portable PNG.
 */

#ifndef NXR_RENDER_UTILS_WRITE_PNG_H
#define NXR_RENDER_UTILS_WRITE_PNG_H

#include "../core/image.h"

#include <filesystem>

namespace XOS::Nerion::Detail {

/**
 * @brief Write premultiplied readback as straight-alpha RGBA8 with its output transfer tag.
 */
void WritePng(const Image& image, const std::filesystem::path& path, bool srgb);

}  // namespace XOS::Nerion::Detail
#endif
