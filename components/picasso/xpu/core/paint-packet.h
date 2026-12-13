/**
 * @file paint-packet.h
 * @brief Transformed paint parameters and tightly packed input planes.
 */

#ifndef XOS_PICASSO_XPU_CORE_PAINT_PACKET_H
#define XOS_PICASSO_XPU_CORE_PAINT_PACKET_H

#include "sample-plan.h"
#include "../backend/unsupported-operation.h"

#include <algorithm>
#include <bit>
#include <cmath>

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Encode a primary paint and an optional independently transformed mask brush.
 * @details Five vectors describe a gradient and eight describe a bitmap. Stops follow the last
 * descriptor. Explicit APIs append bitmap words, while GLES uses separate texture bindings. The
 * source and its borrowed bitmaps must remain valid until upload completes.
 */
class PaintPacket {
public:

    /**
     * @brief Resolve descriptor offsets before allocating or modifying any device resource.
     * @param source Borrowed image and paint inputs for one draw.
     * @param width Destination width for bounding the inverse map.
     * @param height Destination height for bounding the inverse map.
     * @throws UnsupportedOperation If the descriptor or address range is not representable.
     */
    PaintPacket(const PixelSource& source, unsigned width, unsigned height) {
        const auto* paint = source.paint_;
        if (!paint || paint->mode_[0] == PaintSource::SOLID) {
            return;
        }
        /*
         * One draw contains at most one stop list. A mask's primary input
         * always uses a bitmap, leaving the stop range available for its tint.
         */
        const auto*    brush  = paint->brush_;
        const auto     stops  = brush ? brush->stops_ : paint->stops_;
        const unsigned header = brush ? (brush->bitmap_ ? 64 : 52)
                                      : (paint->mode_[0] >= PaintSource::PATTERN ? 32 : 20);
        if (stops.size() > (data_.size() - header) / 2) {
            throw UnsupportedOperation("GPU gradient exceeds the paint stop table");
        }
        size_           = header + 4 * unsigned((stops.size() + 1) / 2);
        unsigned cursor = header;
        for (const auto& stop : stops) {
            data_[cursor++] = std::bit_cast<unsigned>(float(stop.offset_));
            data_[cursor++] = stop.color_;
        }
        while (cursor < size_) {
            data_[cursor++] = 0;
        }
        words_ = size_;
        Encode(
            0,
            *paint,
            paint->mode_[0] >= PaintSource::PATTERN ? &source.image_ : nullptr,
            width,
            height);
        if (source.attachment_) {
            /*
             * The native primary plane follows every host upload, including
             * the optional pattern tint. Its driver footprint may add padding.
             */
            words_ = size_;
        }
        if (brush) {
            data_[15] = 1;
            Encode(32, *brush, brush->bitmap_, width, height);
            auxiliary_ = brush->bitmap_;
        }
        if (source.attachment_) {
            data_[1] = words_;
        }
    }

    /**
     * @brief Adjust the native input location for a padded device footprint.
     * @param offset Aligned starting word after all host data.
     * @pre The source is a transformed image or mask backed by an attachment.
     */
    void SetAttachmentOffset(unsigned offset) noexcept {
        data_[1] = offset;
    }

    /**
     * @brief Get complete four-word uniform vectors without their texture payloads.
     * @return Borrowed parameter words, empty for an ordinary or solid source.
     */
    [[nodiscard]] std::span<const unsigned> Parameters() const noexcept {
        return {data_.data(), size_};
    }

    /**
     * @brief Query combined storage for explicit graphics APIs.
     * @return Host word count including any uploaded primary and auxiliary images.
     */
    [[nodiscard]] unsigned Words() const noexcept {
        return words_;
    }

    /**
     * @brief Copy the encoded source into fenced, mapped storage.
     * @param source Original source used for construction.
     * @param output Writable range containing Words() words.
     */
    void Upload(const PixelSource& source, std::byte* output) const noexcept {
        if (!size_) {
            return;
        }
        std::memcpy(output, data_.data(), size_ * 4);
        if (!source.attachment_ && data_[0] >= PaintSource::PATTERN) {
            SamplePlan::Upload(source.image_, output + data_[1] * 4);
        }
        if (auxiliary_) {
            SamplePlan::Upload(*auxiliary_, output + data_[33] * 4);
        }
    }

private:

    /**
     * @brief Store a transform, dimensions and gradient geometry as native words.
     * @param offset Descriptor offset in words.
     * @param paint Source to encode, with precomputed inverse mapping.
     * @param bitmap Input texture, null for an analytic gradient.
     * @param width Maximum destination column plus one.
     * @param height Maximum destination row plus one.
     * @throws UnsupportedOperation If a coefficient or bitmap offset would overflow.
     */
    void Encode(
        unsigned           offset,
        const PaintSource& paint,
        const Image*       bitmap,
        unsigned           width,
        unsigned           height) {
        auto* record = data_.data() + offset;
        record[0]    = paint.mode_[0];
        record[1]    = bitmap ? words_ : unsigned(paint.stops_.size());
        record[2]    = paint.mode_[2];
        record[3]    = paint.mode_[3];
        /*
         * Preserve float bits across integer-only uniform interfaces. Spare
         * lanes carry bitmap dimensions and the mask brush presence flag.
         */
        for (const auto* row : {&paint.x_, &paint.y_, &paint.from_, &paint.to_}) {
            record += 4;
            for (unsigned i = 0; i < 3; ++i) {
                if (!std::isfinite((*row)[i])) {
                    throw UnsupportedOperation("GPU paint coefficient exceeds float range");
                }
                record[i] = std::bit_cast<unsigned>((*row)[i]);
            }
            record[3] = 0;
        }
        if (bitmap) {
            const auto pixels = std::uint64_t(bitmap->Width()) * bitmap->Height();
            if (pixels > UINT32_MAX / 4 - words_) {
                throw UnsupportedOperation("GPU paint exceeds byte addressing");
            }
            data_[offset + 7]  = unsigned(bitmap->Width());
            data_[offset + 11] = unsigned(bitmap->Height());
            words_ += unsigned(pixels);
            /*
             * Pack two signed affine rows for sample boundaries. The doubled
             * center coordinates are integers. Choose one scale for each row
             * so all partial products fit in a signed pair of 32-bit words.
             */
            for (unsigned axis = 0; axis < 2; ++axis) {
                const auto*  row = paint.precise_.data() + axis * 3;
                const double bound =
                    std::abs(row[0]) * width + std::abs(row[1]) * height + std::abs(row[2]);
                const int      bits = 62 - std::ilogb(std::max(1.0, bound));
                const unsigned scale =
                    bits < 44 || width > 32768 || height > 32768 ? 0 : unsigned(bits);
                data_[offset + 19] |= scale << (axis * 8);
                for (unsigned i = 0; i < 3; ++i) {
                    const auto value =
                        scale ? std::llround(std::ldexp(row[i], bits - int(i < 2))) : 0;
                    const unsigned start = offset + 20 + axis * 6 + i * 2;
                    data_[start]         = unsigned(value);
                    data_[start + 1]     = unsigned(std::uint64_t(value) >> 32);
                }
            }
        }
    }

    /**
     * @brief Reuse the 129 four-word coefficient slots of the GLES fragment pass.
     */
    std::array<unsigned, 129 * 4> data_;

    /**
     * @brief Initialized descriptor and stop words, including uniform padding.
     */
    unsigned size_ = 0;

    /**
     * @brief Total words after appending all texture planes.
     */
    unsigned words_ = 0;

    /**
     * @brief Optional pattern tint borrowed from the mask paint until upload.
     */
    const Image* auxiliary_ = nullptr;
};

}

#endif
