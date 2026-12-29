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

/**
 * @brief One lazily created Core Video cache per Metal context.
 */
class MetalVideoImporter final : public VideoImporter {
public:

    /**
     * @brief Register with the same device as the window's Ganesh context.
     * @param context Context for the current operation.
     * @param device Native device for this operation.
     */
    MetalVideoImporter(GrDirectContext& context, id<MTLDevice> device);

    /**
     * @brief Borrow the luma and chroma planes as read-only Metal textures.
     * @param surface Native or rendering surface.
     * @param info Metadata for the current operation.
     * @return Imported image, or null when this path cannot handle the frame.
     */
    sk_sp<SkImage> Import(
        const std::shared_ptr<const AV::VideoSurface>& surface,
        const SkYUVAInfo&                              info) override;

private:

    /**
     * @brief Window's actual Metal device.
     */
    id<MTLDevice> device_;

    /**
     * @brief One owner per live picture.
     */
    std::shared_ptr<sk_cfp<CVMetalTextureCacheRef>> cache_;
};

}  // namespace XOS::UI::Detail

#endif
