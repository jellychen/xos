/**
 * @file zlib-codec.cc
 * @brief Adapts the native zlib engine to wrapped, raw, gzip, and autodetected streams.
 */

#include "codec.h"

#include "constants.h"
#include "error.h"
#include "system-support.h"

#include <algorithm>
#include <limits>
#include <stdexcept>

#include <zlib.h>

namespace XOS::Zlib::Detail {
namespace {

/**
 * @brief Check the level and strategy before calling the encoder.
 * @param level Native zlib compression level.
 * @param strategy Native zlib compression strategy.
 * @throws std::invalid_argument If either value is outside its supported range.
 */
void CheckParams(int level, int strategy) {
    if (level < Z_DEFAULT_COMPRESSION || level > Z_BEST_COMPRESSION ||
        strategy < Z_DEFAULT_STRATEGY || strategy > Z_FIXED) {
        throw std::invalid_argument("invalid zlib level or strategy");
    }
}

/**
 * @brief Map the wrapper and window settings to the zlib initialization argument.
 * @param mode Requested codec direction and wrapper.
 * @param options Native configuration.
 * @return Encoded native window argument.
 * @throws std::invalid_argument If the argument is incompatible with the format.
 */
int WindowBits(Mode mode, const Options& options) {
    // Let raw deflate use a 9-bit window when callers request the historical value 8.
    const int bits = options.window_bits_.value_or(
        mode == Mode::INFLATE || mode == Mode::UNZIP || mode == Mode::GUNZIP ? 0 : MAX_WBITS);
    const bool wrappedDecoder =
        mode == Mode::INFLATE || mode == Mode::UNZIP || mode == Mode::GUNZIP;
    const int minBits = mode == Mode::GZIP ? 9 : 8;
    if (!(wrappedDecoder && bits == 0) && (bits < minBits || bits > MAX_WBITS)) {
        throw std::invalid_argument("invalid zlib window bits");
    }

    switch (mode) {
    case Mode::DEFLATE:     return bits;
    case Mode::INFLATE:     return bits;
    case Mode::GZIP:        return bits + 16;
    case Mode::GUNZIP:      return (bits == 0 ? MAX_WBITS : bits) + 16;
    case Mode::DEFLATE_RAW: return -std::max(bits, 9);
    case Mode::INFLATE_RAW: return -bits;
    case Mode::UNZIP:
        /*
         * Native autodetection must not accept a disabled wrapper.
         */
        if (GetFormatSupport(Format::GZIP) == SystemSupport::UNSUPPORTED) {
            return bits;
        }
        if (GetFormatSupport(Format::ZLIB) == SystemSupport::UNSUPPORTED) {
            return (bits == 0 ? MAX_WBITS : bits) + 16;
        }
        return bits + 32;
    default: throw std::invalid_argument("invalid zlib mode");
    }
}

/**
 * @brief Translate a zlib error to an exception.
 * @param status Native zlib status code.
 * @param message Codec-specific message, or null to use the status description.
 * @throws Error Always, with the available diagnostic.
 */
[[noreturn]] void Fail(int status, const char* message = nullptr) {
    throw Error(status, Codes::Name(status), message == nullptr ? zError(status) : message);
}

/**
 * @brief Owns a z_stream and preserves the input state used for gzip members.
 */
class ZlibCodec final : public Codec {
public:

    /**
     * @brief Create a deflate encoder or inflate decoder.
     * @param mode Requested wire format and direction.
     * @param options Initial encoder or decoder settings.
     */
    ZlibCodec(Mode mode, const Options& options)
        : Codec(Z_NO_FLUSH, Z_FINISH, Z_FULL_FLUSH, Z_BLOCK),
          mode_(mode),
          compress_(mode == Mode::DEFLATE || mode == Mode::DEFLATE_RAW || mode == Mode::GZIP),
          window_bits_(WindowBits(mode, options)),
          level_(options.level_),
          strategy_(options.strategy_),
          dictionary_(mode == Mode::GZIP || mode == Mode::GUNZIP ? Buffer{} : options.dictionary_) {
        if (dictionary_.size() > std::numeric_limits<uInt>::max()) {
            throw std::invalid_argument("zlib dictionary exceeds the native size limit");
        }

        // Wrapped inflate installs the dictionary only after zlib reports its checksum.
        int status;
        CheckParams(options.level_, options.strategy_);
        if (options.mem_level_ < 1 || options.mem_level_ > MAX_MEM_LEVEL) {
            throw std::invalid_argument("invalid zlib memory level");
        }
        if (compress_) {
            status = deflateInit2(
                &stream_,
                options.level_,
                Z_DEFLATED,
                window_bits_,
                options.mem_level_,
                options.strategy_);
        } else {
            status = inflateInit2(&stream_, window_bits_);
        }
        if (status != Z_OK) {
            Fail(status);
        }
        try {
            SetInitialDictionary();
        } catch (...) {
            Release();
            throw;
        }
    }

    /**
     * @brief Release the initialized zlib stream.
     */
    ~ZlibCodec() override {
        Release();
    }

    /**
     * @brief Run one bounded native zlib operation.
     * @param input Available compressed or uncompressed bytes.
     * @param output Slab available for native writes.
     * @param kind Validated zlib flush mode.
     * @return Native progress and member completion.
     */
    CodecStep Step(Bytes input, std::span<std::uint8_t> output, int kind) override {
        // zlib uses unsigned int lengths even on platforms with larger spans.
        const auto inSize    = static_cast<uInt>(std::min<std::size_t>(input.size(), MaxSlab()));
        const auto outSize   = static_cast<uInt>(std::min<std::size_t>(output.size(), MaxSlab()));
        const int  operation = inSize == input.size() ? kind : Z_NO_FLUSH;
        stream_.next_in      = const_cast<Bytef*>(input.data());
        stream_.avail_in     = inSize;
        stream_.next_out     = output.data();
        stream_.avail_out    = outSize;

        auto status = compress_ ? deflate(&stream_, operation) : inflate(&stream_, operation);
        if (status == Z_NEED_DICT && !dictionary_.empty()) {
            const int installed = inflateSetDictionary(
                &stream_, dictionary_.data(), static_cast<uInt>(dictionary_.size()));
            if (installed != Z_OK) {
                Fail(Z_NEED_DICT, "bad dictionary");
            }
            status = inflate(&stream_, operation);
        }

        if (status != Z_OK && status != Z_STREAM_END && status != Z_BUF_ERROR) {
            Fail(status, stream_.msg);
        }

        // Remember the autodetected wrapper even when its magic spans multiple writes.
        const auto consumed = inSize - stream_.avail_in;
        if (mode_ == Mode::UNZIP && header_size_ < 2) {
            for (std::size_t index = 0; index < consumed && header_size_ < 2; ++index) {
                header_[header_size_++] = input[index];
            }
        }
        return {
            consumed, outSize - stream_.avail_out, status == Z_STREAM_END, stream_.avail_out == 0};
    }

    /**
     * @brief Reset this engine using the configured initial wrapper and dictionary.
     */
    void Reset() override {
        const int status =
            compress_ ? deflateReset(&stream_) : inflateReset2(&stream_, window_bits_);
        if (status != Z_OK) {
            Fail(status, stream_.msg);
        }
        header_size_ = 0;
        SetInitialDictionary();
    }

    /**
     * @brief Open another gzip member while preserving the first member's format.
     * @param input Nonempty bytes after a completed member.
     * @return True for a subsequent gzip member, false for other formats or zero padding.
     */
    bool StartNextMember(Bytes input) override {
        const bool gzip = mode_ == Mode::GUNZIP ||
                          (header_size_ == 2 && header_[0] == 0x1f && header_[1] == 0x8b);
        if (!gzip || input.front() == 0) {
            return false;
        }

        // The initial wrapper setting still applies to each subsequent member.
        const int status = inflateReset(&stream_);
        if (status != Z_OK) {
            Fail(status, stream_.msg);
        }
        return true;
    }

    /**
     * @brief Check whether valid parameters differ from the encoder's current settings.
     * @param level Proposed zlib compression level.
     * @param strategy Proposed zlib compression strategy.
     * @return True if either requested setting differs from the current one.
     */
    bool NeedsParams(int level, int strategy) const override {
        if (!compress_) {
            return Codec::NeedsParams(level, strategy);
        }
        CheckParams(level, strategy);
        return level != level_ || strategy != strategy_;
    }

    /**
     * @brief Switch level and strategy after the stream has been flushed.
     * @param level Validated zlib level.
     * @param strategy Validated zlib strategy.
     * @param output Writable output slab.
     * @return Output byte count.
     */
    std::size_t SetParams(int level, int strategy, std::span<std::uint8_t> output) override {
        // Discard pointers from the last Step because its borrowed input may have expired.
        const auto size   = static_cast<uInt>(std::min<std::size_t>(output.size(), MaxSlab()));
        stream_.next_in   = nullptr;
        stream_.avail_in  = 0;
        stream_.next_out  = output.data();
        stream_.avail_out = size;
        const int status  = deflateParams(&stream_, level, strategy);
        if (status != Z_OK) {
            Fail(status, stream_.msg);
        }
        level_    = level;
        strategy_ = strategy;
        return size - stream_.avail_out;
    }

private:

    /**
     * @brief Return the largest slab accepted by zlib.
     * @return Maximum native input or output count in bytes.
     */
    static constexpr uInt MaxSlab() noexcept {
        return std::numeric_limits<uInt>::max();
    }

    /**
     * @brief Install a preset dictionary into formats that accept it before processing.
     */
    void SetInitialDictionary() {
        if (dictionary_.empty() || (!compress_ && mode_ != Mode::INFLATE_RAW)) {
            return;
        }
        const auto size   = static_cast<uInt>(dictionary_.size());
        const int  status = compress_ ? deflateSetDictionary(&stream_, dictionary_.data(), size)
                                      : inflateSetDictionary(&stream_, dictionary_.data(), size);
        if (status != Z_OK) {
            Fail(status, stream_.msg);
        }
    }

    /**
     * @brief Release a native stream after successful initialization.
     */
    void Release() noexcept {
        if (compress_) {
            deflateEnd(&stream_);
        } else {
            inflateEnd(&stream_);
        }
    }

    /**
     * @brief Stores the format, direction, and original window argument for resets.
     */
    Mode mode_;
    bool compress_;
    int  window_bits_;

    /**
     * @brief Current encoder level and strategy, preserved across resets.
     */
    int level_;
    int strategy_;

    /**
     * @brief Stable dictionary bytes retained through reset and delayed inflate setup.
     */
    Buffer dictionary_;

    /**
     * @brief Native state plus up to two consumed wrapper bytes for autodetection.
     */
    z_stream     stream_{};
    std::uint8_t header_[2]{};
    std::size_t  header_size_ = 0;
};

}  // namespace

/**
 * @brief Construct the selected zlib-family engine.
 * @param mode Format and direction.
 * @param options Initial settings.
 * @return Owned native engine.
 */
std::unique_ptr<Codec> MakeZlibCodec(Mode mode, const Options& options) {
    if (!IsModeSupported(mode)) {
        throw Error(0, "unsupported", "DEFLATE format is disabled");
    }
    return std::make_unique<ZlibCodec>(mode, options);
}

}  // namespace XOS::Zlib::Detail
