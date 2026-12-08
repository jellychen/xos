/**
 * @file state.h
 * @brief Captures reproducible MT19937 state and a buffered Gaussian value.
 */

#ifndef COMMON_RANDOM_STATE_H
#define COMMON_RANDOM_STATE_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace XOS::Common::Random {

/**
 * @brief Copyable snapshot for restoring reproducible pseudorandom sequences.
 */
struct State {
    /**
     * @brief MT19937 state word count.
     */
    static constexpr std::size_t word_count_ = 624;

    /**
     * @brief State words and next word index.
     */
    std::array<std::uint32_t, word_count_> words_{};

    /**
     * @brief Index of the next MT19937 word, with the word count indicating a required twist.
     */
    std::size_t index_ = word_count_;

    /**
     * @brief Second result of a paired Gaussian transform, if retained.
     */
    std::optional<double> gaussian_;
};

}  // namespace XOS::Common::Random

#endif  // COMMON_RANDOM_STATE_H
