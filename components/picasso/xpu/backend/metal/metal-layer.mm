/**
 * @file metal-layer.mm
 * @brief Tile-local Gaussian approximation and clipped backdrop restoration.
 */

#include "metal-layer.h"
#include "../../core/paint-source.h"
#include "../../../geometry/pixel-rect.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <numeric>
#include <stdexcept>

namespace XOS::Picasso::Xpu::Detail {

namespace {

/**
 * @brief Pack integer operations and optional straight RGBA rows for both shader stages.
 * @param effects Validated parameters in the same order as the device color adjustment.
 * @param x Horizontal backdrop crop origin.
 * @param y Vertical backdrop crop origin.
 * @param pitch Captured row length in pixels.
 * @return Copied uniform words without borrowed pointers.
 */
std::array<int, 75> ColorSettings(const LayerEffects& effects, int x, int y, int pitch) noexcept {
    std::array<int, 75> settings = {
        effects.saturation_,
        x,
        y,
        pitch,
        int(effects.shifts_[0]),
        int(effects.shifts_[1]),
        int(effects.shifts_[2]),
        effects.gain_,
        effects.bias_,
        effects.alpha_scale_,
        std::bit_cast<int>(effects.shadow_color_),
        int(effects.operation_),
        int(effects.matrix_.has_value())};
    if (effects.matrix_) {
        /*
         * Each row can use the unused integer bits of its accumulator to
         * retain more fractional bits. This prevents a small color product
         * from losing a half unit just before the bias is added.
         */
        for (unsigned row = 0; row < 4; ++row) {
            const unsigned first     = 5 * row;
            double         magnitude = 0;
            for (unsigned i = first; i < first + 5; ++i) {
                const double coefficient = (*effects.matrix_)[i];
                magnitude += std::abs(coefficient);
                settings[13 + i] = std::bit_cast<int>(float(coefficient));
            }
            if (magnitude >= 3.99) {
                continue;
            }

            /*
             * Bits 0 through 3 enable precise rows. One following nibble per
             * row gives its shift relative to the shared 61-bit color grid.
             */
            unsigned guard = 0;
            while (guard < 8 && magnitude < 1.995) {
                magnitude *= 2;
                ++guard;
            }
            settings[33] |= (1 << row) | int(guard << (4 + row * 4));
            const double scale = 0x1p61 * double(1u << guard);
            for (unsigned i = first; i < first + 5; ++i) {
                const auto scaled = static_cast<std::int64_t>((*effects.matrix_)[i] * scale);
                std::memcpy(&settings[34 + i * 2], &scaled, sizeof(scaled));
            }
        }
    }
    return settings;
}

/**
 * @brief Grow a tracked buffer only when its retained capacity is insufficient.
 * @param device Owning device on the layer queue.
 * @param buffer ARC slot, initially nil. Older commands retain previous allocations.
 * @param bytes Required byte count including row padding.
 * @throws std::runtime_error If the device cannot provide the requested storage.
 */
void Reserve(id<MTLDevice> device, id<MTLBuffer> __strong& buffer, NSUInteger bytes) {
    if (buffer.length < bytes) {
        auto next = [device newBufferWithLength:bytes options:MTLResourceStorageModePrivate];
        if (!next) {
            throw std::runtime_error("Metal layer scratch allocation failed");
        }
        buffer = next;
    }
}

#if defined(XOS_PICASSO_COVERAGE_CACHE)
/**
 * @brief Locate all nonzero words without scanning the known interior of each row.
 * @param image Packed or padded premultiplied source borrowed until submission.
 * @return Minimal half-open bounds, empty if every visible pixel is zero.
 */
PixelRect NonzeroBounds(const Image& image) noexcept {
    /*
     * Compare entire transparent spans in libc. Only a newly extended
     * boundary requires finding an individual word in that span.
     */
    static constexpr std::uint32_t kZero[256]{};
    PixelRect                      bounds{image.Width(), image.Height(), 0, 0};
    for (int y = 0; y < image.Height(); ++y) {
        const auto* row  = image.Row(y).data();
        int         left = 0;
        while (left < bounds.left_) {
            const int n = std::min(256, bounds.left_ - left);
            if (std::memcmp(row + left, kZero, n * sizeof(*row))) {
                while (!row[left]) {
                    ++left;
                }
                bounds.left_ = left;
                break;
            }
            left += n;
        }
        if (left == image.Width()) {
            continue;
        }
        int right = image.Width();
        while (right > bounds.right_) {
            const int n = std::min(256, right - bounds.right_);
            if (std::memcmp(row + right - n, kZero, n * sizeof(*row))) {
                while (!row[right - 1]) {
                    --right;
                }
                bounds.right_ = right;
                break;
            }
            right -= n;
        }
        bounds.top_    = std::min(bounds.top_, y);
        bounds.bottom_ = y + 1;
    }
    /*
     * Rows contained horizontally by the accumulated bounds still need
     * an exact lower edge. Walk upward only through the transparent suffix.
     */
    while (!bounds.IsEmpty()) {
        auto row = image.Row(bounds.bottom_ - 1);
        int  x   = bounds.left_;
        while (x < bounds.right_) {
            const int n = std::min(256, bounds.right_ - x);
            if (std::memcmp(row.data() + x, kZero, n * sizeof(*kZero))) {
                return bounds;
            }
            x += n;
        }
        --bounds.bottom_;
    }
    return bounds;
}
#endif

}

/**
 * @brief Create single-sample pipelines with premultiplied foreground blending.
 * @param library Device shader library borrowed during initialization.
 * @param format Parent attachment format.
 * @param fetch Whether the foreground shader composites against the current tile.
 * @param solid Pipeline shared with inline geometry on the parent device.
 * @throws std::runtime_error If compilation or tile support is unavailable.
 */
void MetalLayer::Initialize(
    id<MTLLibrary>             library,
    MTLPixelFormat             format,
    bool                       fetch,
    id<MTLRenderPipelineState> solid) {
    solid_ = solid;
    /*
     * The portable kernel has 128 outputs and at most 192 guard pixels per side.
     */
    static_assert(LayerEffects::halo_ == 128);
    NSError* error = nil;
    auto     gpu   = library.device;
    pack_ = [gpu newComputePipelineStateWithFunction:[library newFunctionWithName:@"PackLayer"]
                                               error:&error];
    if (!pack_) {
        throw std::runtime_error(
            error.localizedDescription.UTF8String ?: "Metal layer unavailable");
    }
    image_ = [gpu newComputePipelineStateWithFunction:[library newFunctionWithName:@"FilterImage"]
                                                error:&error];
    if (!image_) {
        throw std::runtime_error(
            error.localizedDescription.UTF8String ?: "Metal image filters unavailable");
    }
    gaussian_ =
        [gpu newComputePipelineStateWithFunction:[library newFunctionWithName:@"GaussianAxis"]
                                           error:&error];
    if (!gaussian_) {
        throw std::runtime_error(
            error.localizedDescription.UTF8String ?: "Metal convolution unavailable");
    }
    blur_ = [gpu newComputePipelineStateWithFunction:[library newFunctionWithName:@"BlurAxis"]
                                               error:&error];
    if (!blur_ || blur_.maxTotalThreadsPerThreadgroup < 128) {
        throw std::runtime_error(error.localizedDescription.UTF8String ?: "Metal blur unavailable");
    }

    /*
     * Each accelerated workgroup runs four independent 32-lane strips.
     * Retain the portable pipeline if either execution limit is unsuitable.
     */
    if (fetch) {
        /**
         * @brief Compile a strip kernel only when the device supports its group layout.
         * @param name Entry point in the shared effect library.
         * @return Validated pipeline or nil for the portable path.
         */
        const auto makeStrip = [&](NSString* name) -> id<MTLComputePipelineState> {
            auto function = [library newFunctionWithName:name];
            if (function) {
                auto pipeline = [gpu newComputePipelineStateWithFunction:function error:nil];
                if (pipeline.threadExecutionWidth == 32 &&
                    pipeline.maxTotalThreadsPerThreadgroup >= 128) {
                    return pipeline;
                }
            }
            return nil;
        };
        strip_         = makeStrip(@"BlurStrip");
        texture_strip_ = makeStrip(@"BlurAttachment");
    }

    /*
     * The backdrop shader already interpolates the parent. Only standalone
     * foregrounds need fixed-function source-over blending.
     */
    auto descriptor              = [MTLRenderPipelineDescriptor new];
    descriptor.rasterSampleCount = 1;
    descriptor.vertexFunction    = [library newFunctionWithName:@"Expand"];
    auto color                   = descriptor.colorAttachments[0];
    color.pixelFormat            = format;
    descriptor.fragmentFunction  = [library newFunctionWithName:@"RestoreBackdrop"];
    backdrop_                  = [gpu newRenderPipelineStateWithDescriptor:descriptor error:&error];
    color.blendingEnabled      = !fetch;
    color.sourceRGBBlendFactor = MTLBlendFactorOne;
    color.sourceAlphaBlendFactor      = MTLBlendFactorOne;
    color.destinationRGBBlendFactor   = MTLBlendFactorOneMinusSourceAlpha;
    color.destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
    descriptor.fragmentFunction       = [library newFunctionWithName:@"RestoreLayer"];
    layer_ = [gpu newRenderPipelineStateWithDescriptor:descriptor error:&error];
    descriptor.fragmentFunction = [library newFunctionWithName:@"RestoreShadow"];
    shadow_ = [gpu newRenderPipelineStateWithDescriptor:descriptor error:&error];
    descriptor.fragmentFunction = [library newFunctionWithName:@"RestoreTexture"];
    direct_ = [gpu newRenderPipelineStateWithDescriptor:descriptor error:&error];
    if (!backdrop_ || !layer_ || !shadow_ || !direct_) {
        throw std::runtime_error(
            error.localizedDescription.UTF8String ?: "Metal layer unavailable");
    }
}

/**
 * @brief Store a single isolated foreground before the next encoder samples it.
 * @param command Command retaining this target and its parent's target.
 * @param source Borrowed child clear and inline geometry.
 * @param child Private attachment receiving the inline pass.
 * @throws std::runtime_error If the render encoder is unavailable.
 */
void MetalLayer::DrawChild(
    id<MTLCommandBuffer> command,
    const PixelSource&   source,
    id<MTLTexture>       child) const {
    /*
     * An initial clear makes the entire pass independent of previous uses
     * of the attachment. Empty geometry still produces the cleared surface.
     */
    const auto value  = *source.initial_;
    auto       pass   = [MTLRenderPassDescriptor renderPassDescriptor];
    auto       color  = pass.colorAttachments[0];
    color.texture     = child;
    color.loadAction  = MTLLoadActionClear;
    color.storeAction = MTLStoreActionStore;
    color.clearColor  = MTLClearColorMake(
        ((value >> 16) & 255) / 255.,
        ((value >> 8) & 255) / 255.,
        (value & 255) / 255.,
        (value >> 24) / 255.);
    auto encoder = [command renderCommandEncoderWithDescriptor:pass];
    if (!encoder) {
        throw std::runtime_error("Metal child encoder unavailable");
    }
    if (!source.strips_.empty()) {
        [encoder setRenderPipelineState:solid_];
        /*
         * Zero selects direct strips with no trailing placement table.
         */
        const unsigned count = 0;
        [encoder setVertexBytes:&count length:sizeof(count) atIndex:1];
        [encoder setVertexBytes:source.strips_.data() length:source.strips_.size_bytes() atIndex:0];
        [encoder drawPrimitives:MTLPrimitiveTypeTriangleStrip
                    vertexStart:0
                    vertexCount:4
                  instanceCount:source.strips_.size()];
    }
    [encoder endEncoding];
}

/**
 * @brief Read the child texture on the GPU without transferring pixels through the host.
 * @param command Parent's next command buffer.
 * @param texture Private child attachment on the same queue.
 * @param region Origin and extent of the requested plane, or zero for the entire child.
 * @return Tightly packed native BGRA words in a tracked private buffer.
 * @throws std::runtime_error If storage or the compute encoder is unavailable.
 */
id<MTLBuffer> MetalLayer::Capture(
    id<MTLCommandBuffer> command,
    id<MTLTexture>       texture,
    std::array<int, 4>   region) {
    /*
     * An odd crop cannot assume a blit-compatible pitch. A bounded compute
     * dispatch writes contiguous rows directly into the filter's input.
     */
    const std::array<int, 4> full{0, 0, int(texture.width), int(texture.height)};
    if (!region[2]) {
        region = full;
    }
    const NSUInteger width = region[2], height = region[3];
    Reserve(command.device, captured_, width * height * 4);
    if (region == full && width % 64 == 0) {
        /*
         * A naturally aligned texture can be transferred directly, avoiding
         * a compute dispatch and the normalized texture conversion.
         */
        auto blit = [command blitCommandEncoder];
        if (!blit) {
            throw std::runtime_error("Metal layer blit unavailable");
        }
        [blit copyFromTexture:texture
                         sourceSlice:0
                         sourceLevel:0
                        sourceOrigin:MTLOriginMake(0, 0, 0)
                          sourceSize:MTLSizeMake(texture.width, texture.height, 1)
                            toBuffer:captured_
                   destinationOffset:0
              destinationBytesPerRow:texture.width * 4
            destinationBytesPerImage:texture.width * texture.height * 4];
        [blit endEncoding];
        return captured_;
    }
    auto encoder = [command computeCommandEncoder];
    if (!encoder) {
        throw std::runtime_error("Metal layer capture unavailable");
    }
    [encoder setComputePipelineState:pack_];
    [encoder setTexture:texture atIndex:0];
    [encoder setBuffer:captured_ offset:0 atIndex:0];
    [encoder setBytes:region.data() length:sizeof(region) atIndex:1];
    [encoder dispatchThreadgroups:MTLSizeMake((width + 15) / 16, (height + 7) / 8, 1)
            threadsPerThreadgroup:MTLSizeMake(16, 8, 1)];
    [encoder endEncoding];
    return captured_;
}

/**
 * @brief Dispatch independent strips in physical image order.
 * @param command Pending command retaining all tracked resources.
 * @param source Input containing the extended capture or layer pixels.
 * @param destination Final output, allowed to alias source across two axes.
 * @param size Visible width and height in pixels.
 * @param pitch Physical row stride in pixels.
 * @param kernel Resolved nonidentity filter.
 * @param shift Displacement to apply while reading each input axis, in pixels.
 * @param texture Optional first-axis input attachment with a tightly packed logical plane.
 * @param origin Signed attachment coordinate of the first logical pixel.
 * @throws std::runtime_error If allocation or command encoding fails.
 */
void MetalLayer::Filter(
    id<MTLCommandBuffer>              command,
    id<MTLBuffer>                     source,
    id<MTLBuffer>                     destination,
    MTLSize                           size,
    NSUInteger                        pitch,
    const Picasso::Detail::BoxKernel& kernel,
    std::array<int, 2>                shift,
    id<MTLTexture>                    texture,
    std::array<int, 2>                origin) {
    /*
     * Across two axes the tracked intermediate is read only after the first
     * encoder ends. Single-axis operations never need this allocation.
     */
    const bool separate = kernel.horizontal_[0] && kernel.vertical_[0];
    if (separate) {
        Reserve(command.device, scratch_, pitch * size.height * 4);
    }
    for (unsigned axis = 0; axis < 2; ++axis) {
        const auto& windows = axis ? kernel.vertical_ : kernel.horizontal_;
        if (!windows[0]) {
            continue;
        }

        /*
         * The fourth radius word packs a signed sample shift above the edge
         * replication bit. Multiplication keeps negative offsets well defined.
         */
        const unsigned layout[] = {
            unsigned(size.width), unsigned(size.height), unsigned(pitch), axis};
        const int radii[] = {
            windows[0], windows[1], windows[2], 2 * shift[axis] + int(kernel.clamp_)};
        const auto extent = axis ? size.height : size.width;
        const auto lines  = axis ? size.width : size.height;
        /*
         * Each strip consumes the combined halo from both ends before
         * writing its nonoverlapping interior. Wide halos use the portable scan.
         */
        const int    halo     = windows[0] + windows[1] + windows[2];
        const double sigma    = kernel.direct_[axis];
        const auto   pipeline = texture ? texture_strip_ : strip_;
        const bool   compact  = !sigma && pipeline && halo <= 80;
        if (texture && !compact) {
            source = Capture(
                command, texture, {origin[0], origin[1], int(size.width), int(size.height)});
            texture = nil;
        }
        auto encoder = [command computeCommandEncoder];
        if (!encoder) {
            throw std::runtime_error("Metal blur encoder unavailable");
        }
        const int span = compact ? (halo <= 32 ? 128 : 256) - 2 * halo : 128;
        [encoder setComputePipelineState:(sigma ? gaussian_ : compact ? pipeline : blur_)];
        if (texture) {
            [encoder setTexture:texture atIndex:0];
            [encoder setBytes:origin.data() length:sizeof(origin) atIndex:0];
            texture = nil;
        } else {
            [encoder setBuffer:(separate && axis ? scratch_ : source) offset:0 atIndex:0];
        }
        [encoder setBuffer:(separate && !axis ? scratch_ : destination) offset:0 atIndex:1];
        [encoder setBytes:layout length:sizeof(layout) atIndex:2];
        [encoder setBytes:radii length:sizeof(radii) atIndex:3];

        if (sigma) {
            /*
             * Preserve 48 fractional bits without requiring 64-bit shader ALU.
             * Pair symmetric taps in the shader and upload only the positive half.
             */
            [encoder setBytes:weights_.Resolve(sigma)
                       length:(halo + 1) * 4 * sizeof(unsigned)
                      atIndex:4];
            [encoder
                 dispatchThreadgroups:MTLSizeMake((size.width + 15) / 16, (size.height + 7) / 8, 1)
                threadsPerThreadgroup:MTLSizeMake(16, 8, 1)];
            [encoder endEncoding];
            continue;
        }

        /*
         * Schedule neighboring physical columns together on both axes.
         */
        const auto tiles  = (extent + span - 1) / span;
        const auto strips = compact ? (lines + 3) / 4 : lines;
        const auto groups = axis ? MTLSizeMake(strips, tiles, 1) : MTLSizeMake(tiles, strips, 1);
        [encoder dispatchThreadgroups:groups threadsPerThreadgroup:MTLSizeMake(128, 1, 1)];
        [encoder endEncoding];
    }
}

#if defined(XOS_PICASSO_COVERAGE_CACHE)
/**
 * @brief Filter complete solid passes while retaining results with an uncut halo.
 * @param command Command owning the pending restore.
 * @param source Inline strips, parent placement and device filter coefficients.
 * @param child Private attachment to populate only on a cache miss.
 * @return Cached or newly filtered pixels, or nil when the pass cannot be retained.
 * @throws std::runtime_error On filter or texture conversion failure.
 */
id<MTLBuffer> MetalLayer::FilterRectangles(
    id<MTLCommandBuffer> command,
    const PixelSource&   source,
    id<MTLTexture>       child) {
    /*
     * Never read a shadow raster for a private attachment. Only the complete
     * inline stream over transparent black is sufficient to prove equality.
     */
    const int  width = int(child.width), height = int(child.height);
    const auto bytes = child.width * child.height * 4;
    if (!source.initial_ || *source.initial_ != 0 || source.strips_.empty() ||
        bytes > 8 * 1024 * 1024 || bytes < 256 * 1024 || source.strips_.size_bytes() > 4096) {
        return nil;
    }
    const auto&  kernel = *source.layer_->content_;
    const auto   dx     = std::accumulate(kernel.horizontal_.begin(), kernel.horizontal_.end(), 0);
    const auto   dy     = std::accumulate(kernel.vertical_.begin(), kernel.vertical_.end(), 0);
    const double sx = 2.0 / width, sy = -2.0 / height;
    int          x = width, y = height, endX = 0, endY = 0;
    std::array<Instance, 4096 / sizeof(Instance)> normalized;
    std::size_t                                   count = 0;
    for (const auto& band : source.strips_) {
        /*
         * Invert the renderer's pixel mapping, then require an exact forward
         * round trip at every corner. Only complete integer rectangles qualify.
         */
        if (!(band.x_[0] >= -1 && band.x_[0] < band.x_[1] && band.x_[1] <= 1 && band.y_[0] <= 1 &&
              band.y_[0] > band.y_[2] && band.y_[2] >= -1) ||
            band.coverage_ != 0xffffffffu) {
            return nil;
        }
        const int left   = int(std::round((double(band.x_[0]) + 1) / sx));
        const int top    = int(std::round((double(band.y_[0]) - 1) / sy));
        const int right  = int(std::round((double(band.x_[1]) + 1) / sx));
        const int bottom = int(std::round((double(band.y_[2]) - 1) / sy));
        if (right <= left || bottom <= top) {
            return nil;
        }
        for (int i = 0; i < 4; ++i) {
            if (band.x_[i] != float((i & 1 ? right : left) * sx - 1) ||
                band.y_[i] != float((i & 2 ? bottom : top) * sy + 1)) {
                return nil;
            }
        }
        x                   = std::min(x, left);
        y                   = std::min(y, top);
        endX                = std::max(endX, right);
        endY                = std::max(endY, bottom);
        normalized[count++] = {
            {float(left),  float(right)},
            { float(top), float(bottom)},
            band.color_
        };
    }
    /*
     * Omit only the common offset. Order, overlap, dimensions, source colors
     * and both coefficient sets must still agree before reusing a result.
     */
    for (std::size_t i = 0; i < count; ++i) {
        for (int edge = 0; edge < 2; ++edge) {
            normalized[i].x_[edge] -= x;
            normalized[i].y_[edge] -= y;
        }
    }
    /*
     * Keep the full convolution support. Moving an edge-clipped layer can
     * reveal samples that were invisible when this plane was produced.
     */
    const int  columns = endX - x + 2 * dx, rows = endY - y + 2 * dy;
    const auto storage = NSUInteger(columns) * rows * 4;
    if (storage > 8 * 1024 * 1024) {
        return nil;
    }
    placement_ = {source.x_ + x - dx, source.y_ + y - dy, columns, rows};
    if (rectangle_command_ && rectangle_command_.status == MTLCommandBufferStatusCompleted &&
        rectangle_width_ == columns && rectangle_height_ == rows &&
        rectangle_kernel_.horizontal_ == kernel.horizontal_ &&
        rectangle_kernel_.vertical_ == kernel.vertical_ &&
        rectangle_kernel_.direct_ == kernel.direct_ && rectangles_.size() == count &&
        !std::memcmp(rectangles_.data(), normalized.data(), count * sizeof(Instance))) {
        return rectangle_pixels_;
    }
    /*
     * Tracked resources order pending readers on the same queue. A command
     * that fails before commit cannot make a new entry eligible for reuse.
     */
    rectangle_command_ = nil;
    Reserve(command.device, rectangle_pixels_, storage);
    DrawChild(command, source, child);
    Filter(
        command,
        nil,
        rectangle_pixels_,
        MTLSizeMake(columns, rows, 1),
        columns,
        kernel,
        {},
        child,
        {x - dx, y - dy});
    rectangles_.assign(normalized.begin(), normalized.begin() + count);
    rectangle_kernel_  = kernel;
    rectangle_width_   = columns;
    rectangle_height_  = rows;
    rectangle_command_ = command;
    return rectangle_pixels_;
}

/**
 * @brief Retain one isolated, translation-independent blur before composition.
 * @param command Current encoder owner on this layer's serial queue.
 * @param source Foreground raster and placement in parent coordinates.
 * @param kernel Transparent three-box filter for each active axis.
 * @return Complete padded result or nil if retention is not appropriate.
 * @throws std::runtime_error If dispatch fails after the retained entry is invalidated.
 */
id<MTLBuffer> MetalLayer::FilterTranslated(
    id<MTLCommandBuffer>              command,
    const PixelSource&                source,
    const Picasso::Detail::BoxKernel& kernel) {
    /*
     * Limit retention to two 8 MiB planes. Never stall the queue to make
     * a cache hit possible, and never publish work abandoned before commit.
     */
    constexpr NSUInteger kPixels = 2 * 1024 * 1024;
    const auto&          image   = source.image_;
    const NSUInteger     area    = NSUInteger(image.Width()) * image.Height();
    if (area < 64 * 1024 || area > kPixels) {
        return nil;
    }
    if (producer_ && producer_.status != MTLCommandBufferStatusCompleted) {
        if (producer_.status != MTLCommandBufferStatusError &&
            producer_.status != MTLCommandBufferStatusNotEnqueued) {
            return nil;
        }
        producer_ = nil;
    }
    const auto bounds = NonzeroBounds(image);
    if (bounds.IsEmpty()) {
        return nil;
    }
    /*
     * Include both halos even if they cross the current layer crop. Later
     * translations can reveal those samples. The original mesh clips the
     * output at composition, independently of this input normalization.
     */
    const auto&      h       = kernel.horizontal_;
    const auto&      v       = kernel.vertical_;
    const int        dx      = std::accumulate(h.begin(), h.end(), 0);
    const int        dy      = std::accumulate(v.begin(), v.end(), 0);
    const int        columns = bounds.right_ - bounds.left_, rows = bounds.bottom_ - bounds.top_;
    const int        width = columns + 2 * dx, height = rows + 2 * dy;
    const NSUInteger count = NSUInteger(width) * height;
    if (count > kPixels || (columns == image.Width() && rows == image.Height())) {
        return nil;
    }
    const auto               bytes    = count * sizeof(std::uint32_t);
    const auto               rowBytes = NSUInteger(columns) * sizeof(std::uint32_t);
    const std::array<int, 4> placement{
        source.x_ + bounds.left_ - dx, source.y_ + bounds.top_ - dy, width, height};
    if (producer_ && width == cached_width_ && height == cached_height_ &&
        h == cached_kernel_.horizontal_ && v == cached_kernel_.vertical_ &&
        kernel.direct_ == cached_kernel_.direct_) {
        /*
         * The padding is known zero by construction. Compare the complete
         * remaining rectangle, including holes and partially transparent pixels.
         */
        const auto* input = static_cast<const std::uint32_t*>(cached_input_.contents);
        int         y     = 0;
        for (; y < rows; ++y) {
            const auto* row = image.Row(bounds.top_ + y).data() + bounds.left_;
            if (std::memcmp(row, input + (y + dy) * width + dx, rowBytes)) {
                break;
            }
        }
        if (y == rows) {
            placement_ = placement;
            return cached_output_;
        }
    }
    /*
     * The producer has completed. Later draws may still read the private
     * output, whose hazards Metal tracks on this queue. No later reader
     * needs the host-visible input, so its storage can be repopulated now.
     */
    producer_ = nil;
    if (cached_input_.length < bytes) {
        cached_input_ = [command.device newBufferWithLength:bytes
                                                    options:MTLResourceStorageModeShared];
    }
    if (cached_output_.length < bytes) {
        cached_output_ = [command.device newBufferWithLength:bytes
                                                     options:MTLResourceStorageModePrivate];
    }
    if (!cached_input_ || !cached_output_) {
        return nil;
    }
    auto* input = static_cast<std::uint32_t*>(cached_input_.contents);
    /*
     * Only clear the halo. The interior is entirely replaced, including
     * any holes, before a device command is allowed to read the plane.
     */
    std::fill_n(input, dy * width, 0u);
    for (int y = 0; y < rows; ++y) {
        const auto* row    = image.Row(bounds.top_ + y).data() + bounds.left_;
        auto*       packed = input + (y + dy) * width;
        std::fill_n(packed, dx, 0u);
        std::memcpy(packed + dx, row, rowBytes);
        std::fill_n(packed + dx + columns, dx, 0u);
    }
    std::fill_n(input + (rows + dy) * width, dy * width, 0u);
    Filter(command, cached_input_, cached_output_, MTLSizeMake(width, height, 1), width, kernel);
    cached_kernel_ = kernel;
    cached_width_  = width;
    cached_height_ = height;
    producer_      = command;
    placement_     = placement;
    return cached_output_;
}
#endif

/**
 * @brief Preserve the byte boundary after each source-space image operation.
 * @param command Pending serial command with tracked memory hazards.
 * @param source Immutable image size and prevalidated stages.
 * @param pixels Packed upload writable after the previous slot fence.
 * @return Buffer containing the last stage in native channel order.
 * @throws std::runtime_error When a compute encoder or buffer cannot be created.
 */
id<MTLBuffer> MetalLayer::ProcessImage(
    id<MTLCommandBuffer> command,
    const PixelSource&   source,
    id<MTLBuffer>        pixels) {
    const int     width  = source.image_.Width();
    const int     height = source.image_.Height();
    const auto    size   = MTLSizeMake(width, height, 1);
    id<MTLBuffer> active = pixels;
    for (const auto& step : source.paint_->steps_) {
        if (step.content_ && !step.shadow_color_) {
            /*
             * A two-axis filter already holds the horizontal result in scratch.
             * Alternate buffers only when a single axis would overwrite its input.
             */
            auto output = active;
            if (!step.content_->horizontal_[0] || !step.content_->vertical_[0]) {
                Reserve(command.device, captured_, size.width * size.height * 4);
                output = active == pixels ? captured_ : pixels;
            }
            Filter(command, active, output, size, width, *step.content_);
            active = output;
            continue;
        }
        const auto settings = ColorSettings(step, 0, 0, 0);
        const bool shadow   = step.shadow_color_ != 0;
        if (shadow) {
            Reserve(command.device, filtered_, (size.width + 1) * (size.height + 1) * 4);
        }
        /*
         * A shadow first pads the input, then samples its tinted, blurred mask.
         * A pure color transform is pointwise and uses a single dispatch.
         */
        for (int phase = shadow ? 1 : 0; phase <= (shadow ? 2 : 0); ++phase) {
            const bool pad      = phase == 1;
            const auto target   = MTLSizeMake(width + pad, height + pad, 1);
            const int  layout[] = {
                width,
                height,
                phase,
                int(step.content_.has_value()),
                step.shift_[0],
                step.shift_[1],
                std::bit_cast<int>(step.fraction_[0]),
                std::bit_cast<int>(step.fraction_[1])};
            auto encoder = [command computeCommandEncoder];
            if (!encoder) {
                throw std::runtime_error("Metal image encoder unavailable");
            }
            [encoder setComputePipelineState:image_];
            [encoder setBuffer:active offset:0 atIndex:0];
            [encoder setBuffer:(shadow ? filtered_ : active) offset:0 atIndex:1];
            [encoder setBytes:settings.data() length:sizeof(settings) atIndex:2];
            [encoder setBytes:layout length:sizeof(layout) atIndex:3];
            [encoder dispatchThreadgroups:MTLSizeMake(
                                              (target.width + 15) / 16, (target.height + 7) / 8, 1)
                    threadsPerThreadgroup:MTLSizeMake(16, 8, 1)];
            [encoder endEncoding];
            if (pad && step.content_) {
                Filter(
                    command, filtered_, filtered_, target, width + 1, *step.content_, step.shift_);
            }
        }
    }
    return active;
}

/**
 * @brief Capture the required parent halo and run both filters without CPU readback.
 * @param command Command scheduled after any pending clear or earlier geometry.
 * @param target Parent surface, in native BGRA order.
 * @param source Borrowed layer details and parent-relative crop.
 * @param pixels Foreground upload whose slot is protected by the submission fence.
 * @param child Private layer attachment or nil for a packed image input.
 * @return Filtered foreground, or nil when the parent can sample the child directly.
 * @throws std::runtime_error If the GPU cannot capture or filter a layer.
 */
id<MTLBuffer> MetalLayer::Prepare(
    id<MTLCommandBuffer> command,
    id<MTLTexture>       target,
    const PixelSource&   source,
    id<MTLBuffer>        pixels,
    id<MTLTexture>       child) {
#if defined(XOS_PICASSO_COVERAGE_CACHE)
    placement_ = {};
#endif
    const auto& effects = *source.layer_;
    const int   width = source.image_.Width(), height = source.image_.Height();
    /*
     * Only an inline clear describes the complete foreground. A previously
     * flushed child can have pixels even when its pending stream is empty.
     */
    empty_foreground_ = child && source.initial_ == 0u && source.strips_.empty();
    if (effects.backdrop_) {
        /*
         * Crop only beyond the combined support. Edge extension is therefore
         * observable solely where the capture touches the parent boundary.
         */
        const auto& h     = effects.backdrop_->horizontal_;
        const auto& v     = effects.backdrop_->vertical_;
        const int   dx    = std::accumulate(h.begin(), h.end(), 0);
        const int   dy    = std::accumulate(v.begin(), v.end(), 0);
        x_                = std::min(dx, source.x_);
        y_                = std::min(dy, source.y_);
        const int columns = x_ + width + std::min(dx, int(target.width) - source.x_ - width);
        const int rows    = y_ + height + std::min(dy, int(target.height) - source.y_ - height);
        /*
         * A fetch-capable pass already has the unfiltered parent at each
         * fragment. Read the first axis directly from the target and keep
         * a tight pitch even if that axis requires a packed fallback.
         */
        const bool direct = texture_strip_ && (dx || dy);
        pitch_            = direct ? columns : (columns + 63) & ~63;
        const auto bytes  = NSUInteger(pitch_) * rows * 4;
        if (dx || dy) {
            Reserve(command.device, filtered_, bytes);
        }
        if (!direct) {
            Reserve(command.device, original_, bytes);
            auto blit = [command blitCommandEncoder];
            if (!blit) {
                throw std::runtime_error("Metal backdrop encoder unavailable");
            }
            [blit copyFromTexture:target
                             sourceSlice:0
                             sourceLevel:0
                            sourceOrigin:MTLOriginMake(source.x_ - x_, source.y_ - y_, 0)
                              sourceSize:MTLSizeMake(columns, rows, 1)
                                toBuffer:original_
                       destinationOffset:0
                  destinationBytesPerRow:pitch_ * 4
                destinationBytesPerImage:bytes];
            [blit endEncoding];
        }
        Filter(
            command,
            direct ? nil : original_,
            filtered_,
            MTLSizeMake(columns, rows, 1),
            pitch_,
            *effects.backdrop_,
            {},
            direct ? target : nil,
            {source.x_ - x_, source.y_ - y_});
        if (empty_foreground_) {
            /*
             * Spatial filtering preserves transparent black. Supply a valid
             * binding while the restore shader synthesizes that input before
             * color adjustment, which may still generate visible alpha.
             */
            return (dx || dy) ? filtered_ : original_;
        }
    }
    if (child) {
#if defined(XOS_PICASSO_COVERAGE_CACHE)
        if (effects.content_ && !effects.backdrop_ && !effects.content_->clamp_) {
            if (auto retained = FilterRectangles(command, source, child)) {
                return retained;
            }
        }
#endif
        /*
         * The retained plane already represents the whole child on a hit.
         * Otherwise encode pending geometry before either kind of sampling.
         */
        if (source.initial_) {
            DrawChild(command, source, child);
        }
        if (!effects.content_) {
            return effects.backdrop_ ? Capture(command, child) : nil;
        }
        pixels = nil;
    }
    if (!effects.content_) {
        return pixels;
    }

    /*
     * Reuse the fenced upload after the first axis finishes reading it.
     * A lone axis needs a distinct output to avoid racing neighboring tiles.
     */
    const auto& kernel = *effects.content_;
#if defined(XOS_PICASSO_COVERAGE_CACHE)
    /*
     * Backdrops use parent coordinates and clamped borders depend on the
     * viewport. Only an isolated, zero-extended source commutes with translation.
     */
    if (!source.attachment_ && !effects.backdrop_ && !kernel.clamp_) {
        if (auto result = FilterTranslated(command, source, kernel)) {
            /*
             * The retained plane includes both halos. Displace its origin
             * after lookup so any shadow offset can share the same alpha.
             */
            placement_[0] += effects.shift_[0];
            placement_[1] += effects.shift_[1];
            return result;
        }
    }
#endif
    auto result = pixels;
    if (effects.shadow_color_ || !kernel.horizontal_[0] || !kernel.vertical_[0]) {
        Reserve(command.device, foreground_, NSUInteger(width) * height * 4);
        result = foreground_;
    } else if (child) {
        Reserve(command.device, captured_, NSUInteger(width) * height * 4);
        result = captured_;
    }
    Filter(
        command,
        pixels,
        result,
        MTLSizeMake(width, height, 1),
        width,
        kernel,
        effects.shift_,
        child);
    return result;
}

/**
 * @brief Bind the sampled layer and any previously filtered parent pixels.
 * @param encoder Active single-sample render encoder.
 * @param effects Resolved operations for this invocation.
 * @param direct Read a child texture instead of a packed filter result.
 */
void MetalLayer::Bind(id<MTLRenderCommandEncoder> encoder, const LayerEffects& effects, bool direct)
    const noexcept {
    /*
     * The foreground and its placement use the same bindings as ordinary sources.
     */
#if defined(XOS_PICASSO_COVERAGE_CACHE)
    if (placement_[2]) {
        [encoder setFragmentBytes:placement_.data() length:sizeof(placement_) atIndex:1];
    }
#endif
    auto settings = ColorSettings(effects, x_, y_, pitch_);
    settings[74]  = empty_foreground_;
    [encoder setFragmentBytes:settings.data() length:sizeof(settings) atIndex:2];
    if (effects.backdrop_) {
        [encoder setRenderPipelineState:backdrop_];
        [encoder setFragmentBuffer:original_ offset:0 atIndex:3];
        const auto& blur     = *effects.backdrop_;
        const bool  identity = !blur.horizontal_[0] && !blur.vertical_[0];
        [encoder setFragmentBuffer:(identity ? original_ : filtered_) offset:0 atIndex:4];
    } else if (direct) {
        [encoder setRenderPipelineState:direct_];
    } else {
        [encoder setRenderPipelineState:(effects.shadow_color_ ? shadow_ : layer_)];
    }
}

}
