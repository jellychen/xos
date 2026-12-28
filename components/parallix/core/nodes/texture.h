/**
 * @file texture.h
 * @brief Build portable texture samples directly in a device graph.
 */

#ifndef PARALLIX_CORE_NODES_TEXTURE_H
#define PARALLIX_CORE_NODES_TEXTURE_H

#include "index.h"
#include "../texture.h"

#include <optional>

namespace XOS::Parallix {

/**
 * @brief Associate texture settings with a graph binding without copying pixels.
 * @param data Packed table or flat f32 input, with levels in increasing order.
 * @param layout Fixed shape, storage format, address modes and filters.
 * @return A scoped texture handle.
 * @throws std::logic_error For invalid layouts, bindings or recording scopes.
 */
[[nodiscard]] Value Texture(Value data, const TextureLayout& layout);

/**
 * @brief Sample one, two or four channels with independent spatial and mip filters.
 * @param texture Handle from Texture.
 * @param coordinates One f32 coordinate per axis in u, v, w order.
 * @param lod Optional f32 level of detail. Negative values select level zero.
 * @return Floating components in channel order.
 * @throws std::logic_error For mismatched coordinate types, rank or handles.
 */
[[nodiscard]] std::vector<Value>
TextureSample(Value texture, std::span<const Value> coordinates, std::optional<Value> lod = {});

/**
 * @brief Sample a texture at an inline list of coordinates.
 * @param texture Handle from Texture.
 * @param coordinates One f32 coordinate per axis in u, v, w order.
 * @param lod Optional f32 level of detail.
 * @return Floating components in channel order.
 * @throws std::logic_error For mismatched coordinate types, rank or handles.
 */
[[nodiscard]] std::vector<Value> TextureSample(
    Value                        texture,
    std::initializer_list<Value> coordinates,
    std::optional<Value>         lod = {});

namespace Detail {

/**
 * @brief Decode the flattened coordinates and optional LOD of a named sampler.
 * @param args Texture handle followed by its coordinates and optional LOD.
 * @return One result per channel.
 * @throws std::logic_error For malformed arguments or recording errors.
 */
[[nodiscard]] std::vector<Value> SampleTextureArguments(std::span<const Value> args);

}  // namespace Detail

}  // namespace XOS::Parallix

#endif
