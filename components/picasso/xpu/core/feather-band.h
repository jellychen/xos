/**
 * @file feather-band.h
 * @brief Piecewise linear coverage for intersecting and collapsing vector fringes.
 */

#ifndef XOS_PICASSO_XPU_CORE_FEATHER_BAND_H
#define XOS_PICASSO_XPU_CORE_FEATHER_BAND_H

#include "triangle-stream.h"
#include "../../geometry/raster-bounds.h"

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Join adjacent coverage knots into single-sample triangle strips.
 * @details A thin contour can have two opposing ramps inside one pixel. Use
 * the area of the winding intervals at the sample center as a common vertex
 * instead of blending the ramps twice. Finish closes the last open strip.
 */
class FeatherBand {
public:

    /**
     * @brief Begin an empty band without allocating a mask.
     * @param stream Borrowed vertex destination valid until Finish returns.
     * @param opacity Paint opacity applied to each coverage knot before interpolation.
     */
    explicit FeatherBand(const TriangleStream& stream, unsigned opacity) noexcept
        : stream_(stream), opacity_(opacity) {
    }

    /**
     * @brief Append a plateau and connect its first sample to the previous knot.
     * @param data Live FeatherBand for this synchronous contour sweep.
     * @param region Disjoint half-open interval of equal integrated area.
     * @param coverage Area in units of 1/255.
     * @throws std::bad_alloc On vertex stream growth.
     */
    static void Append(void* data, Picasso::PixelRect region, unsigned coverage) {
        auto& band = *static_cast<FeatherBand*>(data);
        coverage   = (coverage * band.opacity_ + 127) / 255;
        if (!coverage) {
            band.Finish();
            return;
        }
        const auto&  previous = band.previous_;
        const double first    = region.left_ + 0.5;

        /*
         * Delay the plateau until the next knot tells us where it ends.
         * Adjacent spans share one linear ramp between sample centers. At
         * a gap, extend the plateau to the integer edge so no half-strip
         * outside the sample lattice needs to be submitted.
         */
        if (band.coverage_ && previous.right_ == region.left_ && previous.top_ == region.top_ &&
            previous.bottom_ == region.bottom_) {
            if (band.left_ < first - 1) {
                band.Emit(band.left_, first - 1, band.coverage_, band.coverage_);
            }
            band.Emit(first - 1, first, band.coverage_, coverage);
            band.left_ = first;
        } else {
            band.Finish();
            band.left_ = region.left_;
        }
        band.previous_ = region;
        band.coverage_ = coverage;
    }

    /**
     * @brief Extend the last plateau to its exclusive integer boundary.
     * @throws std::bad_alloc On vertex stream growth.
     */
    void Finish() {
        if (coverage_) {
            Emit(left_, previous_.right_, coverage_, coverage_);
            coverage_ = 0;
        }
    }

private:

    /**
     * @brief Extrude one linear segment across the current vertical interval.
     * @param left First knot in device pixels.
     * @param right Final knot in device pixels.
     * @param a Coverage at the left vertex pair.
     * @param b Coverage at the right vertex pair.
     * @throws std::bad_alloc On vertex stream growth.
     */
    void Emit(double left, double right, unsigned a, unsigned b) const {
        const double top = previous_.top_, bottom = previous_.bottom_;
        stream_.Emit(
            {left, top},
            {right, top},
            {left, bottom},
            {right, bottom},
            (a | (b << 8)) * 0x00010001u);
    }

    /**
     * @brief Borrowed clip-space mapping and destination.
     */
    const TriangleStream& stream_;

    /**
     * @brief Paint opacity in units of 1/255, separate from the premultiplied color.
     */
    unsigned opacity_;

    /**
     * @brief Most recent interval, valid while coverage is nonzero.
     */
    Picasso::PixelRect previous_{};

    /**
     * @brief Start of the pending plateau after the preceding ramp, in device pixels.
     */
    double left_ = 0;

    /**
     * @brief Last coverage knot, or zero between disconnected intervals.
     */
    unsigned coverage_ = 0;
};

}

#endif
