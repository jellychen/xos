/**
 * @file brotli-codec.cc
 * @brief Adapts the streaming Brotli encoder and decoder.
 */

#include "codec.h"

#include "error.h"

#include <stdexcept>
#include <utility>

#include <brotli/decode.h>
#include <brotli/encode.h>

namespace XOS::Zlib::Detail {
namespace {

/**
 * @brief Owns either Brotli's compression state or its decompression state.
 */
class BrotliCodec final : public Codec {
public:

    /**
     * @brief Create and configure a Brotli engine.
     * @param mode Brotli direction.
     * @param options Indexed Brotli parameters.
     */
    BrotliCodec(Mode mode, const BrotliOptions& options)
        : Codec(
              BROTLI_OPERATION_PROCESS,
              BROTLI_OPERATION_FINISH,
              BROTLI_OPERATION_FLUSH,
              BROTLI_OPERATION_EMIT_METADATA),
          compress_(mode == Mode::BROTLI_COMPRESS),
          params_(options.params_) {
        Reset();
    }

    /**
     * @brief Process one bounded chunk with the selected Brotli direction.
     * @param input Available input bytes.
     * @param output Writable output slab.
     * @param kind Native encoder operation, ignored by the decoder.
     * @return Progress and member completion.
     */
    CodecStep Step(Bytes input, std::span<std::uint8_t> output, int kind) override {
        // Both APIs advance their pointers and report the remaining byte counts.
        const auto* nextInput       = input.data();
        auto*       nextOutput      = output.data();
        auto        remainingInput  = input.size();
        auto        remainingOutput = output.size();

        if (compress_) {
            if (!BrotliEncoderCompressStream(
                    encoder_.get(),
                    static_cast<BrotliEncoderOperation>(kind),
                    &remainingInput,
                    &nextInput,
                    &remainingOutput,
                    &nextOutput,
                    nullptr)) {
                throw Error(0, "ERR_BROTLI_COMPRESSION_FAILED", "Brotli compression failed");
            }
            return {
                input.size() - remainingInput,
                output.size() - remainingOutput,
                BrotliEncoderIsFinished(encoder_.get()) != BROTLI_FALSE,
                BrotliEncoderHasMoreOutput(encoder_.get()) != BROTLI_FALSE};
        }

        // A decoder stops at its first complete stream and leaves trailing input untouched.
        const auto status = BrotliDecoderDecompressStream(
            decoder_.get(), &remainingInput, &nextInput, &remainingOutput, &nextOutput, nullptr);
        if (status == BROTLI_DECODER_RESULT_ERROR) {
            const auto error = BrotliDecoderGetErrorCode(decoder_.get());
            throw Error(
                error,
                std::string("ERR_") + BrotliDecoderErrorString(error),
                "Brotli decompression failed");
        }
        return {
            input.size() - remainingInput,
            output.size() - remainingOutput,
            status == BROTLI_DECODER_RESULT_SUCCESS,
            status == BROTLI_DECODER_RESULT_NEEDS_MORE_OUTPUT};
    }

    /**
     * @brief Recreate the active Brotli context with its original parameters.
     * @throws std::bad_alloc If Brotli cannot allocate its state.
     * @throws std::invalid_argument If a parameter is not accepted by the native context.
     */
    void Reset() override {
        if (compress_) {
            // Commit the replacement only after all options were accepted.
            decltype(encoder_) encoder(
                BrotliEncoderCreateInstance(nullptr, nullptr, nullptr),
                BrotliEncoderDestroyInstance);
            if (!encoder) {
                throw std::bad_alloc();
            }
            for (const auto& [key, value] : params_) {
                if (key < BROTLI_PARAM_MODE || key > BROTLI_PARAM_NDIRECT ||
                    !BrotliEncoderSetParameter(
                        encoder.get(), static_cast<BrotliEncoderParameter>(key), value)) {
                    throw std::invalid_argument("invalid Brotli encoder parameter");
                }
            }
            encoder_ = std::move(encoder);
            return;
        }

        decltype(decoder_) decoder(
            BrotliDecoderCreateInstance(nullptr, nullptr, nullptr), BrotliDecoderDestroyInstance);
        if (!decoder) {
            throw std::bad_alloc();
        }
        for (const auto& [key, value] : params_) {
            if (key < BROTLI_DECODER_PARAM_DISABLE_RING_BUFFER_REALLOCATION ||
                key > BROTLI_DECODER_PARAM_LARGE_WINDOW ||
                !BrotliDecoderSetParameter(
                    decoder.get(), static_cast<BrotliDecoderParameter>(key), value)) {
                throw std::invalid_argument("invalid Brotli decoder parameter");
            }
        }
        decoder_ = std::move(decoder);
    }

private:

    /**
     * @brief Stores the codec direction and parameters retained across resets.
     */
    bool                         compress_;
    std::map<int, std::uint32_t> params_;

    /**
     * @brief Owns the encoder or decoder. Only the selected direction has native state.
     */
    std::unique_ptr<BrotliEncoderState, decltype(&BrotliEncoderDestroyInstance)> encoder_{
        nullptr,
        BrotliEncoderDestroyInstance};
    std::unique_ptr<BrotliDecoderState, decltype(&BrotliDecoderDestroyInstance)> decoder_{
        nullptr,
        BrotliDecoderDestroyInstance};
};

}  // namespace

/**
 * @brief Create a Brotli stream engine.
 * @param mode Requested direction.
 * @param options Initial configuration.
 * @return Owned native engine.
 */
std::unique_ptr<Codec> MakeBrotliCodec(Mode mode, const BrotliOptions& options) {
    return std::make_unique<BrotliCodec>(mode, options);
}

}  // namespace XOS::Zlib::Detail
