/**
 * @file buffered-tests.cc
 * @brief Exercises read-ahead, write buffering, and deterministic short transfers.
 */

#include "test-support.h"

#include <algorithm>
#include <array>

namespace XOS::IO::Test {

namespace {

/**
 * @brief Unseekable raw endpoint with explicit read chunks and write allowance.
 */
class ScriptedRaw final : public RawIOBase {
public:

    /**
     * @brief Report read capability while open.
     * @return True while open.
     */
    bool IsReadable() const noexcept override {
        return !IsClosed();
    }

    /**
     * @brief Report write capability while open.
     * @return True while open.
     */
    bool IsWritable() const noexcept override {
        return !IsClosed();
    }

    /**
     * @brief Read a scripted chunk. Empty scripts indicate EOF.
     * @param output Borrowed destination.
     * @return Number of bytes and a scripted would-block status.
     */
    Transfer ReadInto(std::span<std::byte> output) override {
        const auto chunk = next_ < input_.size() ? input_[next_++] : "";
        if (chunk == "-") {
            return {0, std::make_error_code(std::errc::operation_would_block)};
        }
        const auto bytes = AsBytes(chunk);
        Require(bytes.size() <= output.size(), "fixture chunk exceeds supplied storage");
        std::ranges::copy(bytes, output.begin());
        return {bytes.size(), {}};
    }

    /**
     * @brief Accept at most the current allowance.
     * @param input Borrowed source.
     * @return Accepted bytes, or would-block when no room remains.
     */
    Transfer Write(std::span<const std::byte> input) override {
        const auto count = std::min(input.size(), allowance_);
        if (count == 0) {
            return {0, std::make_error_code(std::errc::operation_would_block)};
        }
        output_.append(AsChars(input.first(count)));
        allowance_ -= count;
        return {count, {}};
    }

    /**
     * @brief Fixture output and number of bytes the raw writer will still accept.
     */
    std::string output_;
    std::size_t allowance_ = 0;

private:

    /**
     * @brief Input script with would-block events represented by a hyphen.
     */
    const std::array<std::string_view, 4> input_{"-", "-", "ab", "c"};

    /**
     * @brief Index of the next simulated read.
     */
    std::size_t next_ = 0;
};

}  // namespace

/**
 * @brief Assert logical positioning, random writes, flush visibility, and detach.
 * @throws std::runtime_error On a failed assertion.
 */
void TestBuffered() {
    auto           bytes = std::make_unique<BytesIO>(AsBytes("abcdefgh"));
    auto*          raw   = bytes.get();
    BufferedRandom stream(std::move(bytes), 4);
    Require(
        AsChars(Take(stream.Peek())) == "abcd" && Take(stream.Tell()) == 0,
        "peek does not advance cursor");
    Require(
        AsChars(Take(stream.Read(2))) == "ab" && Take(raw->Tell()) == 4, "raw cursor read ahead");
    Require(
        stream.Write(AsBytes("XYZ")).count_ == 3 && Take(stream.Tell()) == 5,
        "write begins at logical cursor");
    Require(
        Take(stream.Seek(0)) == 0 && AsChars(Take(stream.Read())) == "abXYZfgh",
        "seek flushes writes");
    Require(
        Take(stream.Seek(5)) == 5 && Take(stream.Truncate()) == 5, "truncate uses logical cursor");
    const auto detached = Take(stream.Detach());
    Require(
        detached.get() == raw && stream.IsClosed(),
        "detach disarms wrapper and transfers ownership");
    Require(AsChars(Take(raw->GetValue())) == "abXYZ", "detached stream holds updated bytes");

    auto           output = std::make_unique<BytesIO>();
    auto*          sink   = output.get();
    BufferedRWPair pair(std::make_unique<BytesIO>(AsBytes("ab\ncd")), std::move(output), 4);
    Require(AsChars(Take(pair.ReadLine())) == "ab\n", "paired reader sees its own endpoint");
    Require(
        pair.Write(AsBytes("xyz")).count_ == 3 && Take(sink->GetValue()).empty(),
        "writer buffers output");
    Require(
        !pair.Flush() && AsChars(Take(sink->GetValue())) == "xyz", "flush makes output visible");
    Require(!pair.Close() && sink->IsClosed(), "close pair endpoints");
}

/**
 * @brief Distinguish would-block from EOF and retry only unaccepted bytes.
 * @throws std::runtime_error On a failed assertion.
 */
void TestNonblocking() {
    auto source = std::make_unique<ScriptedRaw>();
    auto result = source->Read(4);
    Require(!result && WouldBlock(result.GetError()), "raw would-block differs from EOF");
    BufferedReader reader(std::move(source), 4);
    const auto     blocked = reader.Read(4);
    Require(!blocked && WouldBlock(blocked.GetError()), "buffered would-block differs from EOF");
    Require(AsChars(Take(reader.Read1(4))) == "ab", "read1 issues no second read");
    std::array<std::byte, 4> buffer{std::byte{'-'}, std::byte{'-'}, std::byte{'-'}, std::byte{'-'}};
    const auto               read = reader.Read1Into(buffer);
    Require(
        !read.error_ && read.count_ == 1 && AsChars(buffer) == "c---",
        "readinto1 preserves unwritten suffix");
    Require(Take(reader.Read(4)).empty(), "EOF appears as empty data");

    auto           raw  = std::make_unique<ScriptedRaw>();
    auto*          sink = raw.get();
    BufferedWriter writer(std::move(raw), 4);
    Require(writer.Write(AsBytes("ab")).count_ == 2, "first write fills part of the buffer");
    sink->allowance_   = 1;
    const auto partial = writer.Write(AsBytes("cdefgh"));
    Require(
        partial.count_ == 3 && WouldBlock(partial.error_) && sink->output_ == "a",
        "report bytes accepted before the sink blocks");
    sink->allowance_ = 8;
    Require(writer.Write(AsBytes("fgh")).count_ == 3 && !writer.Flush(), "retry unaccepted suffix");
    Require(sink->output_ == "abcdefgh", "no bytes duplicated or lost after retry");
}

}  // namespace XOS::IO::Test
