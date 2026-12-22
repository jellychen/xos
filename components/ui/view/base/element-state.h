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
    NORMAL,
    HOVER,
    FOCUS,
    DISABLED,
    PRESSED,
    SELECTED,
    CHECKED,
    READ_ONLY,
    LOADING,
    ERROR_STATE
};

// A snapshot of concurrent paint states. Existing GetState() callers still
// receive one primary interaction state.
class ElementStates {
public:
    constexpr ElementStates() = default;
    constexpr explicit ElementStates(ElementState state) { Set(state, true); }
    [[nodiscard]] constexpr bool Has(ElementState state) const noexcept {
        return (bits_ & Bit(state)) != 0;
    }
    constexpr void Set(ElementState state, bool enabled) noexcept {
        const auto bit = Bit(state);
        bits_ = static_cast<unsigned short>(enabled ? bits_ | bit : bits_ & ~bit);
    }
    constexpr bool operator==(const ElementStates&) const = default;
private:
    static constexpr unsigned Bit(ElementState state) noexcept {
        return state >= ElementState::NORMAL && state <= ElementState::ERROR_STATE
                   ? 1u << static_cast<unsigned>(state) : 0u;
    }
    unsigned short bits_ = 0;
};

}

#endif
