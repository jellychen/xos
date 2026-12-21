/**
 * @file metal-video-importer.h
 * @brief Imports Core Video planes into a window's own Metal device.
 */

#ifndef XOS_UI_METAL_VIDEO_IMPORTER_H
#define XOS_UI_METAL_VIDEO_IMPORTER_H

#include "../../../../renderer/video/video-importer.h"

#include "include/ports/SkCFObject.h"

#import <CoreVideo/CoreVideo.h>
#import <Metal/Metal.h>

namespace XOS::UI::Detail {

/** @brief One lazily created Core Video cache per Metal context. */
class MetalVideoImporter final : public VideoImporter {
public:

    /** @brief Register with the same device as the window's Ganesh context. */
    MetalVideoImporter(GrDirectContext& context, id<MTLDevice> device);

    /** @brief Borrow the luma and chroma planes as read-only Metal textures. */
    sk_sp<SkImage> Import(
        const std::shared_ptr<const AV::VideoSurface>& surface,
        const SkYUVAInfo&                              info) override;

private:

    id<MTLDevice>                                   device_;  ///< Window's actual Metal device.
    std::shared_ptr<sk_cfp<CVMetalTextureCacheRef>> cache_;   ///< One owner per live picture.
};

}  // namespace XOS::UI::Detail

#endif
