/**
 * @file texture.cc
 * @brief Expand addressed and mip-filtered image reads into device arithmetic.
 */

#include "texture.h"

#include "float16-access.h"
#include "scalar.h"
#include "texture-gradient.h"
#include "../ir/recording.h"

#include <array>
#include <bit>
#include <stdexcept>
#include <utility>

namespace XOS::Parallix {

namespace {

/**
 * @brief Immutable recording-local view of a texture binding.
 */
struct Image {
    /**
     * @brief Source binding, kept in the original graph.
     */
    Value source_;

    /**
     * @brief True for an ordinary input of unpacked floats.
     */
    bool input_;

    /**
     * @brief Fully resolved settings.
     */
    TextureLayout layout_;

    /**
     * @brief First channel of each level and the end of the chain.
     */
    std::vector<std::uint32_t> offsets_;
};

/**
 * @brief Fetch and decode one packed channel at its absolute index.
 * @param image Resolved source binding.
 * @param index Channel index including the mip offset.
 * @return Unfiltered floating sample.
 * @throws std::logic_error For invalid recording operations.
 */
Value Channel(const Image& image, Value index) {
    if (image.input_) {
        return image.source_[index];
    }
    const auto format = image.layout_.format_;
    const auto pack   = image.layout_.ChannelsPerWord();
    if (pack == 1) {
        const auto bits = ReadWord(image.source_, index);
        if (format == TextureFormat::F32) {
            return AsFloat(bits);
        }
        if (format == TextureFormat::U32) {
            return Float(bits);
        }
        return Select(
            bits < UInt(0x80000000u), Float(bits), Detail::NativeNegate(Float(UInt(0) - bits)));
    }
    const auto width = 32u / pack;
    const auto word  = ReadWord(image.source_, index >> UInt(pack == 4 ? 2 : 1));
    const auto shift = (index & UInt(pack - 1)) * UInt(width);
    const auto bits  = (word >> shift) & UInt((1u << width) - 1);
    if (format == TextureFormat::F16) {
        return Detail::ExpandHalf(bits, false);
    }
    const auto magnitude = Float(bits);
    const auto range     = 1u << width;
    if (format == TextureFormat::U8 || format == TextureFormat::U16) {
        return magnitude / float(range - 1);
    }
    const auto signedValue = Select(bits < UInt(range / 2), magnitude, magnitude - float(range));
    return Max(-1.0f, signedValue / float(range / 2 - 1));
}

/**
 * @brief Map a signed integral texel coordinate to an axis index.
 * @param index Rounded coordinate before addressing.
 * @param extent Current mip width on this axis.
 * @param mode Address policy for the axis.
 * @return Valid index, or the extent itself for a missing border texel.
 * @throws std::logic_error For invalid recording operations.
 */
Value Address(Value index, Value extent, TextureAddress mode) {
    if (mode == TextureAddress::CLAMP) {
        const auto i = ToUInt(index);
        return Select(i < extent, i, extent - UInt(1));
    }
    if (mode == TextureAddress::BORDER) {
        return Select(index < 0.0f, extent, ToUInt(index));
    }
    const auto period    = mode == TextureAddress::WRAP ? extent : extent + extent;
    const auto magnitude = ToUInt(Abs(index)) % period;
    const auto reflected = Select(magnitude < UInt(1), UInt(0), period - magnitude);
    const auto reduced   = Select(index < 0.0f, reflected, magnitude);
    if (mode == TextureAddress::WRAP) {
        return reduced;
    }
    return Select(reduced < extent, reduced, period - UInt(1) - reduced);
}

/**
 * @brief Recover a product's rounding residual using two 12-bit factors per operand.
 * @param x First finite binary32 operand.
 * @param y Second finite binary32 operand.
 * @param product Rounded product of the inputs.
 * @return The low part discarded by the multiplication.
 * @throws std::logic_error For invalid recording operations.
 */
Value ProductError(Value x, Value y, Value product) {
    const auto mask = UInt(0xfffff000u);
    const auto a    = AsFloat(AsUInt(x) & mask);
    const auto b    = AsFloat(AsUInt(y) & mask);
    const auto da = x - a, db = y - b;
    return ((a * b - product) + da * b + a * db) + da * db;
}

/**
 * @brief Transform one coordinate to the active mip's texel grid.
 * @param coordinate Sampling coordinate on the chosen axis.
 * @param layout Static sampler settings.
 * @param axis Zero-based coordinate axis.
 * @param extent Width of the selected mip on this axis.
 * @param derivative Texel scale written for linear filtering.
 * @return Continuous texel position before rounding and neighbor addressing.
 * @throws std::logic_error For invalid recording operations.
 */
Value Position(
    Value                coordinate,
    const TextureLayout& layout,
    unsigned             axis,
    Value                extent,
    Value&               derivative) {
    const auto mode   = layout.address_[axis];
    const auto scale  = float(layout.shape_[axis]);
    const auto width  = Float(extent);
    const auto linear = layout.filter_ == TextureFilter::LINEAR;
    if (mode == TextureAddress::WRAP || mode == TextureAddress::MIRROR) {
        const auto period =
            (layout.normalized_ ? 1.0f : scale) * (mode == TextureAddress::WRAP ? 1.0f : 2.0f);
        coordinate = coordinate - Trunc(coordinate / period) * period;
        if (linear) {
            coordinate = Select(coordinate < 0.0f, coordinate + period, coordinate);
        }
    }
    if (!linear) {
        if (layout.normalized_) {
            const auto product = coordinate * width;
            if (std::has_single_bit(unsigned(layout.shape_[axis]))) {
                return product;
            }
            /*
             * Warp CPU multiplies in double before flooring. A product
             * rounded up to an integer would choose the next texel. Check
             * the residual without requiring shader double precision.
             */
            const auto whole = Floor(product);
            const auto error = ProductError(coordinate, width, product);
            return Select(whole < product, whole, Select(error < 0.0f, whole - 1.0f, whole));
        }
        return layout.levels_ == 1 ? coordinate : coordinate * width / scale;
    }
    const auto unit     = layout.normalized_ ? coordinate : coordinate / scale;
    const auto position = unit * width - 0.5f;

    /*
     * The adjoint scales a texel difference once. The left clamp
     * collapses both neighbors, including the half-texel margin.
     */
    derivative = layout.normalized_ ? width : width / scale;
    if (mode == TextureAddress::CLAMP) {
        derivative = Select(position < 0.0f, Constant(0), derivative);
        return Min(width - 1.0f, Max(0.0f, position));
    }
    return mode == TextureAddress::BORDER ? Min(width, Max(-2.0f, position)) : position;
}

/**
 * @brief Interpolate using the operation order of the reference sampler.
 * @param a Lower endpoint.
 * @param b Upper endpoint.
 * @param fraction Weight of the upper endpoint.
 * @return Interpolated scalar.
 * @throws std::logic_error For invalid recording operations.
 */
Value Blend(Value a, Value b, Value fraction) {
    return a * (1.0f - fraction) + b * fraction;
}

/**
 * @brief Gather one footprint and share its address arithmetic across channels.
 * @param image Resolved sampler.
 * @param coordinates One coordinate per spatial axis.
 * @param level Unsigned mip index or no node for the base image.
 * @param footprints Optional channel footprints retained for a subsequent mip blend.
 * @return Spatially filtered components.
 * @throws std::logic_error For invalid recording operations.
 */
std::vector<Value> SampleLevel(
    const Image&                           image,
    std::span<const Value>                 coordinates,
    std::optional<Value>                   level,
    std::vector<Detail::TextureFootprint>& footprints) {
    const auto& spec   = image.layout_;
    const auto  linear = spec.filter_ == TextureFilter::LINEAR;
    const auto  zero   = UInt(0);
    const auto  one    = UInt(1);
    auto        offset = zero;
    if (level) {
        for (unsigned i = 1; i < spec.levels_; ++i) {
            offset = Select(*level < UInt(i), offset, UInt(image.offsets_[i]));
        }
    }

    /*
     * Only the active mip is fetched. Expand a pair of neighbors per
     * linear axis. A border miss zeros that corner before interpolation.
     */
    std::array<Value, 8> indices{offset}, missing{zero};
    std::array<Value, 3> weights{}, scales{};
    auto                 stride  = UInt(spec.channels_);
    auto                 corners = 1u;
    bool                 border  = false;
    for (unsigned axis = 0; axis < coordinates.size(); ++axis) {
        auto extent = UInt(spec.shape_[axis]);
        if (level) {
            const auto shifted = extent >> *level;
            extent             = Select(shifted < one, one, shifted);
        }
        const auto position = Position(coordinates[axis], spec, axis, extent, scales[axis]);
        const auto lower    = Floor(position);
        const auto mode     = spec.address_[axis];
        const auto append   = [&](Value at, unsigned start) {
            auto index   = Address(at, extent, mode);
            auto invalid = zero;
            if (mode == TextureAddress::BORDER) {
                border           = true;
                const auto valid = index < extent;
                invalid          = Select(valid, zero, one);
                index            = Select(valid, index, zero);
            }
            const auto delta = index * stride;
            for (unsigned i = 0; i < corners; ++i) {
                indices[start + i] = indices[i] + delta;
                missing[start + i] =
                    mode == TextureAddress::BORDER ? missing[i] | invalid : missing[i];
            }
        };
        if (linear) {
            weights[axis] = position - lower;
            append(lower + 1.0f, corners);
        }
        append(lower, 0);
        if (linear) {
            corners *= 2;
        }
        if (axis + 1 < coordinates.size()) {
            stride = stride * extent;
        }
    }

    /*
     * Reduce the footprint in X, Y, Z order. Gradient propagation
     * follows only the blend weights and never a table address.
     */
    std::vector<Value> result;
    for (unsigned channel = 0; channel < spec.channels_; ++channel) {
        std::array<Value, 8> values{};
        for (unsigned i = 0; i < corners; ++i) {
            const auto at     = channel ? indices[i] + UInt(channel) : indices[i];
            const auto sample = Channel(image, at);
            values[i]         = border ? Select(missing[i] < one, sample, Constant(0)) : sample;
        }
        const auto original = values;
        unsigned   axis     = 0;
        for (unsigned n = corners; n > 1; n /= 2) {
            for (unsigned i = 0; i < n / 2; ++i) {
                values[i] = Blend(values[2 * i], values[2 * i + 1], weights[axis]);
            }
            ++axis;
        }
        result.push_back(values[0]);
        footprints.push_back({original, weights, scales, values[0]});
    }
    return result;
}

}  // namespace

/**
 * @brief Associate texture settings with a graph binding without copying pixels.
 * @param data Packed table or flat f32 input, with levels in increasing order.
 * @param layout Fixed shape, storage format, address modes and filters.
 * @return A scoped texture handle.
 * @throws std::logic_error For invalid layouts, bindings or recording scopes.
 */
Value Texture(Value data, const TextureLayout& layout) {
    auto&      recording = Detail::Recording::Current();
    const auto op        = recording.Resolve(data).op_;
    if (op != Op::TABLE && !(op == Op::INPUT && layout.format_ == TextureFormat::F32)) {
        throw std::invalid_argument("Expected a packed texture table or f32 input");
    }
    const auto spec    = layout.Resolved();
    const auto offsets = spec.LevelOffsets();
    recording.RequireStorage(data, 1 + (offsets.back() - 1) / spec.ChannelsPerWord());
    return recording.Keep(Image{data, op == Op::INPUT, spec, offsets}, UInt(0));
}

/**
 * @brief Sample one, two or four channels with independent spatial and mip filters.
 * @param texture Handle from Texture.
 * @param coordinates One f32 coordinate per axis in u, v, w order.
 * @param lod Optional f32 level of detail. Negative values select level zero.
 * @return Floating components in channel order.
 * @throws std::logic_error For mismatched coordinate types, rank or handles.
 */
std::vector<Value>
TextureSample(Value texture, std::span<const Value> coordinates, std::optional<Value> lod) {
    auto&       recording = Detail::Recording::Current();
    const auto  image     = recording.Recall<Image>(texture);
    const auto& spec      = image.layout_;
    if (coordinates.size() != spec.shape_.size()) {
        throw std::invalid_argument("Texture coordinate rank mismatch");
    }
    for (const auto coordinate : coordinates) {
        if (recording.Resolve(coordinate).type_ != "f32") {
            throw std::invalid_argument("Expected floating texture coordinates");
        }
    }
    if (lod && recording.Resolve(*lod).type_ != "f32") {
        throw std::invalid_argument("Expected a floating texture LOD");
    }
    std::vector<Detail::TextureFootprint> low, high;
    const bool                            linear = spec.filter_ == TextureFilter::LINEAR;
    if (!lod || spec.levels_ == 1) {
        auto result = SampleLevel(image, coordinates, {}, low);
        Detail::AttachTextureGradient(coordinates, result, linear, std::move(low));
        return result;
    }

    /*
     * Preserve the derivative toward increasing LOD at interior integer
     * levels. Clamp before choosing levels to avoid negative addresses.
     */
    const auto last = float(spec.levels_ - 1);
    const auto clamped =
        Select(*lod < 0.0f, Constant(0), Select(*lod < last, *lod, Constant(last)));
    if (spec.mip_filter_ == TextureFilter::CLOSEST) {
        auto result = SampleLevel(image, coordinates, ToUInt(clamped + 0.5f), low);
        Detail::AttachTextureGradient(coordinates, result, linear, std::move(low));
        return result;
    }
    const auto lower    = ToUInt(clamped);
    const auto upper    = Select(lower < UInt(spec.levels_ - 1), lower + UInt(1), lower);
    const auto fraction = clamped - Floor(clamped);
    auto       result   = SampleLevel(image, coordinates, lower, low);
    const auto next     = SampleLevel(image, coordinates, upper, high);
    for (unsigned i = 0; i < result.size(); ++i) {
        /*
         * A zero-weight NaN or infinity in the adjacent level must not
         * contaminate the selected mip. Keep the ordinary blend for
         * finite neighbors so its right-hand LOD derivative survives.
         */
        const auto blended = Blend(result[i], next[i], fraction);
        result[i] = Select(0.0f < fraction, blended, Select(IsFinite(blended), blended, result[i]));
    }
    Detail::AttachTextureGradient(
        coordinates, result, linear, std::move(low), std::move(high), fraction);
    return result;
}

/**
 * @brief Sample a texture at an inline list of coordinates.
 * @param texture Handle from Texture.
 * @param coordinates One f32 coordinate per axis in u, v, w order.
 * @param lod Optional f32 level of detail.
 * @return Floating components in channel order.
 * @throws std::logic_error For mismatched coordinate types, rank or handles.
 */
std::vector<Value>
TextureSample(Value texture, std::initializer_list<Value> coordinates, std::optional<Value> lod) {
    return TextureSample(texture, std::span<const Value>(coordinates), lod);
}

namespace Detail {

/**
 * @brief Decode the flattened coordinates and optional LOD of a named sampler.
 * @param args Texture handle followed by its coordinates and optional LOD.
 * @return One result per channel.
 * @throws std::logic_error For malformed arguments or recording errors.
 */
std::vector<Value> SampleTextureArguments(std::span<const Value> args) {
    if (args.empty()) {
        throw std::invalid_argument("Missing texture argument");
    }
    const auto rank   = Recording::Current().Recall<Image>(args.front()).layout_.shape_.size();
    const auto values = args.subspan(1);
    if (values.size() == rank + 1) {
        return TextureSample(args.front(), values.first(rank), values.back());
    }
    return TextureSample(args.front(), values);
}

}  // namespace Detail
}  // namespace XOS::Parallix
