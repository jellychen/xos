/**
 * @file tile-fft.h
 * @brief Transform one or more rows of complex f32 samples per workgroup.
 */

#ifndef PARALLIX_CORE_NODES_TILE_FFT_H
#define PARALLIX_CORE_NODES_TILE_FFT_H

#include "tile.h"
#include "vector2.h"

namespace XOS::Parallix {

/**
 * @brief Compute a forward complex FFT with a negative exponential.
 * @param value Two f32 registers or matching shared tiles shaped as batches of rows.
 * @return Unscaled frequency planes in natural order, preserving the input shape.
 * @throws std::logic_error For invalid shapes, divergent participation or non-f32 components.
 * @details All lanes participate. Assign the result to replace the input tile.
 */
[[nodiscard]] Vector2 TileFft(const Vector2& value);

/**
 * @brief Compute the inverse complex FFT with a positive exponential.
 * @param value Two f32 registers or matching shared frequency tiles with a batch axis.
 * @return Unscaled samples. A round trip multiplies by the last extent, 64 for registers.
 * @throws std::logic_error For invalid shapes, divergent participation or non-f32 components.
 */
[[nodiscard]] Vector2 TileIfft(const Vector2& value);

}  // namespace XOS::Parallix

#endif
