/**
 * @file zlib-base.h
 * @brief Declares the shared lifecycle and incremental operations of codec streams.
 */

#ifndef NXR_COMPONENTS_ZLIB_ZLIB_BASE_H
#define NXR_COMPONENTS_ZLIB_ZLIB_BASE_H

#include "brotli-options.h"
#include "mode.h"
#include "options.h"
#include "zstd-options.h"

#include <limits>
#include <memory>
#include <string>

namespace XOS::Zlib {

namespace Detail {

class Codec;

}  // namespace Detail

/**
 * @brief Processes binary chunks in order on a caller-owned sequence.
 * @details Construct a format-specific stream using its constructor or Create factory.
 *          Append the bytes returned by Write, Flush, Params, and End in call order.
 *          Each instance must be accessed by only one caller at a time.
 * @code
 * auto gzip = XOS::Zlib::Streams::Gzip();
 * auto prefix = gzip.Write(firstChunk);
 * auto suffix = gzip.End(lastChunk);
 * @endcode
 */
class ZlibBase {
public:

    /**
     * @brief Release the native codec and its scratch storage.
     */
    virtual ~ZlibBase();

    /**
     * @brief Transfer a codec to a new stream object.
     * @param other Stream to move, which becomes closed.
     */
    ZlibBase(ZlibBase&& other) noexcept;

    /**
     * @brief Replace this stream with a moved codec.
     * @param other Stream to move, which becomes closed.
     * @return This stream.
     */
    ZlibBase& operator=(ZlibBase&& other) noexcept;

    /**
     * @brief Process a chunk with the configured ordinary flush operation.
     * @param input Bytes borrowed for the call.
     * @return Output available after processing the chunk.
     * @throws std::logic_error If the stream is closed or finished.
     * @throws std::exception If processing or allocation fails.
     */
    [[nodiscard]] Buffer Write(Bytes input);

    /**
     * @brief Emit pending output using the codec's default explicit flush operation.
     * @return Newly available bytes.
     * @throws std::exception If the stream cannot be flushed.
     */
    [[nodiscard]] Buffer Flush();

    /**
     * @brief Emit pending output using a specific native flush operation.
     * @param kind Flush constant for the stream's codec.
     * @return Newly available bytes.
     * @throws std::exception If the stream cannot be flushed or the operation is invalid.
     */
    [[nodiscard]] Buffer Flush(int kind);

    /**
     * @brief Process the final chunk and finish the stream.
     * @param input Final bytes borrowed for the call, possibly empty.
     * @param maxOutputLength Maximum returned bytes, including output from this final chunk.
     * @return Final bytes. Call Reset to use the stream for new input.
     * @throws std::exception If finishing fails or the output limit is exceeded.
     */
    [[nodiscard]] Buffer End(
        Bytes       input           = {},
        std::size_t maxOutputLength = (std::numeric_limits<std::size_t>::max)());

    /**
     * @brief Finish directly into a string, preserving embedded null bytes.
     * @param input Final bytes borrowed for the call.
     * @param maxOutputLength Maximum returned bytes.
     * @return The bytes produced by the final operation.
     * @throws std::exception If finishing fails or the output limit is exceeded.
     */
    [[nodiscard]] std::string EndText(
        Bytes       input           = {},
        std::size_t maxOutputLength = (std::numeric_limits<std::size_t>::max)());

    /**
     * @brief Finish the stream into caller-provided byte storage.
     * @param input Final bytes borrowed for the call, possibly empty.
     * @param output Writable storage borrowed for the call. It must not overlap input.
     * @return Number of bytes written to the start of output.
     * @throws std::invalid_argument If input overlaps output.
     * @throws std::length_error If the output storage is too small.
     * @throws std::exception If finishing fails. Output may contain a partial result.
     */
    [[nodiscard]] std::size_t EndInto(Bytes input, std::span<std::uint8_t> output);

    /**
     * @brief Finish the stream and count its final output without retaining it.
     * @param input Final bytes borrowed for the call, possibly empty.
     * @param maxOutputLength Maximum output bytes to count.
     * @return Number of bytes emitted by the final operation.
     * @throws std::exception If finishing fails or the output limit is exceeded.
     */
    [[nodiscard]] std::size_t MeasureEnd(
        Bytes       input           = {},
        std::size_t maxOutputLength = (std::numeric_limits<std::size_t>::max)());

    /**
     * @brief Flush pending deflate output and change compression settings for later writes.
     * @param level Compression level from -1 through 9.
     * @param strategy Native zlib compression strategy.
     * @return Output generated before the new settings take effect.
     * @throws std::exception If the stream is not a deflate encoder or the change fails.
     */
    [[nodiscard]] Buffer Params(int level, int strategy);

    /**
     * @brief Reset the codec for a new stream using its existing settings.
     * @throws std::exception If the stream is closed or resetting fails.
     */
    void Reset();

    /**
     * @brief Release the codec and discard any pending output, preserving BytesWritten.
     */
    void Close() noexcept;

    /**
     * @brief Read the cumulative number of input bytes consumed by the codec.
     * @return Consumed bytes, including input processed before any Reset or Close.
     */
    [[nodiscard]] std::size_t BytesWritten() const noexcept;

protected:

    /**
     * @brief Initialize a zlib-family stream.
     * @param mode Wire format and direction.
     * @param options Encoder or decoder settings.
     */
    ZlibBase(Mode mode, const Options& options);

    /**
     * @brief Initialize a Brotli stream.
     * @param mode Direction of the Brotli stream.
     * @param options Encoder or decoder settings.
     */
    ZlibBase(Mode mode, const BrotliOptions& options);

    /**
     * @brief Initialize a Zstandard stream.
     * @param mode Direction of the Zstandard stream.
     * @param options Encoder or decoder settings.
     */
    ZlibBase(Mode mode, const ZstdOptions& options);

private:

    /**
     * @brief Validate shared settings and record the requested slab size.
     * @param mode Wire format and direction.
     * @param codec Native codec owned by the new stream.
     * @param options Shared buffering and flush settings.
     */
    ZlibBase(Mode mode, std::unique_ptr<Detail::Codec>&& codec, const StreamOptions& options);

    /**
     * @brief Allocate a reusable uninitialized slab only when the codec needs one.
     * @return Storage available for native writes.
     * @throws std::bad_alloc If the allocation fails.
     */
    [[nodiscard]] std::span<std::uint8_t> Scratch();

    /**
     * @brief Determine an initial allocation for a complete compressed input.
     * @param input Borrowed input.
     * @param maxOutputLength Output limit.
     * @return A bounded size hint, or zero for incremental collection.
     */
    [[nodiscard]] std::size_t InitialSize(Bytes input, std::size_t maxOutputLength) const noexcept;

    /**
     * @brief Feed input and drain output until the operation settles.
     * @tparam Output Owned byte vector or string.
     * @param input Bytes borrowed for this operation.
     * @param kind Native flush operation.
     * @param maxOutputLength Maximum bytes that can be returned.
     * @return Bytes emitted by the codec.
     * @throws std::exception If the codec fails, the stream is closed, or the limit is exceeded.
     */
    template <class Output>
    [[nodiscard]] Output Collect(Bytes input, int kind, std::size_t maxOutputLength);

    /**
     * @brief Run the codec and optionally store its output.
     * @tparam Output Owned byte vector or string.
     * @param input Input bytes borrowed while processing.
     * @param kind Native flush operation.
     * @param maxOutputLength Maximum bytes that may be produced.
     * @param collected Optional container to receive output beyond the initial span.
     * @param destination Initial storage for direct codec writes.
     * @return Number of bytes produced. If both destinations are absent, bytes are only counted.
     * @throws std::exception If processing fails or the output limit is exceeded.
     */
    template <class Output>
    [[nodiscard]] std::size_t Process(
        Bytes                   input,
        int                     kind,
        std::size_t             maxOutputLength,
        Output*                 collected,
        std::span<std::uint8_t> destination);

    /**
     * @brief Require an open stream before processing.
     * @throws std::logic_error If the stream is closed or finished.
     */
    void RequireOpen() const;

    /**
     * @brief Owns the native codec, or null after Close.
     */
    std::unique_ptr<Detail::Codec> codec_;

    /**
     * @brief Reusable slab for incremental output and size measurement.
     */
    std::unique_ptr<std::uint8_t[]> scratch_;

    /**
     * @brief Configured slab size and stream direction.
     */
    std::size_t chunk_size_;
    Mode        mode_;

    /**
     * @brief Native operations configured for Write, End, and explicit Flush, respectively.
     */
    int flush_;
    int finish_flush_;
    int default_flush_;

    /**
     * @brief Total native input consumed across all writes and resets.
     */
    std::size_t bytes_written_ = 0;

    /**
     * @brief Whether the caller ended this stream.
     */
    bool finished_ = false;

    /**
     * @brief Whether the codec reached the end of a compressed member.
     */
    bool member_ended_ = false;

    /**
     * @brief Whether trailing input can be skipped for the current stream.
     */
    bool ignore_input_ = false;

    /**
     * @brief Whether unconsumed input after a completed member is treated as an error.
     */
    bool reject_garbage_after_end_;
};

}  // namespace XOS::Zlib

#endif
