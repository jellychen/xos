/**
 * @file element-state.h
 * @brief Defines the interaction state shared by all elements.
 */

#ifndef NXR_UI_VIEW_BASE_ELEMENT_STATE_H
#define NXR_UI_VIEW_BASE_ELEMENT_STATE_H

namespace XOS::UI {

/**
 * @brief Paint variants. Keep existing numeric values stable for style tables.
 */
enum class ElementState {
    /**
     * @brief Normal element state for the element state.
     */
    NORMAL,

    /**
     * @brief Hover element state for the element state.
     */
    HOVER,

    /**
     * @brief Focus element state for the element state.
     */
    FOCUS,

    /**
     * @brief Disable this behavior or interaction.
     */
    DISABLED,

    /**
     * @brief Pressed element state for the element state.
     */
    PRESSED,

    /**
     * @brief Selected element state for the element state.
     */
    SELECTED,

    /**
     * @brief Checked element state for the element state.
     */
    CHECKED,

    /**
     * @brief Expose content without accepting edits.
     */
    READ_ONLY,

    /**
     * @brief Loading element state for the element state.
     */
    LOADING,

    /**
     * @brief Error state element state for the element state.
     */
    ERROR_STATE
};

/**
 * @brief A snapshot of concurrent paint states. Existing GetState() callers still
 * receive one primary interaction state.
 */
class ElementStates {
public:

    /**
     * @brief Use the default initial state of the element states.
     */
    constexpr ElementStates() = default;

    /**
     * @brief Initialize the element states with the supplied state.
     * @param state State to apply.
     */
    constexpr explicit ElementStates(ElementState state) {
        Set(state, true);
    }

    /**
     * @brief Test whether a state bit is set.
     * @param state State to apply.
     * @return True if the requested state bit is set.
     */
    [[nodiscard]] constexpr bool Has(ElementState state) const noexcept {
        return (bits_ & Bit(state)) != 0;
    }

    /**
     * @brief Apply the supplied state to this instance.
     * @param state State to apply.
     * @param enabled Whether the feature is active.
     */
    constexpr void Set(ElementState state, bool enabled) noexcept {
        const auto bit = Bit(state);
        bits_          = static_cast<unsigned short>(enabled ? bits_ | bit : bits_ & ~bit);
    }

    /**
     * @brief Compare the stored values for equality.
     * @return True when both values compare equal.
     */
    constexpr bool operator==(const ElementStates&) const = default;

private:

    /**
     * @brief Map an interaction state to its mask position.
     * @param state State to apply.
     * @return Single-bit mask for this interaction state.
     */
    static constexpr unsigned Bit(ElementState state) noexcept {
        return state >= ElementState::NORMAL && state <= ElementState::ERROR_STATE
                   ? 1u << static_cast<unsigned>(state)
                   : 0u;
    }

    /**
     * @brief Bits used by the element state.
     */
    unsigned short bits_ = 0;
};

}

#endif
