/**
 * @file cached-blur.cc
 * @brief Bounded Gaussian result reuse for immutable source images.
 */

#include "gaussian-blur.h"
#include "../images/image-snapshot.h"

namespace XOS::Picasso {
namespace Detail {

/**
 * @brief One complete filter key and its immutable output.
 */
struct CachedBlur {
    /**
     * @brief Includes both sigmas, edge handling and kernel selection.
     */
    GaussianBlur filter_;

    /**
     * @brief Result at the dimensions of the owning snapshot.
     */
    std::shared_ptr<const Image> raster_;
};

}

/**
 * @brief Filters an immutable source and reuses its most recent matching result within budget.
 * @param source Snapshot that owns the source identity and optional cached result.
 * @return Immutable pixels that remain valid after the source or filter is destroyed.
 */
std::shared_ptr<const Image> GaussianBlur::Apply(const ImageSnapshot& source) const {
#if defined(XOS_PICASSO_COVERAGE_CACHE)
    if (source.filter_cache_bytes_ &&
        source.Raster().Pixels().size_bytes() <= source.filter_cache_bytes_ &&
        !source.filtering_.test_and_set(std::memory_order_acquire)) {
        /**
         * @brief Releases the per-snapshot guard even if allocation or filtering throws.
         * @param flag Guard held by this operation.
         */
        const auto release = [](std::atomic_flag* flag) { flag->clear(std::memory_order_release); };
        const std::unique_ptr<std::atomic_flag, decltype(release)> guard(
            &source.filtering_, release);
        if (source.blurred_ && source.blurred_->filter_ == *this) {
            return source.blurred_->raster_;
        }
        source.blurred_.reset();
        std::shared_ptr<const Image> raster = Apply(source.Raster());
        source.blurred_ = std::make_shared<Detail::CachedBlur>(Detail::CachedBlur{*this, raster});
        return raster;
    }
#endif
    return Apply(source.Raster());
}

/**
 * @brief Writes a matching cached result or filters directly into a destination.
 * @param source Immutable packed raster.
 * @param destination Same-sized native image, possibly strided.
 */
void GaussianBlur::Apply(const ImageSnapshot& source, Image& destination) const {
#if defined(XOS_PICASSO_COVERAGE_CACHE)
    if (source.filter_cache_bytes_ &&
        source.Raster().Pixels().size_bytes() <= source.filter_cache_bytes_ &&
        source.Raster().Width() == destination.Width() &&
        source.Raster().Height() == destination.Height()) {
        Apply(source)->CopyFilterResultTo(destination);
        return;
    }
#endif
    Apply(source.Raster(), destination);
}

}
