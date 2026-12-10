/**
 * @file metal.mm
 * @brief Tests shared Metal output using a host-created queue and textures.
 */

#include "../../../components/nerion/isolated.h"
#include "../../../components/nerion/scene/camera/perspective.h"
#include "../../../components/nerion/scene/mesh.h"
#include "../../../components/nerion/scene/scene.h"

#import <Metal/Metal.h>

#include <array>
#include <cstdint>
#include <iostream>
#include <stdexcept>

namespace {

using namespace XOS::Nerion;

/**
 * @brief Allocate a shareable RGBA8 destination with Metal's native BGRA storage.
 * @param device Host device that owns the renderer's queue.
 * @param size Texture dimensions in pixels.
 * @return Host texture supporting render attachments and sampling.
 */
id<MTLTexture> MakeTexture(id<MTLDevice> device, PixelSize size) {
    auto* descriptor =
        [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                           width:size.width_
                                                          height:size.height_
                                                       mipmapped:NO];
    descriptor.storageMode = MTLStorageModeShared;
    descriptor.usage       = MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
    return [device newTextureWithDescriptor:descriptor];
}

/**
 * @brief Submit a consumer on the same queue and inspect a single copied test pixel.
 * @param queue Host queue with all previous renderer commands already committed.
 * @param texture Destination previously passed to the renderer.
 * @return Center pixel in native BGRA order.
 */
std::array<std::uint8_t, 4> ReadCenter(id<MTLCommandQueue> queue, id<MTLTexture> texture) {
    id<MTLBuffer>             result  = [queue.device newBufferWithLength:256
                                                     options:MTLResourceStorageModeShared];
    id<MTLCommandBuffer>      command = [queue commandBuffer];
    id<MTLBlitCommandEncoder> copy    = [command blitCommandEncoder];
    [copy copyFromTexture:texture
                     sourceSlice:0
                     sourceLevel:0
                    sourceOrigin:MTLOriginMake(texture.width / 2, texture.height / 2, 0)
                      sourceSize:MTLSizeMake(1, 1, 1)
                        toBuffer:result
               destinationOffset:0
          destinationBytesPerRow:256
        destinationBytesPerImage:256];
    [copy endEncoding];
    [command commit];

    /*
     * The test synchronizes its own read. The renderer's submission stays asynchronous.
     */
    [command waitUntilCompleted];
    if (command.status != MTLCommandBufferStatusCompleted) {
        throw std::runtime_error("Host Metal consumer failed");
    }
    const auto* pixel = static_cast<const std::uint8_t*>(result.contents);
    return {pixel[0], pixel[1], pixel[2], pixel[3]};
}

/**
 * @brief Describe the native image exposed by the host.
 * @param texture Host-owned Metal destination.
 * @param size Destination extent in pixels.
 * @return GPU image descriptor consumed by RenderToTexture.
 */
HostTexture Describe(id<MTLTexture> texture, PixelSize size) {
    return HostTexture::Metal((__bridge void*)texture, size);
}

}

/**
 * @brief Verify offscreen rendering, composition, resize and native ownership independently of UI.
 * @return Zero when the host textures contain the expected native color.
 */
int main() {
    @autoreleasepool {
        try {
            id<MTLCommandQueue> queue = [MTLCreateSystemDefaultDevice() newCommandQueue];
            if (!queue) {
                throw std::runtime_error("No Metal queue");
            }

            constexpr PixelSize firstSize{35, 27};
            constexpr PixelSize secondSize{59, 37};
            id<MTLTexture>      first  = MakeTexture(queue.device, firstSize);
            id<MTLTexture>      second = MakeTexture(queue.device, secondSize);
            Scene               scene;
            PerspectiveCamera   camera;
            camera.position_.z_ = 4;
            auto mesh           = scene.CreateChild<Mesh>(
                Geometry::Box(),
                MeshBasicMaterial{
                              {1, 0, 0, 1}
            });
            SceneView view{scene, camera};

            {
                Isolated renderer{
                    IsolatedOptions{
                                    .transparent_background_ = true,
                                    .host_                   = HostGraphics::Metal((__bridge void*)queue)}
                };

                /*
                 * The single SceneView uses a retained output. The empty second View
                 * uses the direct color attachment and checks premultiplied transparent clear.
                 */
                renderer.RenderToTexture(view, Describe(first, firstSize));
                renderer.RenderToTexture(Describe(second, secondSize), 2.0f);
                if (ReadCenter(queue, first) != std::array<std::uint8_t, 4>{0, 0, 255, 255} ||
                    ReadCenter(queue, second) != std::array<std::uint8_t, 4>{0, 0, 0, 0}) {
                    throw std::runtime_error("Host Metal textures differ from the rendered Views");
                }

                /*
                 * Render the same retained View at a new extent before dropping the renderer.
                 */
                mesh->visible_ = false;
                renderer.RenderToTexture(scene, camera, Describe(second, secondSize), 2.0f);
            }
            if (ReadCenter(queue, second) != std::array<std::uint8_t, 4>{0, 0, 0, 0}) {
                throw std::runtime_error("Host Metal output did not survive renderer destruction");
            }
            std::cout << "NERION_HOST_METAL_PASSED\n";
            return 0;
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
            return 1;
        }
    }
}
