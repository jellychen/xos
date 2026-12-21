/**
 * @file texture-atlas.cc
 * @brief Place Forward material images in format-compatible pages without resampling.
 */

#include "texture-atlas.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <type_traits>

namespace XOS::Nerion::Detail {
namespace {

using Source = std::shared_ptr<const Texture>;

/**
 * @brief Baseline maximum two-dimensional texture extent requested by portable forward targets.
 */
constexpr int kEdge = 8192;

/**
 * @brief Arrange one encoding in horizontal shelves, starting new pages when needed.
 * @param sources Images sorted by decreasing height.
 * @param width Requested shelf width, at least the largest source width.
 * @param origins Output page and top-left coordinates, in source order.
 * @param extents Scratch storage for the occupied area of each available page.
 * @return Number of occupied pages or zero if the allocation failed.
 */
int Place(
    std::span<const Source> sources,
    int                     width,
    std::span<glm::ivec3>   origins,
    std::span<PixelSize>    extents) {
    std::fill(extents.begin(), extents.end(), PixelSize{});
    int page = 0, x = 0, y = 0;
    for (std::size_t i = 0; i < sources.size(); ++i) {
        const auto size = sources[i]->GetImage().size_;
        if (x + size.width_ > width) {
            x = 0;
            y = extents[page].height_;
        }
        if (y + size.height_ > kEdge) {
            ++page;
            x = y = 0;
        }
        if (page >= int(extents.size())) {
            return 0;
        }
        origins[i] = {page, x, y};
        x += size.width_;
        auto& bounds   = extents[page];
        bounds.width_  = std::max(bounds.width_, x);
        bounds.height_ = std::max(bounds.height_, y + size.height_);
    }
    return page + 1;
}

/**
 * @brief Copy source rows into a single unfiltered page, preserving alpha and HDR bits.
 * @tparam T One RGBA component in the original pixel format.
 * @param size Occupied bounds of the page.
 * @param sources Images assigned to this page.
 * @param origins Locations within the page, in source order.
 * @return Texture ready for lazy upload.
 */
template <class T>
Source
CopyPage(PixelSize size, std::span<const Source> sources, std::span<const glm::ivec3> origins) {
    if (sources.size() == 1) {
        return sources.front();
    }
    std::vector<T> pixels(std::size_t(size.width_) * size.height_ * 4);
    for (std::size_t i = 0; i < sources.size(); ++i) {
        const auto src    = sources[i]->PixelBytes();
        const auto extent = sources[i]->GetImage().size_;
        const auto stride = extent.width_ * 4 * sizeof(T);
        const auto offset = origins[i];
        for (int row = 0; row < extent.height_; ++row) {
            auto* dst = pixels.data() + ((offset.z + row) * size.width_ + offset.y) * 4;
            std::memcpy(dst, src.data() + row * stride, stride);
        }
    }
    if constexpr (std::is_same_v<T, std::uint16_t>) {
        return Texture::FromRgba16f(size, std::move(pixels));
    } else {
        return std::make_shared<Texture>(
            Image{size, std::move(pixels)}, sources.front()->ColorSpace());
    }
}

}

/**
 * @brief Bind small sets directly and cache larger sets in linear, sRGB or half-float pages.
 * @param images Unique immutable sources without coordinate overrides.
 * @throws std::length_error If the page count or extent exceeds the device request.
 */
ForwardTextureAtlas::ForwardTextureAtlas(std::span<const Source> images) {
    std::array<std::vector<Source>, 3> formats;
    for (std::size_t i = 0; i < images.size(); ++i) {
        const auto& image = images[i];
        const auto  size  = image->GetImage().size_;
        if (size.width_ > kEdge || size.height_ > kEdge) {
            throw std::length_error("Forward material image exceeds 8192 texels per axis");
        }
        if (images.size() <= pages_.size()) {
            pages_[i] = image;
            origins_.emplace(image.get(), glm::ivec3{int(i), 0, 0});
        } else {
            formats[image->IsRgba16f() ? 2 : int(image->ColorSpace())].push_back(image);
        }
    }
    int slot = 0;
    for (auto& group : formats) {
        if (group.empty()) {
            continue;
        }
        std::stable_sort(group.begin(), group.end(), [](const Source& a, const Source& b) {
            return a->GetImage().size_.height_ > b->GetImage().size_.height_;
        });
        int           width = 0;
        std::uint64_t area  = 0;
        for (const auto& image : group) {
            const auto size = image->GetImage().size_;
            width           = std::max(width, size.width_);
            area += size.width_ * size.height_;
        }
        width = std::max(width, int(std::ceil(std::sqrt(double(area)))));
        std::vector<glm::ivec3>  positions(group.size());
        std::array<PixelSize, 4> extents{};
        auto                     available = std::span{extents}.subspan(slot);
        int                      count = Place(group, std::min(width, kEdge), positions, available);
        if (count != 1 && width < kEdge) {
            count = Place(group, kEdge, positions, available);
        }
        if (!count) {
            throw std::length_error("Forward material exceeds four 8192x8192 texture pages");
        }
        std::size_t start = 0;
        for (int page = 0; page < count; ++page) {
            auto end = start;
            while (end < group.size() && positions[end].x == page) {
                const auto p = positions[end];
                origins_.emplace(group[end].get(), glm::ivec3{slot, p.y, p.z});
                ++end;
            }
            const auto batch   = std::span{group}.subspan(start, end - start);
            const auto offsets = std::span{positions}.subspan(start, end - start);
            const auto size    = available[page];
            pages_[slot++]     = group.front()->IsRgba16f()
                                     ? CopyPage<std::uint16_t>(size, batch, offsets)
                                     : CopyPage<std::uint8_t>(size, batch, offsets);
            start              = end;
        }
    }
}

}
