/**
 * @file text-word-navigation.h
 * @brief Resolves logical word motion over committed UTF-16 editor text.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_BASIC_TEXT_WORD_NAVIGATION_H
#define NXR_UI_VIEW_CONTROLLER_BASIC_TEXT_WORD_NAVIGATION_H

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

class SkUnicode;

namespace XOS::UI::Detail {

/**
 * @brief Reuses ICU word boundaries within the active run of non-space text.
 */
class TextWordNavigation final {
public:

    /**
     * @brief Distinguish the word edges used by native editing commands.
     */
    enum class Motion {
        /**
         * @brief Seek to the beginning of the preceding non-space segment.
         */
        PREVIOUS_START,

        /**
         * @brief Seek to the beginning of the following non-space segment.
         */
        NEXT_START,

        /**
         * @brief Seek to the end of the following non-space segment.
         */
        NEXT_END,
    };

    /**
     * @brief Find a Unicode word edge without shaping the editor or indexing unrelated text.
     * @param text Committed UTF-16 text containing at most INT_MAX code units.
     * @param revision Editor revision that changes whenever committed text changes.
     * @param offset Selection endpoint in UTF-16 code units.
     * @param motion Direction and word edge requested by the platform.
     * @return Logical UTF-16 position in the same document.
     */
    [[nodiscard]] std::size_t
    Move(std::u16string_view text, std::uint64_t revision, std::size_t offset, Motion motion);

private:

    /**
     * @brief Cache the Unicode boundaries around a non-space code unit.
     * @param text Committed UTF-16 text.
     * @param revision Current committed editor revision.
     * @param position Non-space code unit inside the run.
     * @param unicode ICU-backed Unicode implementation, or null for space-delimited motion.
     */
    void IndexRun(
        std::u16string_view text,
        std::uint64_t       revision,
        std::size_t         position,
        SkUnicode*          unicode);

    /**
     * @brief Beginning of the cached run in committed UTF-16 units.
     */
    std::size_t first_ = 0;

    /**
     * @brief End of the cached run, excluding trailing whitespace.
     */
    std::size_t last_ = 0;

    /**
     * @brief Document revision of the cached run.
     */
    std::uint64_t revision_ = 0;

    /**
     * @brief Ordered UTF-16 word boundaries relative to the cached run's beginning.
     */
    std::vector<std::uint32_t> boundaries_;
};

}

#endif
