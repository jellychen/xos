/**
 * @file path-subdivision.cc
 * @brief Reuses bounded immutable polylines before the general path intersection sweep.
 */

#include "path-subdivision.h"

#include <algorithm>
#include <atomic>

namespace XOS::Picasso::Detail {

#if defined(XOS_PICASSO_COVERAGE_CACHE)
namespace {

/*
 * Single-thread libc++ builds omit the shared pointer atomic operations.
 * The worker switch alone says nothing about concurrent application readers.
 */
#if defined(_LIBCPP_HAS_NO_THREADS) || (defined(_LIBCPP_HAS_THREADS) && !_LIBCPP_HAS_THREADS)
#define XOS_PICASSO_SINGLE_THREAD_LIBCXX
#endif

/**
 * @brief Publishes a completed subdivision or a first-use marker to subsequent readers.
 * @param slot Cache entry belonging to the immutable path.
 * @param value Shared ownership transferred into the cache.
 */
void PublishSubdivision(
    std::shared_ptr<const PathSubdivision>& slot,
    std::shared_ptr<const PathSubdivision>  value) {
#if defined(XOS_PICASSO_SINGLE_THREAD_LIBCXX)
    slot = std::move(value);
#else
    std::atomic_store_explicit(&slot, std::move(value), std::memory_order_release);
#endif
}

}
#endif

/**
 * @brief Computes adaptive polylines and shares a small result across subsequent reads.
 * @param path Source path which invalidates retained data whenever a command changes.
 * @param tolerance Requested user-space tolerance.
 * @param owner Pins a result while other readers may request another tolerance.
 * @param scratch Independent storage for an uncached evaluation.
 * @return Exactly the contours produced by FlattenPath at the requested tolerance.
 */
std::span<const Contour> PathSubdivision::Get(
    const Path&                             path,
    double                                  tolerance,
    std::shared_ptr<const PathSubdivision>& owner,
    std::vector<Contour>&                   scratch) {
#if defined(XOS_PICASSO_COVERAGE_CACHE)
#if defined(XOS_PICASSO_SINGLE_THREAD_LIBCXX)
    owner = path.subdivision_;
#else
    owner = std::atomic_load_explicit(&path.subdivision_, std::memory_order_acquire);
#endif
    if (owner && tolerance > 0 && owner->tolerance_ == tolerance) {
        return owner->contours_;
    }
#endif
    scratch = FlattenPath(path, tolerance);
#if defined(XOS_PICASSO_COVERAGE_CACHE)
    constexpr std::size_t kBytes = 8192;
    if (scratch.capacity() <= kBytes / sizeof(Contour) && path.Commands().size() <= 128 &&
        std::ranges::any_of(
            path.Commands(), [](const PathCommand& c) { return c.verb_ == PathVerb::CUBIC; })) {
        std::size_t remaining = kBytes - scratch.capacity() * sizeof(Contour);
        for (const auto& contour : scratch) {
            if (contour.points_.capacity() > remaining / sizeof(Point)) {
                return scratch;
            }
            remaining -= contour.points_.capacity() * sizeof(Point);
        }
        if (!owner) {
            /*
             * A first-use marker has static storage and no reference-count allocation.
             * Changing paths therefore release no prepared polyline between frames.
             */
            static const PathSubdivision           marker{-1.0, {}, {}};
            std::shared_ptr<const PathSubdivision> seen(
                std::shared_ptr<const PathSubdivision>{}, &marker);
            PublishSubdivision(path.subdivision_, std::move(seen));
            return scratch;
        }
        const auto range =
            scratch.size() == 1 ? FindMonotoneRange(scratch.front().points_) : std::nullopt;
        owner = std::make_shared<PathSubdivision>(
            PathSubdivision{tolerance, std::move(scratch), range});
        PublishSubdivision(path.subdivision_, owner);
        return owner->contours_;
    }
#endif
    return scratch;
}

}
