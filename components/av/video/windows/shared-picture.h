/**
 * @file shared-picture.h
 * @brief Exports a D3D11 decoder slice for a separate rendering device.
 */

#ifndef XOS_AV_WINDOWS_SHARED_PICTURE_H
#define XOS_AV_WINDOWS_SHARED_PICTURE_H

#include <array>
#include <memory>

struct AVFrame;
struct AVD3D11VADeviceContext;
struct ID3D11Texture2D;

namespace XOS::AV::Detail {

/** @brief Small per-reader cache. Busy textures stay pinned by outstanding frame references. */
using SharedPictures = std::array<std::shared_ptr<ID3D11Texture2D>, 4>;

class RgbaBridge;

/**
 * @brief Check that the texture belongs to the D3D11 context that will process it.
 * @param frame Hardware frame carrying a retained FFmpeg device.
 * @return A borrowed device valid for this frame, or null for an incompatible producer.
 */
[[nodiscard]] const AVD3D11VADeviceContext* PictureDevice(const AVFrame& frame) noexcept;

/** @brief Convert on the decoder GPU for consumers that can only open an RGB NT handle. */
[[nodiscard]] std::shared_ptr<void> ShareRgbaPicture(
    std::shared_ptr<RgbaBridge>& bridge,
    const AVFrame&               frame,
    int                          rotation,
    bool&                        busy);

/**
 * @brief Publish an NV12 or P010 picture on the decoder's queue without accessing CPU pixels.
 * @param pool Surfaces owned by the active decoder.
 * @param frame Original FFmpeg D3D11 array slice.
 * @param busy Set when all pool slots are still in use.
 * @return Borrowed DXGI resource handle kept alive by the returned owner, empty on failure.
 */
[[nodiscard]] std::shared_ptr<void>
ShareD3D11Picture(SharedPictures& pool, const AVFrame& frame, bool& busy);

}  // namespace XOS::AV::Detail

#endif
