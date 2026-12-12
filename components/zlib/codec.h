/**
 * @file codec.h
 * @brief Defines the operations shared by native compression engines.
 */

#ifndef NXR_COMPONENTS_ZLIB_CODEC_H
#define NXR_COMPONENTS_ZLIB_CODEC_H

#include "brotli-options.h"
#include "codec-step.h"
#include "mode.h"
#include "options.h"
#include "zstd-options.h"

#include <memory>

namespace XOS::Zlib::Detail {

/**
 * @brief Owns one native codec state and adapts its bounded input and output calls.
 */
class Codec {
public:

    /**
     * @brief Release native state through the concrete codec.
     */
    virtual ~Codec() = default;

    /**
     * @brief Borrow input and output storage for one step.
     * @param input Available input bytes.
     * @param output Writable output slab.
     * @param kind Validated native flush operation.
     * @return Bytes consumed, bytes produced, and whether more processing is required.
     */
    virtual CodecStep Step(Bytes input, std::span<std::uint8_t> output, int kind) = 0;

    /**
     * @brief Reset native state for a fresh input stream.
     */
    virtual void Reset() = 0;

    /**
     * @brief Determine whether a completed member can be followed by another.
     * @param input Nonempty input remaining after a member.
     * @return True if the codec was prepared to process another member.
     */
    virtual bool StartNextMember(Bytes input);

    /**
     * @brief Validate a flush operation before passing it to the native codec.
     * @param kind Proposed native operation.
     * @throws std::invalid_argument If the operation is outside the supported range.
     */
    void ValidateFlush(int kind) const;

    /**
     * @brief Determine whether the operation requires a complete member.
     * @param kind Validated native operation.
     * @return True if a member must complete.
     */
    virtual bool RequiresEnd(int kind) const;

    /**
     * @brief Update compression settings after a synchronous flush.
     * @param level Validated level.
     * @param strategy Validated zlib strategy.
     * @param output Writable output slab.
     * @return Bytes produced before the settings took effect.
     */
    virtual std::size_t SetParams(int level, int strategy, std::span<std::uint8_t> output);

    /**
     * @brief Validate zlib parameters and check whether they change the encoder settings.
     * @param level Proposed level.
     * @param strategy Proposed strategy.
     * @return True if the parameters would change the current settings.
     */
    virtual bool NeedsParams(int level, int strategy) const;

    /**
     * @brief Default operation for Write, End, and Flush, and highest valid operation.
     */
    const int process_;
    const int finish_;
    const int flush_;
    const int max_flush_;

protected:

    /**
     * @brief Record the codec's native flush operations.
     * @param process Default Write operation.
     * @param finish Default End operation.
     * @param flush Default Flush operation.
     * @param maxFlush Highest supported operation.
     */
    Codec(int process, int finish, int flush, int maxFlush) noexcept;
};

/**
 * @brief Check whether a stream mode has an enabled backend.
 * @param mode Wire format and direction.
 * @return True if the stream can be constructed in this build.
 */
[[nodiscard]] bool IsModeSupported(Mode mode) noexcept;

/**
 * @brief Create a native zlib engine.
 * @param mode zlib-family format and direction.
 * @param options Native configuration.
 * @return Owned engine.
 */
[[nodiscard]] std::unique_ptr<Codec> MakeZlibCodec(Mode mode, const Options& options);

/**
 * @brief Create a native Brotli engine.
 * @param mode Brotli direction.
 * @param options Native configuration.
 * @return Owned engine.
 */
[[nodiscard]] std::unique_ptr<Codec> MakeBrotliCodec(Mode mode, const BrotliOptions& options);

/**
 * @brief Create a native Zstandard engine.
 * @param mode Zstandard direction.
 * @param options Native configuration.
 * @return Owned engine.
 */
[[nodiscard]] std::unique_ptr<Codec> MakeZstdCodec(Mode mode, const ZstdOptions& options);

}  // namespace XOS::Zlib::Detail

#endif
