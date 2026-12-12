/**
 * @file zlib-tests.cc
 * @brief Exercises compression formats, streaming state, and asynchronous delivery.
 */

#include "components/zlib/zlib.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <random>
#include <stdexcept>
#include <thread>
#include <utility>

namespace {

using namespace XOS::Zlib;

/**
 * @brief Fail an assertion in debug and release builds.
 * @param condition Requirement under test.
 * @param message Explanation reported on failure.
 */
void Require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Require an operation to throw the expected exception.
 * @tparam Error Expected exception type.
 * @tparam Operation Callable type.
 * @param operation Operation expected to fail.
 * @param message Explanation reported if it succeeds.
 */
template <class Error, class Operation>
void RequireError(Operation&& operation, const char* message) {
    try {
        operation();
    } catch (const Error&) {
        return;
    }
    throw std::runtime_error(message);
}

/**
 * @brief Add one output chunk to a result buffer.
 * @param destination Result being assembled.
 * @param chunk Bytes borrowed for this call.
 */
void Append(Buffer& destination, Bytes chunk) {
    destination.insert(destination.end(), chunk.begin(), chunk.end());
}

/**
 * @brief Generate reproducible input spanning many output slabs.
 * @return Mixed high-entropy bytes and repeated bytes.
 */
Buffer Sample() {
    Buffer       bytes(100'000);
    std::mt19937 random(41);
    for (std::size_t index = 0; index < bytes.size(); ++index) {
        bytes[index] = index % 20 < 17 ? static_cast<std::uint8_t>(random()) : 42;
    }
    return bytes;
}

/**
 * @brief Verify the whole-buffer defaults, text handling, and output limits.
 */
void TestWholeBuffer() {
    // Use both embedded nulls and a multibyte UTF-8 character to check byte preservation.
    const std::string_view text("hello\0\xe4\xb8\xad", 9);
    const auto             gzip = Compress(text);
    Require(DecompressText(gzip) == text, "default gzip text round trip");
    const auto decoded = GunzipSync(gzip).buffer_;
    Require(std::ranges::equal(decoded, AsBytes(text)), "default compression produces gzip");
    Require(Decompress(Compress(""), Format::GZIP, 0).empty(), "zero limit permits empty output");
    RequireError<std::length_error>(
        [&] { (void)DecompressText(gzip, Format::GZIP, text.size() - 1); },
        "text decompression enforces the output limit");
    RequireError<Error>(
        [&] { (void)Decompress(AsBytes("invalid gzip data")); }, "invalid compressed data fails");
}

/**
 * @brief Check metadata estimates, bounded counting, and preallocated output.
 */
void TestDecompressedSize() {
    // Exercise direct writes and incremental growth across several slab boundaries.
    const auto input = Sample();
    for (const auto format :
         {Format::GZIP, Format::ZLIB, Format::DEFLATE_RAW, Format::BROTLI, Format::ZSTD}) {
        const auto compressed = Compress(input, format);
        const auto hint       = EstimateDecompressedSize(compressed, format);
        if (format == Format::GZIP || format == Format::ZSTD) {
            Require(hint == input.size(), "whole-buffer encoder furnishes a size hint");
        } else {
            Require(!hint, "codec has no size metadata");
        }

        const auto measured = MeasureDecompressedSize(compressed, format, input.size());
        Require(measured == input.size(), "measured size matches actual output");
        Buffer output(measured + 1, 0xa5);
        Require(DecompressInto(compressed, output, format) == measured, "fixed output byte count");
        Require(
            std::ranges::equal(Bytes(output).first(measured), input) && output.back() == 0xa5,
            "fixed output writes only the decoded bytes");
    }

    // A gzip trailer describes one member. The measured size includes all decoded members.
    auto gzip = Compress("first");
    Append(gzip, Compress("second"));
    Require(MeasureDecompressedSize(gzip) == 11, "measure concatenated gzip members");
    Buffer tooSmall(10);
    RequireError<std::length_error>(
        [&] { (void)DecompressInto(gzip, tooSmall); }, "reject undersized storage");
    RequireError<std::length_error>(
        [&] { (void)MeasureDecompressedSize(gzip, Format::GZIP, 10); }, "cap measured output");
    RequireError<std::invalid_argument>(
        [&] { (void)DecompressInto(gzip, gzip); }, "reject overlapping input and output");

    const auto empty = Compress("");
    Require(
        EstimateDecompressedSize(empty) == 0 && DecompressInto(empty, {}) == 0,
        "zero decoded size is distinct from a missing hint");
    Require(!EstimateDecompressedSize(Bytes(empty).first(8)), "missing gzip trailer");
    RequireError<Error>(
        [&] { (void)MeasureDecompressedSize(Bytes(gzip).first(gzip.size() - 1)); },
        "measuring rejects a truncated gzip member");

    // A streaming encoder can produce a Zstandard frame without a content size field.
    ZstdOptions options;
    options.params_[Constants::kZstdCContentSizeFlag] = 0;
    const auto zstd                                   = ZstdCompressSync(input, options).buffer_;
    Require(!EstimateDecompressedSize(zstd, Format::ZSTD), "Zstandard content size is optional");
    Require(MeasureDecompressedSize(zstd, Format::ZSTD) == input.size(), "measure unknown frame");
}

/**
 * @brief Check direct destinations, exact limits and inaccurate metadata.
 * @throws std::runtime_error If a codec loses bytes or writes beyond its destination.
 */
void TestDirectOutput() {
    const auto input = Sample();
    for (const auto format :
         {Format::GZIP, Format::ZLIB, Format::DEFLATE_RAW, Format::BROTLI, Format::ZSTD}) {
        const auto encoded = CompressFast(input, format);
        Buffer     guarded(input.size() + 2, 0xa5);
        auto       exact = std::span(guarded).subspan(1, input.size());
        Require(DecompressInto(encoded, exact, format) == input.size(), "exact destination");
        Require(std::ranges::equal(exact, input), "fast compression round trip");
        Require(guarded.front() == 0xa5 && guarded.back() == 0xa5, "exact destination guards");
        const auto text = DecompressText(encoded, format);
        Require(std::ranges::equal(AsBytes(text), input), "binary string round trip");

        /*
         * A short buffer can receive a partial result but must never spill into its suffix.
         */
        exact.back()       = 0x7b;
        const auto limited = TryDecompressInto(encoded, exact.first(input.size() - 1), format);
        Require(!limited && limited.GetError() == std::errc::no_buffer_space, "short destination");
        Require(exact.back() == 0x7b && guarded.back() == 0xa5, "short destination guards");
        RequireError<std::length_error>(
            [&] { (void)DecompressInto(encoded, {}, format); }, "empty destination");
        const auto empty = CompressFast("", format);
        Require(DecompressInto(empty, {}, format) == 0, "empty output at exact limit");
    }

    /*
     * The final gzip member can advertise less than the combined size. Empty
     * members and padding must remain valid after the last writable byte.
     */
    auto joined = Compress(input);
    Append(joined, Compress("!"));
    auto expected = input;
    expected.push_back('!');
    Require(Decompress(joined) == expected, "undersized metadata grows the buffer");
    Require(std::ranges::equal(AsBytes(DecompressText(joined)), expected), "multi-member string");
    Append(joined, Compress(""));
    Buffer destination(expected.size());
    Require(DecompressInto(joined, destination) == expected.size(), "empty final member");
    Require(destination == expected, "concatenated output");
    joined.insert(joined.end(), {0, 0xff, 0xff, 0xff, 0xff});
    Require(Decompress(joined, Format::GZIP, expected.size()) == expected, "untrusted size hint");
    auto damaged = Compress(input);
    damaged[damaged.size() - 8] ^= 1;
    RequireError<Error>([&] { (void)DecompressInto(damaged, destination); }, "checksum failure");

    auto       encoder = CreateGzip();
    Buffer     compressed(input.size() + 256);
    const auto count = encoder.EndInto(input, compressed);
    Require(Decompress(Bytes(compressed).first(count)) == input, "direct encoder");
    encoder.Reset();
    Require(Decompress(encoder.End(input)) == input, "reuse after direct write");
}

/**
 * @brief Check one-shot, streaming, and empty-buffer round trips.
 * @tparam CodecOptions Format-specific options type.
 * @param encoder One-shot encoder.
 * @param decoder One-shot decoder.
 * @param makeEncoder Encoder factory.
 * @param makeDecoder Decoder factory.
 * @param options Settings with a small output slab.
 * @param input Input bytes borrowed for the test.
 */
template <class CodecOptions>
void RoundTrip(
    Result (*encoder)(Bytes, const CodecOptions&),
    Result (*decoder)(Bytes, const CodecOptions&),
    auto                makeEncoder,
    auto                makeDecoder,
    const CodecOptions& options,
    const Buffer&       input) {
    const auto compressed = encoder(input, options);
    const auto decoded    = decoder(compressed.buffer_, options);
    Require(decoded.buffer_ == input, "one-shot format round trip");
    Require(
        decoded.engine_ && decoded.engine_->BytesWritten() == compressed.buffer_.size(),
        "one-shot engine input accounting");
    Require(
        decoder(encoder({}, options).buffer_, options).buffer_.empty(),
        "empty one-shot frame round trip");

    // Force encoder flushing and decoder boundaries to cross native output slabs.
    const Bytes source(input);
    auto        stream  = makeEncoder(options);
    auto        encoded = stream.Write(source.first(333));
    Append(encoded, stream.Flush());
    Append(encoded, stream.Write(source.subspan(333, 4096)));
    Append(encoded, stream.End(source.subspan(4429)));
    Require(stream.BytesWritten() == input.size(), "encoder input accounting");

    auto   reader = makeDecoder(options);
    Buffer restored;
    for (std::size_t offset = 0; offset < encoded.size();) {
        const auto size = std::min<std::size_t>(47, encoded.size() - offset);
        Append(restored, reader.Write(Bytes(encoded).subspan(offset, size)));
        offset += size;
    }
    Append(restored, reader.End());
    Require(restored == input, "incremental format round trip");
    Require(reader.BytesWritten() == encoded.size(), "incremental input accounting");

    reader.Reset();
    Require(reader.End(compressed.buffer_) == input, "decoder reset round trip");
    Require(
        reader.BytesWritten() == encoded.size() + compressed.buffer_.size(),
        "decoder reset preserves cumulative accounting");
    stream.Reset();
    Require(decoder(stream.End(input), options).buffer_ == input, "encoder reset round trip");
}

/**
 * @brief Check all codec families and interoperability-sensitive zlib behaviors.
 */
void TestCodecs() {
    const auto input = Sample();

    Options options;
    options.chunk_size_ = 64;
    options.info_       = true;
    BrotliOptions brotli;
    brotli.chunk_size_                             = 64;
    brotli.info_                                   = true;
    brotli.params_[Constants::kBrotliParamQuality] = 4;
    ZstdOptions zstd;
    zstd.chunk_size_ = 64;
    zstd.info_       = true;

    RoundTrip(DeflateSync, InflateSync, CreateDeflate, CreateInflate, options, input);
    RoundTrip(DeflateRawSync, InflateRawSync, CreateDeflateRaw, CreateInflateRaw, options, input);
    RoundTrip(GzipSync, GunzipSync, CreateGzip, CreateGunzip, options, input);
    RoundTrip(GzipSync, UnzipSync, CreateGzip, CreateUnzip, options, input);
    RoundTrip(DeflateSync, UnzipSync, CreateDeflate, CreateUnzip, options, input);
    RoundTrip(
        BrotliCompressSync,
        BrotliDecompressSync,
        CreateBrotliCompress,
        CreateBrotliDecompress,
        brotli,
        input);
    RoundTrip(
        ZstdCompressSync,
        ZstdDecompressSync,
        CreateZstdCompress,
        CreateZstdDecompress,
        zstd,
        input);

    // Verify that both wrapped and raw deflate restore the supplied dictionary after reset.
    options.dictionary_.assign(input.begin(), input.begin() + 2048);
    RoundTrip(DeflateSync, InflateSync, CreateDeflate, CreateInflate, options, input);
    RoundTrip(DeflateRawSync, InflateRawSync, CreateDeflateRaw, CreateInflateRaw, options, input);
    const auto dictEncoded = DeflateSync(input, options).buffer_;
    RequireError<std::runtime_error>([&] { (void)InflateSync(dictEncoded); }, "missing dictionary");

    zstd.dictionary_ = options.dictionary_;
    RoundTrip(
        ZstdCompressSync,
        ZstdDecompressSync,
        CreateZstdCompress,
        CreateZstdDecompress,
        zstd,
        input);
    zstd.pledged_src_size_ = input.size();
    Require(
        ZstdDecompressSync(ZstdCompressSync(input, zstd).buffer_, zstd).buffer_ == input,
        "Zstandard pledged size");
    zstd.pledged_src_size_ = input.size() + 1;
    RequireError<std::runtime_error>([&] { (void)ZstdCompressSync(input, zstd); }, "wrong pledge");

    const auto first  = GzipSync(AsBytes("first")).buffer_;
    const auto second = GzipSync(AsBytes("second")).buffer_;
    auto       unzip  = CreateUnzip();
    auto       joined = unzip.Write(Bytes(first).first(1));
    Append(joined, unzip.Write(Bytes(first).subspan(1)));
    Append(joined, unzip.End(second));
    Require(
        joined == Buffer({'f', 'i', 'r', 's', 't', 's', 'e', 'c', 'o', 'n', 'd'}),
        "split gzip magic and concatenated members");

    auto mixed = first;
    Append(mixed, DeflateSync(AsBytes("second")).buffer_);
    Require(UnzipSync(mixed).buffer_ == joined, "UNZIP detects a wrapped member after gzip");

    auto trailing = first;
    trailing.insert(trailing.end(), {0, 1});
    Require(
        GunzipSync(trailing, options).engine_->BytesWritten() == first.size(),
        "gzip zero padding and consumed size");
    Options strict;
    strict.reject_garbage_after_end_ = true;
    try {
        (void)GunzipSync(trailing, strict);
        throw std::logic_error("strict gzip should reject trailing bytes");
    } catch (const Error& error) {
        Require(error.Code() == "ERR_TRAILING_JUNK_AFTER_STREAM_END", "strict gzip error code");
    }
    trailing[first.size()] = 3;
    RequireError<std::runtime_error>([&] { (void)GunzipSync(trailing); }, "gzip trailing junk");
    RequireError<std::runtime_error>(
        [&] { (void)GunzipSync(Bytes(first).first(first.size() - 1)); }, "gzip truncation");

    Options partial;
    partial.finish_flush_ = Constants::kZSyncFlush;
    Require(
        GunzipSync(Bytes(first).first(first.size() - 1), partial).buffer_.size() == 5,
        "alternate finish flush allows partial gzip input");
    partial.max_output_length_ = 4;
    RequireError<std::length_error>([&] { (void)GunzipSync(first, partial); }, "output limit");

    auto deflate = CreateDeflate();
    auto changed = deflate.Write(Bytes(input).first(30'000));
    Append(changed, deflate.Params(1, Constants::kZRle));
    Append(changed, deflate.End(Bytes(input).subspan(30'000)));
    Require(InflateSync(changed).buffer_ == input, "dynamic deflate parameters");
    RequireError<std::logic_error>([&] { (void)deflate.Write(input); }, "write after End");
    Require(
        Crc32("123456789") == 0xcbf43926 && Crc32("456789", Crc32("123")) == 0xcbf43926,
        "CRC-32 canonical checksum and seeded update");
    int status = 0;
    Require(
        Codes::Value("Z_DATA_ERROR", status) && Codes::Name(status) == "Z_DATA_ERROR",
        "bidirectional status mapping");
}

#if defined(XOS_ZLIB_HAS_ASYNC)
/**
 * @brief Verify that asynchronous success and error callbacks execute on the origin thread.
 */
void TestAsync() {
    XOS::Common::TaskRunner worker(1, 4);
    XOS::Common::RunLoop    origin(4);
    const AsyncContext      context{worker, origin};
    const auto              thread    = std::this_thread::get_id();
    const auto              input     = Sample();
    int                     completed = 0;
    bool                    encoded   = false;
    bool                    failed    = false;

    auto done = [&] {
        if (++completed == 2) {
            origin.Quit();
        }
    };
    auto success = Gzip(context, input, Completion([&](std::exception_ptr error, Result result) {
                            encoded = !error && std::this_thread::get_id() == thread &&
                                      GunzipSync(result.buffer_).buffer_ == input;
                            done();
                        }));
    auto invalid = Gunzip(
        context, AsBytes("invalid gzip"), Completion([&](std::exception_ptr error, Result result) {
            failed = error && result.buffer_.empty() && std::this_thread::get_id() == thread;
            done();
        }));
    Require(success && invalid, "async scheduling");
    Require(!Gzip(context, input, Completion{}), "reject empty callback");
    origin.Run();
    Require(encoded && failed, "async success and failure delivery");
}
#endif

/**
 * @brief Read an interoperability fixture as bytes.
 * @param path Location of the input file.
 * @return Owned fixture bytes.
 */
Buffer Read(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    Require(static_cast<bool>(input), "open interoperability fixture");
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

/**
 * @brief Write C++ output for the Node.js decoder.
 * @param path Location of the output file.
 * @param data Bytes borrowed for the call.
 */
void Write(const std::filesystem::path& path, Bytes data) {
    std::ofstream output(path, std::ios::binary);
    output.write(
        reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    Require(static_cast<bool>(output), "write interoperability fixture");
}

/**
 * @brief Decode Node.js fixtures and produce files for Node.js to decode.
 * @param directory Directory containing the cross-runtime fixtures.
 */
void TestNode(const std::filesystem::path& directory) {
    const auto expected = Read(directory / "input");
    const auto check    = [&](const std::string& name, Format format) {
        const auto encoded = Read(directory / (name + ".node"));
        Require(Decompress(encoded, format, expected.size()) == expected, "decode Node.js data");
        Write(directory / (name + ".cpp"), Compress(expected, format));
        Write(directory / (name + ".fast"), CompressFast(expected, format));
    };
    check("deflate", Format::ZLIB);
    check("raw", Format::DEFLATE_RAW);
    check("gzip", Format::GZIP);
    check("brotli", Format::BROTLI);
    check("zstd", Format::ZSTD);
}

}  // namespace

/**
 * @brief Run codec tests and optionally the Node.js exchange tests.
 * @param argc Argument count.
 * @param argv Optional fixture directory in the first argument.
 * @return Zero on success or one on failure.
 */
int main(int argc, char** argv) {
    try {
        TestWholeBuffer();
        TestDecompressedSize();
        TestDirectOutput();
        TestCodecs();
#if defined(XOS_ZLIB_HAS_ASYNC)
        TestAsync();
#endif
        if (argc > 1) {
            TestNode(argv[1]);
        }
        std::cout << "zlib tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
