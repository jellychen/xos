/**
 * @file parser.h
 * @brief Parses fragmented and coalesced length-prefixed frames.
 */

#ifndef XOS_COMET_PROTOCOL_PARSER_H
#define XOS_COMET_PROTOCOL_PARSER_H

#include "wire.h"
#include "../error.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace XOS::Comet::Detail {

/**
 * @brief Uses views for complete input and retains only fragmented frames.
 */
class Parser final {
public:

    /**
     * @brief Consume an arbitrary chunk from a reliable stream.
     * @param input Borrowed transport bytes.
     * @param limit Maximum permitted body length.
     * @param consume Called with each frame, returning false to stop consuming the input chunk.
     * @return Error if an advertised frame size exceeds the limit.
     */
    template <class Consumer>
    std::error_code Feed(std::string_view input, std::size_t limit, Consumer&& consume) {
        while (!input.empty()) {
            if (header_used_ < kHeaderSize) {
                const auto length = std::min(kHeaderSize - header_used_, input.size());
                std::memcpy(header_.data() + header_used_, input.data(), length);
                header_used_ += length;
                input.remove_prefix(length);
                if (header_used_ < kHeaderSize) {
                    break;
                }
                expected_ = GetNumber(header_.data());
                if (expected_ > limit) {
                    return std::make_error_code(std::errc::message_size);
                }
            }
            const auto command = static_cast<Command>(header_[kNumberSize]);
            if (partial_.empty() && input.size() >= expected_) {
                const auto body = input.substr(0, expected_);
                input.remove_prefix(expected_);
                header_used_ = 0;
                if (!consume(command, body)) {
                    break;
                }
                continue;
            }

            const auto length = std::min(expected_ - partial_.size(), input.size());
            partial_.append(input.substr(0, length));
            input.remove_prefix(length);
            if (partial_.size() == expected_) {
                header_used_ = 0;
                const bool continueReading = consume(command, partial_);
                // Avoid pinning large input allocations on idle sessions.
                if (partial_.capacity() > 16384) {
                    std::string{}.swap(partial_);
                } else {
                    partial_.clear();
                }
                if (!continueReading) {
                    break;
                }
            }
        }
        return {};
    }

private:

    /**
     * @brief Header bytes and the occupied prefix of the header.
     */
    std::array<char, kHeaderSize> header_{};
    std::size_t                   header_used_ = 0;
    /**
     * @brief Body size of the current frame and accumulated fragmented body.
     */
    std::size_t expected_ = 0;
    std::string partial_;
};

}  // namespace XOS::Comet::Detail

#endif
