/**
 * @file keys.cc
 * @brief Maps native physical key positions into the portable key enum.
 */

#include "keys.h"

#include <array>
#include <cstddef>

namespace XOS::Hooker::Detail {

namespace {

/**
 * @brief Matches one physical position across the three desktop backends.
 */
struct KeyPosition {
    /**
     * @brief Portable identity of the position.
     */
    Key key_;
    /**
     * @brief Win32 set-1 make code, including any E0 prefix.
     */
    std::uint16_t scan_;
    /**
     * @brief Quartz ANSI virtual key code.
     */
    std::uint8_t quartz_;
    /**
     * @brief XKB key name with zero padding removed.
     */
    std::string_view xkb_;
};

/**
 * @brief Standard native position codes for keys shared by desktop keyboard layouts.
 */
constexpr KeyPosition kPositions[] = {
    {             Key::A,   0x1E, 0x00, "AC01"},
    {             Key::B,   0x30, 0x0B, "AB05"},
    {             Key::C,   0x2E, 0x08, "AB03"},
    {             Key::D,   0x20, 0x02, "AC03"},
    {             Key::E,   0x12, 0x0E, "AD03"},
    {             Key::F,   0x21, 0x03, "AC04"},
    {             Key::G,   0x22, 0x05, "AC05"},
    {             Key::H,   0x23, 0x04, "AC06"},
    {             Key::I,   0x17, 0x22, "AD08"},
    {             Key::J,   0x24, 0x26, "AC07"},
    {             Key::K,   0x25, 0x28, "AC08"},
    {             Key::L,   0x26, 0x25, "AC09"},
    {             Key::M,   0x32, 0x2E, "AB07"},
    {             Key::N,   0x31, 0x2D, "AB06"},
    {             Key::O,   0x18, 0x1F, "AD09"},
    {             Key::P,   0x19, 0x23, "AD10"},
    {             Key::Q,   0x10, 0x0C, "AD01"},
    {             Key::R,   0x13, 0x0F, "AD04"},
    {             Key::S,   0x1F, 0x01, "AC02"},
    {             Key::T,   0x14, 0x11, "AD05"},
    {             Key::U,   0x16, 0x20, "AD07"},
    {             Key::V,   0x2F, 0x09, "AB04"},
    {             Key::W,   0x11, 0x0D, "AD02"},
    {             Key::X,   0x2D, 0x07, "AB02"},
    {             Key::Y,   0x15, 0x10, "AD06"},
    {             Key::Z,   0x2C, 0x06, "AB01"},
    {       Key::DIGIT_0,   0x0B, 0x1D, "AE10"},
    {       Key::DIGIT_1,   0x02, 0x12, "AE01"},
    {       Key::DIGIT_2,   0x03, 0x13, "AE02"},
    {       Key::DIGIT_3,   0x04, 0x14, "AE03"},
    {       Key::DIGIT_4,   0x05, 0x15, "AE04"},
    {       Key::DIGIT_5,   0x06, 0x17, "AE05"},
    {       Key::DIGIT_6,   0x07, 0x16, "AE06"},
    {       Key::DIGIT_7,   0x08, 0x1A, "AE07"},
    {       Key::DIGIT_8,   0x09, 0x1C, "AE08"},
    {       Key::DIGIT_9,   0x0A, 0x19, "AE09"},
    {        Key::ESCAPE,   0x01, 0x35,  "ESC"},
    {           Key::TAB,   0x0F, 0x30,  "TAB"},
    {         Key::ENTER,   0x1C, 0x24, "RTRN"},
    {  Key::KEYPAD_ENTER, 0xE01C, 0x4C, "KPEN"},
    {         Key::SPACE,   0x39, 0x31, "SPCE"},
    {     Key::BACKSPACE,   0x0E, 0x33, "BKSP"},
    {Key::FORWARD_DELETE, 0xE053, 0x75, "DELE"},
    {          Key::HOME, 0xE047, 0x73, "HOME"},
    {           Key::END, 0xE04F, 0x77,  "END"},
    {       Key::PAGE_UP, 0xE049, 0x74, "PGUP"},
    {     Key::PAGE_DOWN, 0xE051, 0x79, "PGDN"},
    {      Key::ARROW_UP, 0xE048, 0x7E,   "UP"},
    {    Key::ARROW_DOWN, 0xE050, 0x7D, "DOWN"},
    {    Key::ARROW_LEFT, 0xE04B, 0x7B, "LEFT"},
    {   Key::ARROW_RIGHT, 0xE04D, 0x7C, "RGHT"},
    {    Key::LEFT_SHIFT,   0x2A, 0x38, "LFSH"},
    {   Key::RIGHT_SHIFT,   0x36, 0x3C, "RTSH"},
    {  Key::LEFT_CONTROL,   0x1D, 0x3B, "LCTL"},
    { Key::RIGHT_CONTROL, 0xE01D, 0x3E, "RCTL"},
    {      Key::LEFT_ALT,   0x38, 0x3A, "LALT"},
    {     Key::RIGHT_ALT, 0xE038, 0x3D, "RALT"},
    {     Key::LEFT_META, 0xE05B, 0x37, "LWIN"},
    {    Key::RIGHT_META, 0xE05C, 0x36, "RWIN"},
    {     Key::CAPS_LOCK,   0x3A, 0x39, "CAPS"},
    {            Key::F1,   0x3B, 0x7A, "FK01"},
    {            Key::F2,   0x3C, 0x78, "FK02"},
    {            Key::F3,   0x3D, 0x63, "FK03"},
    {            Key::F4,   0x3E, 0x76, "FK04"},
    {            Key::F5,   0x3F, 0x60, "FK05"},
    {            Key::F6,   0x40, 0x61, "FK06"},
    {            Key::F7,   0x41, 0x62, "FK07"},
    {            Key::F8,   0x42, 0x64, "FK08"},
    {            Key::F9,   0x43, 0x65, "FK09"},
    {           Key::F10,   0x44, 0x6D, "FK10"},
    {           Key::F11,   0x57, 0x67, "FK11"},
    {           Key::F12,   0x58, 0x6F, "FK12"},
};

/**
 * @brief Windows keys indexed by the low byte plus a separate page for E0.
 */
constexpr auto kWindowsKeys = [] {
    std::array<Key, 512> keys{};
    // Keep E0 keys distinct from the numeric keypad and left-hand modifiers.
    for (const auto& position : kPositions) {
        const auto index = (position.scan_ & 0xffU) + (position.scan_ >= 0xe000U ? 256U : 0U);
        keys[index]      = position.key_;
    }
    return keys;
}();

/**
 * @brief Quartz keys indexed by the ANSI virtual key code.
 */
constexpr auto kQuartzKeys = [] {
    std::array<Key, 128> keys{};
    for (const auto& position : kPositions) {
        keys[position.quartz_] = position.key_;
    }
    return keys;
}();

}  // namespace

/**
 * @brief Identify a Win32 physical position without consulting the active layout.
 * @param scan Low byte of the scan-1 make code.
 * @param extended Whether an E0 prefix was reported with the code.
 * @return The portable position or UNKNOWN for other native inputs.
 */
Key TranslateScanCode(std::uint32_t scan, bool extended) noexcept {
    if (scan > 0xffU) {
        return Key::UNKNOWN;
    }
    return kWindowsKeys[scan + (extended ? 256U : 0U)];
}

/**
 * @brief Identify a Quartz key using its fixed keyboard position code.
 * @param code Quartz virtual key code.
 * @return The portable position or UNKNOWN for other native inputs.
 */
Key TranslateQuartzKey(std::uint32_t code) noexcept {
    return code < kQuartzKeys.size() ? kQuartzKeys[code] : Key::UNKNOWN;
}

/**
 * @brief Identify a physical position from an XKB key name.
 * @param name XKB key name with protocol padding removed.
 * @return The portable position or UNKNOWN for other native inputs.
 */
Key TranslateXkbName(std::string_view name) noexcept {
    // This lookup runs only while installing the XKB map, never on event dispatch.
    for (const auto& position : kPositions) {
        if (position.xkb_ == name) {
            return position.key_;
        }
    }
    return Key::UNKNOWN;
}

}  // namespace XOS::Hooker::Detail
