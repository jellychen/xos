/**
 * @file pp-scan.cc
 * @brief Comment and whitespace scanning used for language-version detection.
 */

#include "pp-strings.h"

#include "pp-scan.h"

#include <algorithm>
#include <cstring>

#include "pp-common.h"

namespace XOS::TSCC::PP {

/**
 * @brief Resets the cursor at a source boundary and crosses any intervening empty fragments.
 */
void TInputScanner::AdvanceSource() noexcept {
    current_char_ = 0;
    while (++current_source_ < num_sources_) {
        auto& loc   = loc_[current_source_];
        loc.string_ = loc_[current_source_ - 1].string_ + 1;
        loc.line_   = 1;
        loc.column_ = 0;
        if (lengths_[current_source_] != 0) {
            break;
        }
    }
}

/**
 * @brief Advances across comment data within the current source string.
 * @param checkContinuation Whether the scan must stop at a potential line continuation.
 */
void TInputScanner::SkipLineCommentBytes(bool checkContinuation) noexcept {
    if (current_source_ >= num_sources_ || lengths_[current_source_] - current_char_ < 2) {
        return;
    }
    const auto* first = sources_[current_source_] + current_char_;
    const auto* end   = sources_[current_source_] + lengths_[current_source_] - 1;
    const auto* next  = first;
    if (comment_source_ != current_source_) {
        comment_source_    = current_source_;
        const auto  length = lengths_[current_source_];
        const auto* source = sources_[current_source_];

        /*
         * A single check amortizes the delimiter searches on long, ordinary sources.
         */
        comments_lf_only_ = length >= 4096 && std::memchr(source, '\r', length) == nullptr &&
                            std::memchr(source, '\\', length) == nullptr;
    }
    if (comments_lf_only_) {
        const auto* newline =
            static_cast<const unsigned char*>(std::memchr(first, '\n', end - first));
        next = newline != nullptr ? newline : end;
    } else {
        while (next < end) {
            const auto  size  = std::min<std::size_t>(end - next, 256);
            const auto* limit = next + size;
            if (const auto* newline = std::memchr(next, '\n', size); newline != nullptr) {
                limit = static_cast<const unsigned char*>(newline);
            }
            if (const auto* carriage = std::memchr(next, '\r', limit - next); carriage != nullptr) {
                limit = static_cast<const unsigned char*>(carriage);
            }
            if (checkContinuation) {
                if (const auto* slash = std::memchr(next, '\\', limit - next); slash != nullptr) {
                    limit = static_cast<const unsigned char*>(slash);
                }
            }
            const bool stopped = limit != next + size;
            next               = limit;
            if (stopped) {
                break;
            }
        }
    }
    const auto bytes = static_cast<int>(next - first);
    current_char_ += bytes;
    loc_[current_source_].column_ += bytes;
    logical_source_loc_.column_ += bytes;
}

/**
 * @brief Skips source whitespace and records whitespace other than spaces or tabs.
 *
 * @param foundNonSpaceTab Flag set when skipped whitespace contains a character other than space or
 * tab.
 */
void TInputScanner::ConsumeWhiteSpace(bool& foundNonSpaceTab) {
    int c = Peek();
    while (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
        if (c == '\r' || c == '\n') {
            foundNonSpaceTab = true;
        }
        Get();
        c = Peek();
    }
}

/**
 * @brief Consumes one line or block comment when a comment starts at the current position.
 *
 * @return True if a line or block comment was consumed; false if the cursor did not start a
 * comment.
 */
bool TInputScanner::ConsumeComment() {
    if (Peek() != '/') {
        return false;
    }

    Get();
    int c = Peek();
    if (c == '/') {
        Get();
        c = Get();
        do {
            while (c != EndOfInput && c != '\\' && c != '\r' && c != '\n') {
                c = Get();
            }

            if (c == EndOfInput || c == '\r' || c == '\n') {
                while (c == '\r' || c == '\n') {
                    c = Get();
                }

                break;
            } else {
                c = Get();

                if (c == '\r' && Peek() == '\n') {
                    Get();
                }
                c = Get();
            }
        } while (true);

        if (c != EndOfInput) {
            Unget();
        }

        return true;
    } else if (c == '*') {
        Get();
        c = Get();
        do {
            while (c != EndOfInput && c != '*') {
                c = Get();
            }
            if (c == '*') {
                c = Get();
                if (c == '/') {
                    break;
                }

            } else {
                break;
            }
        } while (true);

        return true;
    } else {
        Unget();

        return false;
    }
}

/**
 * @brief Skips alternating whitespace and comments before a version probe.
 *
 * @param foundNonSpaceTab Flag set when skipped whitespace contains a character other than space or
 * tab.
 */
void TInputScanner::ConsumeWhitespaceComment(bool& foundNonSpaceTab) {
    do {
        ConsumeWhiteSpace(foundNonSpaceTab);

        int c = Peek();
        if (c != '/' || c == EndOfInput) {
            return;
        }

        foundNonSpaceTab = true;
        if (!ConsumeComment()) {
            return;
        }

    } while (true);
}

/**
 * @brief Probes source text for a version directive without expanding macros.
 *
 * @param version Output numeric language version parsed from source.
 * @param profile Output language profile parsed from the version directive.
 * @param notFirstToken Output flag set when significant source precedes the version directive.
 * @return True if the version directive is not at the initial permitted position; version is zero
 * when no directive is found.
 */
bool TInputScanner::ScanVersion(int& version, EProfile& profile, bool& notFirstToken) {
    bool versionNotFirst = false;
    notFirstToken        = false;
    version              = 0;
    profile              = E_NO_PROFILE;

    bool foundNonSpaceTab = false;
    bool lookingInMiddle  = false;
    int  c;
    do {
        if (lookingInMiddle) {
            notFirstToken = true;

            if (Peek() != '\n' && Peek() != '\r') {
                do {
                    c = Get();
                } while (c != EndOfInput && c != '\n' && c != '\r');
            }
            while (Peek() == '\n' || Peek() == '\r') {
                Get();
            }
            if (Peek() == EndOfInput) {
                return true;
            }
        }
        lookingInMiddle = true;

        ConsumeWhitespaceComment(foundNonSpaceTab);
        if (foundNonSpaceTab) {
            versionNotFirst = true;
        }

        if (Get() != '#') {
            versionNotFirst = true;
            continue;
        }

        do {
            c = Get();
        } while (c == ' ' || c == '\t');

        if (c != 'v' || Get() != 'e' || Get() != 'r' || Get() != 's' || Get() != 'i' ||
            Get() != 'o' || Get() != 'n') {
            versionNotFirst = true;
            continue;
        }

        do {
            c = Get();
        } while (c == ' ' || c == '\t');

        while (c >= '0' && c <= '9') {
            version = 10 * version + (c - '0');
            c       = Get();
        }
        if (version == 0) {
            versionNotFirst = true;
            continue;
        }

        while (c == ' ' || c == '\t') {
            c = Get();
        }

        const int maxProfileLength = 13;
        char      profileString[maxProfileLength];
        int       profileLength;
        for (profileLength = 0; profileLength < maxProfileLength; ++profileLength) {
            if (c == EndOfInput || c == ' ' || c == '\t' || c == '\n' || c == '\r') {
                break;
            }
            profileString[profileLength] = (char)c;
            c                            = Get();
        }
        if (c != EndOfInput && c != ' ' && c != '\t' && c != '\n' && c != '\r') {
            versionNotFirst = true;
            continue;
        }

        if (profileLength == 2 && strncmp(profileString, Text::kEs, profileLength) == 0) {
            profile = E_ES_PROFILE;
        } else if (profileLength == 4 && strncmp(profileString, Text::kCore, profileLength) == 0) {
            profile = E_CORE_PROFILE;
        } else if (
            profileLength == 13 &&
            strncmp(profileString, Text::kCompatibility, profileLength) == 0) {
            profile = E_COMPATIBILITY_PROFILE;
        }

        return versionNotFirst;
    } while (true);
}

}  // namespace XOS::TSCC::PP
