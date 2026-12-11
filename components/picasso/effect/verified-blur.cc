/**
 * @file verified-blur.cc
 * @brief Reuses a bounded blur result after checking mutable source pixels for changes.
 */

#include "gaussian-blur.h"
#include "blur-workspace.h"
#include "../opt/row-match.h"

#include <cstring>
#include <functional>
#include <optional>

namespace XOS::Picasso {
namespace Detail {

/**
 * @brief Holds one complete input and result for repeated filtering of a mutable image.
 */
struct VerifiedBlur {
    /**
     * @brief Allocates tightly packed source and output storage with independent lifetimes.
     * @param width Image columns.
     * @param height Image rows.
     */
    VerifiedBlur(int width, int height) : result_(width, height, 0) {
    }

    /**
     * @brief One exact reference row for a repeated raster, or a packed copy of every row.
     */
    std::unique_ptr<Image> source_;

    /**
     * @brief Committed generation for a caller using pixel-change notifications.
     */
    std::uint64_t generation_ = 0;

    /**
     * @brief Filtered pixels retained independently of any writable output alias.
     */
    Image result_;

    /**
     * @brief Parameters of the last complete result. Empty during refresh.
     */
    std::optional<GaussianBlur> filter_;

    /**
     * @brief Calls to bypass after a changed pixel invalidates a previously stable image.
     */
    unsigned cooldown_ = 0;
};

}

namespace {

/**
 * @brief Samples five visible words to avoid admitting continuously changing frames.
 * @param input Current source pixels, including a possible physical row stride.
 * @return Nonzero admission hint. Equality never establishes a cache hit.
 */
std::uint64_t AdmissionHint(const Image& input) noexcept {
    const auto    top    = input.Row(0);
    const auto    middle = input.Row(input.Height() / 2);
    const auto    bottom = input.Row(input.Height() - 1);
    std::uint64_t hint   = top.front();
    for (const auto word : {top.back(), middle[middle.size() / 2], bottom.front(), bottom.back()}) {
        hint = (hint ^ word) * 1099511628211ull;
    }
    return hint | 1;
}

}

/**
 * @brief Checks mutable source pixels and reuses the most recent equal filtered contents.
 * @param source Image owning the budget, admission hint and retained pixels.
 * @param destination Destination written on a hit or newly admitted result.
 * @param workspace Scratch used when computing a new result.
 * @return True if processing is complete, false if the caller should filter directly.
 */
bool GaussianBlur::ApplyVerified(const Image& source, Image& destination, BlurWorkspace& workspace)
    const {
    const auto words        = static_cast<std::size_t>(source.Width()) * source.Height();
    const auto generation   = source.pixel_generation_;
    const auto bytesPerWord = sizeof(std::uint32_t) * (generation ? 1 : 2);
    if (!words || words > source.filter_cache_bytes_ / bytesPerWord || &source == &destination ||
        source.Width() != destination.Width() || source.Height() != destination.Height() ||
        source.filtering_.test_and_set(std::memory_order_acquire)) {
        return false;
    }

    /**
     * @brief Releases the source guard on normal return and exception unwinding.
     * @param flag Acquired nonblocking guard.
     */
    const auto release = [](std::atomic_flag* flag) { flag->clear(std::memory_order_release); };
    const std::unique_ptr<std::atomic_flag, decltype(release)> guard(&source.filtering_, release);
    if (generation) {
        const auto                            input  = source.Pixels();
        const auto                            output = std::as_const(destination).Pixels();
        const std::less<const std::uint32_t*> before;
        if (before(input.data(), output.data() + output.size()) &&
            before(output.data(), input.data() + input.size())) {
            source.filter_hint_ = 0;
            if (source.verified_blur_) {
                source.verified_blur_->filter_.reset();
            }
            return false;
        }
    }
    if (sigma_x_ == 0 && sigma_y_ == 0) {
        return false;
    }
    const auto hint = generation ? generation : AdmissionHint(source);
    if (source.filter_hint_ != hint) {
        source.filter_hint_ = hint;
        return false;
    }
    if (!source.verified_blur_) {
        source.verified_blur_ =
            std::make_shared<Detail::VerifiedBlur>(source.Width(), source.Height());
    }
    auto& cached = *source.verified_blur_;
    if (cached.cooldown_) {
        --cached.cooldown_;
        return false;
    }
    if (cached.filter_ && *cached.filter_ == *this) {
        if (generation ? cached.generation_ == generation
                       : Detail::MatchesSavedPixels(source, *cached.source_)) {
            cached.result_.CopyFilterResultTo(destination);
            return true;
        }
        cached.filter_.reset();
        if (!generation) {
            cached.cooldown_ = 3;
            return false;
        }
    }
    /*
     * Invalidate before writing. An allocation failure in a convolution pass
     * must never expose a partially prepared result on a later call.
     */
    cached.filter_.reset();
    if (generation) {
        Apply(source, cached.result_, workspace);
    } else {
        /*
         * Store just one row when it exactly describes the full input. High-entropy
         * images usually fail the second-row check immediately.
         */
        const auto first = source.Row(0);
        const bool repeated =
            source.Height() > 1 &&
            std::memcmp(first.data(), source.Row(1).data(), first.size_bytes()) == 0 &&
            Detail::PixelsMatchRow(source.Pixels(), source.StridePixels(), source.Height(), first);
        const auto rows = repeated ? 1 : source.Height();
        if (!cached.source_ || cached.source_->Height() != rows) {
            cached.source_ = std::make_unique<Image>(source.Width(), rows, 0);
        }
        if (repeated) {
            std::memcpy(cached.source_->Pixels().data(), first.data(), first.size_bytes());
        } else {
            source.CopyTo(*cached.source_);
        }
        Apply(repeated ? source : *cached.source_, cached.result_, workspace);
    }
    cached.generation_ = generation;
    cached.filter_     = *this;
    cached.result_.CopyTo(destination);
    return true;
}

}
