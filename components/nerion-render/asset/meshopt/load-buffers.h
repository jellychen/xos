/**
 * @file load-buffers.h
 * @brief Loads glTF buffers and decodes meshopt-compressed buffer views.
 */

#ifndef NXR_RENDER_ASSET_MESHOPT_LOAD_BUFFERS_H
#define NXR_RENDER_ASSET_MESHOPT_LOAD_BUFFERS_H

#include <cgltf.h>

namespace XOS::Nerion::Detail {

/**
 * @brief Load, decode and validate buffer views before the glTF importer reads accessors.
 * @param file Parsed glTF asset that owns the decoded view bytes until cgltf_free.
 * @param options cgltf options used to load the GLB chunk and any external buffers.
 * @param path UTF-8 file path used to find relative buffer URIs.
 * @throws std::runtime_error If input is unavailable, invalid, or exceeds the decode limit.
 */
void LoadMeshoptBuffers(cgltf_data& file, const cgltf_options& options, const char* path);

}  // namespace XOS::Nerion::Detail
#endif
