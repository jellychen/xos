/**
 * @file generator.cc
 * @brief Implements the MT19937 engine and integer and byte sampling.
 */

#include "generator.h"
#include "range.h"
#include "../numerics/secure-random.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>

namespace XOS::Common::Random {
namespace {

/**
 * @brief High bit retained from the oldest word when advancing the MT19937 state.
 */
constexpr std::uint32_t kUpperWordMask = 0x80000000U;

/**
 * @brief Seed the thread-local engine even on hosts without a secure entropy source.
 * @return Noncryptographic default generator.
 */
Generator MakeDefault() noexcept {
    Generator engine;
    if (engine.SeedFromSystem()) {
        static std::atomic<std::uint64_t> counter{0};
        const auto now     = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto ordinal = counter.fetch_add(1, std::memory_order_relaxed);
        engine.Seed(static_cast<std::uint64_t>(now) + ordinal * 0x9e3779b97f4a7c15ULL);
    }
    return engine;
}

}  // namespace

/**
 * @brief Initialize the usual default deterministic seed.
 */
Generator::Generator() noexcept : Generator(std::uint64_t{5489}) {
}

/**
 * @brief Initialize an engine from an unsigned seed.
 * @param seed Reproducible starting value.
 */
Generator::Generator(std::uint64_t seed) noexcept {
    Seed(seed);
}

/**
 * @brief Feed an unsigned integer's significant words to MT19937.
 * @param seed Fixed-width integer seed.
 */
void Generator::Seed(std::uint64_t seed) noexcept {
    const std::uint32_t words[]{
        static_cast<std::uint32_t>(seed), static_cast<std::uint32_t>(seed >> 32)};
    Seed(words);
}

/**
 * @brief Apply MT19937's array initialization to significant seed words.
 * @param words Borrowed seed words in increasing significance.
 */
void Generator::Seed(std::span<const std::uint32_t> words) noexcept {
    while (words.size() > 1 && words.back() == 0) {
        words = words.first(words.size() - 1);
    }
    constexpr std::uint32_t kZero = 0;
    if (words.empty()) {
        words = std::span(&kZero, 1);
    }

    auto& state = state_.words_;
    state[0]    = 19650218U;
    for (std::size_t index = 1; index < state.size(); ++index) {
        const auto previous = state[index - 1];
        state[index] =
            1812433253U * (previous ^ (previous >> 30)) + static_cast<std::uint32_t>(index);
    }
    std::size_t index = 1;
    std::size_t input = 0;
    for (auto count = std::max(state.size(), words.size()); count > 0; --count) {
        const auto previous = state[index - 1];
        state[index] = (state[index] ^ ((previous ^ (previous >> 30)) * 1664525U)) + words[input] +
                       static_cast<std::uint32_t>(input);
        if (++index == state.size()) {
            state[0] = state.back();
            index    = 1;
        }
        if (++input == words.size()) {
            input = 0;
        }
    }
    for (auto count = state.size() - 1; count > 0; --count) {
        const auto previous = state[index - 1];
        state[index]        = (state[index] ^ ((previous ^ (previous >> 30)) * 1566083941U)) -
                       static_cast<std::uint32_t>(index);
        if (++index == state.size()) {
            state[0] = state.back();
            index    = 1;
        }
    }
    state[0]      = kUpperWordMask;
    state_.index_ = state.size();
    state_.gaussian_.reset();
}

/**
 * @brief Pack a length-delimited seed into portable little-endian words.
 * @param bytes Borrowed seed data.
 */
void Generator::Seed(std::span<const std::byte> bytes) {
    const auto                 words = bytes.size() / 4 + (bytes.size() % 4 != 0);
    std::vector<std::uint32_t> input(words + 3);
    for (std::size_t index = 0; index < bytes.size(); ++index) {
        input[index / 4] |= std::to_integer<std::uint32_t>(bytes[index]) << ((index % 4) * 8);
    }
    const auto length = static_cast<std::uint64_t>(bytes.size());
    input[words]      = static_cast<std::uint32_t>(length);
    input[words + 1]  = static_cast<std::uint32_t>(length >> 32);
    input[words + 2]  = 1;
    Seed(input);
}

/**
 * @brief Borrow a string's bytes as seed material.
 * @param text Seed text.
 */
void Generator::Seed(std::string_view text) {
    Seed(std::as_bytes(std::span<const char>(text.data(), text.size())));
}

/**
 * @brief Fill seed words from the OS before changing state.
 * @return Entropy status.
 */
std::error_code Generator::SeedFromSystem() noexcept {
    std::array<std::uint32_t, 8> words;
    const auto error = XOS::Common::FillRandomBytes(std::as_writable_bytes(std::span(words)));
    if (!error) {
        Seed(words);
    }
    return error;
}

/**
 * @brief Borrow the current state.
 * @return State valid while this generator is alive.
 */
const State& Generator::GetState() const noexcept {
    return state_;
}

/**
 * @brief Reject snapshots that cannot produce a nonzero MT19937 sequence after twisting.
 * @param state Input state.
 * @return Empty code on success or a validation error.
 */
std::error_code Generator::SetState(const State& state) noexcept {
    // The first word's lower 31 bits do not contribute to the next twist.
    if (state.index_ > state.words_.size() ||
        (state.gaussian_ && !std::isfinite(*state.gaussian_)) ||
        ((state.words_.front() & kUpperWordMask) == 0 &&
         std::all_of(
             state.words_.begin() + 1, state.words_.end(), [](auto word) { return word == 0; }))) {
        return std::make_error_code(std::errc::invalid_argument);
    }
    state_ = state;
    return {};
}

/**
 * @brief Twist exhausted state and temper the next word.
 * @return Next MT19937 32-bit output.
 */
Generator::result_type Generator::operator()() noexcept {
    auto& words = state_.words_;
    if (state_.index_ == words.size()) {
        for (std::size_t index = 0; index < words.size(); ++index) {
            const auto next     = (index + 1) % words.size();
            const auto combined = (words[index] & kUpperWordMask) | (words[next] & ~kUpperWordMask);
            words[index]        = words[(index + 397) % words.size()] ^ (combined >> 1) ^
                           ((combined & 1U) ? 0x9908b0dfU : 0U);
        }
        state_.index_ = 0;
    }
    auto word = words[state_.index_++];
    word ^= word >> 11;
    word ^= (word << 7) & 0x9d2c5680U;
    word ^= (word << 15) & 0xefc60000U;
    return word ^ (word >> 18);
}

/**
 * @brief Combine high bits from two words into an exact 53-bit fraction.
 * @return Sample in [0, 1).
 */
double Generator::Random() noexcept {
    const auto high = std::uint64_t{(*this)() >> 5};
    const auto low  = (*this)() >> 6;
    return static_cast<double>((high << 26) | low) * 0x1.0p-53;
}

/**
 * @brief Return up to two words with the final word restricted to the requested bits.
 * @param bits Number of bits.
 * @return Value or an invalid width error.
 */
SampleResult<std::uint64_t> Generator::GetRandBits(unsigned bits) noexcept {
    using Return = SampleResult<std::uint64_t>;
    if (bits > 64) {
        return Return::Failure(std::errc::invalid_argument);
    }
    if (!bits) {
        return Return::Success(0);
    }
    if (bits <= 32) {
        return Return::Success((*this)() >> (32 - bits));
    }
    const auto low  = std::uint64_t{(*this)()};
    const auto high = std::uint64_t{(*this)() >> (64 - bits)};
    return Return::Success(low | (high << 32));
}

/**
 * @brief Write word draws directly into an arbitrarily wide integer buffer.
 * @param bits Number of bits requested.
 * @param output Exact little-endian byte storage.
 * @return Empty code or invalid_argument.
 */
std::error_code Generator::GetRandBits(std::size_t bits, std::span<std::byte> output) noexcept {
    if (output.size() != bits / 8 + (bits % 8 != 0)) {
        return std::make_error_code(std::errc::invalid_argument);
    }
    while (bits != 0) {
        const auto width = std::min<std::size_t>(32, bits);
        const auto count = (width + 7) / 8;
        auto       value = (*this)() >> (32 - width);
        for (auto& byte : output.first(count)) {
            byte = static_cast<std::byte>(value & 0xffU);
            value >>= 8;
        }
        output = output.subspan(count);
        bits -= width;
    }
    return {};
}

/**
 * @brief Write random words in portable little-endian byte order.
 * @param output Writable output bytes.
 */
void Generator::RandBytes(std::span<std::byte> output) noexcept {
    while (!output.empty()) {
        const auto count = std::min<std::size_t>(4, output.size());
        auto       value = (*this)() >> (32 - count * 8);
        for (auto& byte : output.first(count)) {
            byte = static_cast<std::byte>(value & 0xffU);
            value >>= 8;
        }
        output = output.subspan(count);
    }
}

/**
 * @brief Reject words outside a requested nonempty range.
 * @param bound Exclusive limit.
 * @return Unbiased random index.
 */
std::uint64_t Generator::Below(std::uint64_t bound) noexcept {
    const auto bits = static_cast<unsigned>(std::bit_width(bound));
    for (;;) {
        const auto value = GetRandBits(bits).GetValue();
        if (value < bound) {
            return value;
        }
    }
}

/**
 * @brief Select from zero to the exclusive endpoint.
 * @param stop Exclusive endpoint.
 * @return Integer or an empty range error.
 */
SampleResult<std::int64_t> Generator::RandRange(std::int64_t stop) noexcept {
    return RandRange(0, stop);
}

/**
 * @brief Select from a signed range without overflow.
 * @param start Starting value.
 * @param stop Exclusive endpoint.
 * @param step Range increment.
 * @return Random matching value or invalid_argument.
 */
SampleResult<std::int64_t>
Generator::RandRange(std::int64_t start, std::int64_t stop, std::int64_t step) noexcept {
    using Return     = SampleResult<std::int64_t>;
    const auto range = Detail::DescribeRange(start, stop, step);
    return range.count_ ? Return::Success(Detail::WithOffset(
                              start, Below(range.count_) * range.stride_, step > 0))
                        : Return::Failure(std::errc::invalid_argument);
}

/**
 * @brief Select an integer including both endpoints.
 * @param low Lower bound.
 * @param high Upper bound.
 * @return Random integer or invalid_argument.
 */
SampleResult<std::int64_t> Generator::RandInt(std::int64_t low, std::int64_t high) noexcept {
    using Return = SampleResult<std::int64_t>;
    if (high < low) {
        return Return::Failure(std::errc::invalid_argument);
    }
    const auto delta    = static_cast<std::uint64_t>(high) - static_cast<std::uint64_t>(low);
    const auto count    = delta + 1;
    const auto distance = count ? Below(count) : GetRandBits(64).GetValue();
    return Return::Success(Detail::WithOffset(low, distance, true));
}

/**
 * @brief Access a per-thread generator without a shared sequence lock.
 * @return Default generator for this thread.
 */
Generator& DefaultGenerator() noexcept {
    thread_local auto generator = MakeDefault();
    return generator;
}

}  // namespace XOS::Common::Random
