/**
 * @file zstd-codec.cc
 * @brief Adapts native Zstandard stream processing.
 */

#include "codec.h"

#include "error.h"

#include <stdexcept>

#include <zstd.h>
#include <zstd_errors.h>

namespace XOS::Zlib::Detail {
namespace {

/**
 * @brief Find the symbolic name associated with a native Zstandard status.
 * @param status Native Zstandard status.
 * @return Static status name.
 */
std::string_view ErrorCode(ZSTD_ErrorCode status) noexcept {
    switch (status) {
    case ZSTD_error_no_error:                   return "ZSTD_error_no_error";
    case ZSTD_error_GENERIC:                    return "ZSTD_error_GENERIC";
    case ZSTD_error_prefix_unknown:             return "ZSTD_error_prefix_unknown";
    case ZSTD_error_version_unsupported:        return "ZSTD_error_version_unsupported";
    case ZSTD_error_frameParameter_unsupported: return "ZSTD_error_frameParameter_unsupported";
    case ZSTD_error_frameParameter_windowTooLarge:
        return "ZSTD_error_frameParameter_windowTooLarge";
    case ZSTD_error_corruption_detected:       return "ZSTD_error_corruption_detected";
    case ZSTD_error_checksum_wrong:            return "ZSTD_error_checksum_wrong";
    case ZSTD_error_literals_headerWrong:      return "ZSTD_error_literals_headerWrong";
    case ZSTD_error_dictionary_corrupted:      return "ZSTD_error_dictionary_corrupted";
    case ZSTD_error_dictionary_wrong:          return "ZSTD_error_dictionary_wrong";
    case ZSTD_error_dictionaryCreation_failed: return "ZSTD_error_dictionaryCreation_failed";
    case ZSTD_error_parameter_unsupported:     return "ZSTD_error_parameter_unsupported";
    case ZSTD_error_parameter_combination_unsupported:
        return "ZSTD_error_parameter_combination_unsupported";
    case ZSTD_error_parameter_outOfBound:    return "ZSTD_error_parameter_outOfBound";
    case ZSTD_error_tableLog_tooLarge:       return "ZSTD_error_tableLog_tooLarge";
    case ZSTD_error_maxSymbolValue_tooLarge: return "ZSTD_error_maxSymbolValue_tooLarge";
    case ZSTD_error_maxSymbolValue_tooSmall: return "ZSTD_error_maxSymbolValue_tooSmall";
    case ZSTD_error_stabilityCondition_notRespected:
        return "ZSTD_error_stabilityCondition_notRespected";
    case ZSTD_error_stage_wrong:                  return "ZSTD_error_stage_wrong";
    case ZSTD_error_init_missing:                 return "ZSTD_error_init_missing";
    case ZSTD_error_memory_allocation:            return "ZSTD_error_memory_allocation";
    case ZSTD_error_workSpace_tooSmall:           return "ZSTD_error_workSpace_tooSmall";
    case ZSTD_error_dstSize_tooSmall:             return "ZSTD_error_dstSize_tooSmall";
    case ZSTD_error_srcSize_wrong:                return "ZSTD_error_srcSize_wrong";
    case ZSTD_error_dstBuffer_null:               return "ZSTD_error_dstBuffer_null";
    case ZSTD_error_noForwardProgress_destFull:   return "ZSTD_error_noForwardProgress_destFull";
    case ZSTD_error_noForwardProgress_inputEmpty: return "ZSTD_error_noForwardProgress_inputEmpty";
    default:                                      return "ZSTD_error_GENERIC";
    }
}

/**
 * @brief Convert a native Zstandard failure into an exception.
 * @param status Value returned by the native Zstandard API.
 * @throws Error If the status reports an error.
 */
void Check(std::size_t status) {
    if (ZSTD_isError(status)) {
        const auto error = ZSTD_getErrorCode(status);
        throw Error(error, ErrorCode(error), ZSTD_getErrorName(status));
    }
}

/**
 * @brief Owns the native Zstandard context and its pledged input size.
 */
class ZstdCodec final : public Codec {
public:

    /**
     * @brief Initialize the selected direction with its parameters and dictionary.
     * @param mode Zstandard direction.
     * @param options Initial configuration borrowed during construction.
     */
    ZstdCodec(Mode mode, const ZstdOptions& options)
        : Codec(ZSTD_e_continue, ZSTD_e_end, ZSTD_e_flush, ZSTD_e_end),
          pledged_size_(options.pledged_src_size_) {
        if (mode == Mode::ZSTD_COMPRESS) {
            // Node.js represents this number as a nonnegative safe integer.
            if (pledged_size_ && *pledged_size_ > (std::uint64_t{1} << 53) - 1) {
                throw std::invalid_argument("invalid Zstandard pledged source size");
            }
            encoder_.reset(ZSTD_createCCtx());
            if (!encoder_) {
                throw std::bad_alloc();
            }

            for (const auto& [key, value] : options.params_) {
                Check(ZSTD_CCtx_setParameter(
                    encoder_.get(), static_cast<ZSTD_cParameter>(key), value));
            }
            Check(ZSTD_CCtx_loadDictionary(
                encoder_.get(), options.dictionary_.data(), options.dictionary_.size()));
        } else {
            decoder_.reset(ZSTD_createDCtx());
            if (!decoder_) {
                throw std::bad_alloc();
            }

            for (const auto& [key, value] : options.params_) {
                Check(ZSTD_DCtx_setParameter(
                    decoder_.get(), static_cast<ZSTD_dParameter>(key), value));
            }
            Check(ZSTD_DCtx_loadDictionary(
                decoder_.get(), options.dictionary_.data(), options.dictionary_.size()));
        }
        Reset();
    }

    /**
     * @brief Process a bounded input and output chunk with Zstandard.
     * @param input Available input bytes.
     * @param output Writable output slab.
     * @param kind Native encoder operation, ignored by the decoder.
     * @return Consumed bytes, produced bytes, and whether a frame completed.
     */
    CodecStep Step(Bytes input, std::span<std::uint8_t> output, int kind) override {
        // Zstandard reports progress in the cursor positions of its two spans.
        ZSTD_inBuffer  source{input.data(), input.size(), 0};
        ZSTD_outBuffer target{output.data(), output.size(), 0};
        if (encoder_) {
            // Check the pledge explicitly because ending on the first native call implies its size.
            if (pledged_size_ && (input.size() > *pledged_size_ - size_ ||
                                  (kind == ZSTD_e_end && input.size() != *pledged_size_ - size_))) {
                throw Error(
                    ZSTD_error_srcSize_wrong,
                    "ZSTD_error_srcSize_wrong",
                    ZSTD_getErrorString(ZSTD_error_srcSize_wrong));
            }
            const auto pending = ZSTD_compressStream2(
                encoder_.get(), &target, &source, static_cast<ZSTD_EndDirective>(kind));
            Check(pending);
            size_ += source.pos;
            return {
                source.pos,
                target.pos,
                kind == ZSTD_e_end && pending == 0,
                kind != ZSTD_e_continue && pending != 0};
        }

        // Stop when the native decoder finishes its first frame, as node:zlib does.
        const auto pending = ZSTD_decompressStream(decoder_.get(), &target, &source);
        Check(pending);
        return {source.pos, target.pos, pending == 0, target.pos == target.size};
    }

    /**
     * @brief Clear the session while retaining native parameters and the loaded dictionary.
     */
    void Reset() override {
        if (encoder_) {
            Check(ZSTD_CCtx_reset(encoder_.get(), ZSTD_reset_session_only));
            if (pledged_size_) {
                Check(ZSTD_CCtx_setPledgedSrcSize(encoder_.get(), *pledged_size_));
            }
        } else {
            Check(ZSTD_DCtx_reset(decoder_.get(), ZSTD_reset_session_only));
        }
        size_ = 0;
    }

    /**
     * @brief Match the Node.js Zstandard decoder's partial-frame output at end of input.
     * @param kind Validated native flush operation.
     * @return True only when a Zstandard encoder must finish.
     */
    bool RequiresEnd(int kind) const override {
        return encoder_ && Codec::RequiresEnd(kind);
    }

private:

    /**
     * @brief Owns the encoder or decoder. Only one context is active.
     */
    std::unique_ptr<ZSTD_CCtx, decltype(&ZSTD_freeCCtx)> encoder_{nullptr, ZSTD_freeCCtx};
    std::unique_ptr<ZSTD_DCtx, decltype(&ZSTD_freeDCtx)> decoder_{nullptr, ZSTD_freeDCtx};

    /**
     * @brief Expected input length and bytes consumed so far in the current encoder session.
     */
    std::optional<std::uint64_t> pledged_size_;
    std::uint64_t                size_ = 0;
};

}  // namespace

/**
 * @brief Create a Zstandard stream engine.
 * @param mode Requested direction.
 * @param options Encoder or decoder settings.
 * @return Owned native engine.
 */
std::unique_ptr<Codec> MakeZstdCodec(Mode mode, const ZstdOptions& options) {
    return std::make_unique<ZstdCodec>(mode, options);
}

}  // namespace XOS::Zlib::Detail
