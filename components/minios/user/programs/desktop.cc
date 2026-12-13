/**
 * @file desktop.cc
 * @brief User-space compositor and input loop for the MiniOS graphical session.
 */

#include "user/desktop/chrome.h"
#include "user/desktop/files.h"
#include "user/desktop/notes.h"
#include "user/desktop/terminal.h"
#include "user/include/errno.h"
#include "user/display.h"

namespace {

using namespace XOS::MiniOS;
using namespace XOS::MiniOS::User;
using Detail::Contains;
using Detail::InputEvent;
using Detail::Union;

static_assert(kTerminalTabs <= Abi::kDisplayWakeDescriptors);

/*
 * The mode matches ramfb; damage strips keep render storage under 52 KiB.
 */
constexpr int  kWidth        = 800;
constexpr int  kHeight       = 600;
constexpr int  kRowsPerStrip = 16;
constexpr int  kTitleHeight  = 45;
constexpr int  kPanelHeight  = 36;
constexpr int  kDockWidth    = 88;
constexpr Rect kScreen{0, 0, kWidth, kHeight};
constexpr Rect kWorkspace{kDockWidth, kPanelHeight, kWidth - kDockWidth, kHeight - kPanelHeight};
constexpr Rect kApplications{10, 516, 68, 66};
constexpr Rect kExitButton{627, 4, 161, 28};
constexpr Rect kOverview{233, 148, 398, 300};
constexpr unsigned    kWindows            = 3;
constexpr unsigned    kTerminal           = 2;
constexpr const char* kAppNames[kWindows] = {"Files", "Notes", "Terminal"};
constexpr const char* kAppKeys[kWindows]  = {"F1", "F2", "F3"};

/**
 * @brief Lifetime and visibility of an application in the compositor.
 */
enum class WindowState {
    /**
     * @brief Closed and available for launch.
     */
    CLOSED,

    /**
     * @brief Open and visible in the window stack.
     */
    VISIBLE,

    /**
     * @brief Open with its rendering hidden.
     */
    MINIMIZED,
};

/**
 * @brief Placement and state of a desktop application window.
 */
struct Window {
    /**
     * @brief Floating bounds retained while maximized.
     */
    Rect frame_;

    /**
     * @brief Whether the window is open and visible.
     */
    WindowState state_;

    /**
     * @brief Whether to occupy the work area.
     */
    bool maximized_;
};

/*
 * Window order and screen damage live entirely in the desktop process.
 */
constinit Window g_windows[kWindows] = {
    { {147, 77, 626, 481}, WindowState::VISIBLE, false},
    {{219, 107, 537, 436},  WindowState::CLOSED, false},
    {{236, 121, 549, 424},  WindowState::CLOSED, false},
};
constinit unsigned g_order[kWindows] = {2, 1, 0};
constinit unsigned g_app_selection   = 0;
constinit int      g_drag            = -1;
constinit int      g_drag_x          = 0;
constinit int      g_drag_y          = 0;
constinit int      g_x               = 390;
constinit int      g_y               = 293;
constinit int      g_next_x          = 390;
constinit int      g_next_y          = 293;
constinit unsigned g_shift           = 0;
constinit unsigned g_control         = 0;
constinit unsigned g_super           = 0;
constinit bool     g_super_used      = false;
constinit bool     g_left            = false;
constinit bool     g_next_left       = false;
constinit bool     g_overview        = false;
constinit bool     g_exit_pending    = false;
constinit bool     g_done            = false;
constinit Rect     g_damage          = kScreen;
constinit uint32_t g_pixels[kWidth * kRowsPerStrip]{};

/**
 * @brief Clamps a screen coordinate to a visible range.
 * @param value Requested coordinate.
 * @param minimum Inclusive lower edge.
 * @param maximum Inclusive upper edge.
 * @return Clamp result.
 */
int Clamp(int value, int minimum, int maximum) noexcept {
    return value < minimum ? minimum : (value > maximum ? maximum : value);
}

/**
 * @brief Marks an area to be included in the next batch of screen updates.
 * @param area Newly modified rectangle.
 */
void Damage(Rect area) noexcept {
    g_damage = Union(g_damage, area);
}

/**
 * @brief Returns the highest visible application in the current stacking order.
 * @return Index of the front window, or kWindows when none is visible.
 */
unsigned Front() noexcept {
    for (unsigned layer = kWindows; layer > 0; --layer) {
        const unsigned index = g_order[layer - 1];
        if (g_windows[index].state_ == WindowState::VISIBLE) {
            return index;
        }
    }
    return kWindows;
}

/**
 * @brief Computes current window bounds without discarding its restored position.
 * @param window Application window.
 * @return On-screen window rectangle.
 */
Rect Frame(const Window& window) noexcept {
    return window.maximized_ ? kWorkspace : window.frame_;
}

/**
 * @brief Moves one window to one end of the stack, preserving other windows' order.
 * @param index Application window index.
 * @param position Zero for the back, or kWindows minus one for the front.
 */
void MoveInStack(unsigned index, unsigned position) noexcept {
    unsigned current = 0;
    while (g_order[current] != index) {
        ++current;
    }
    while (current != position) {
        const unsigned next = current < position ? current + 1 : current - 1;
        g_order[current]    = g_order[next];
        current             = next;
    }
    g_order[position] = index;
}

/**
 * @brief Computes the drawable area below a window title bar.
 * @param window Application window.
 * @return Inner content rectangle.
 */
Rect Content(const Window& window) noexcept {
    const Rect box = Frame(window);
    return {box.x_ + 1, box.y_ + kTitleHeight, box.width_ - 2, box.height_ - kTitleHeight - 1};
}

/**
 * @brief Locates a window command in the title bar.
 * @param box Window frame.
 * @param index Button counted from the right, starting with Close.
 * @return Clickable screen rectangle.
 */
Rect WindowButton(Rect box, unsigned index) noexcept {
    return {box.x_ + box.width_ - 42 - static_cast<int>(index) * 37, box.y_ + 7, 32, 30};
}

/**
 * @brief Returns the slot for a pinned application.
 * @param index Application index.
 * @return Dock slot in screen coordinates.
 */
Rect DockButton(unsigned index) noexcept {
    return {10, 55 + static_cast<int>(index) * 74, 68, 66};
}

/**
 * @brief Returns one clickable row in the applications menu.
 * @param index Application index.
 * @return Row in screen coordinates.
 */
Rect OverviewRow(unsigned index) noexcept {
    return {
        kOverview.x_ + 16,
        kOverview.y_ + 67 + static_cast<int>(index) * 67,
        kOverview.width_ - 32,
        54};
}

/**
 * @brief Draws title bar controls with consistent raster strokes.
 * @param target Damaged portion of the framebuffer.
 * @param box Window frame.
 * @param maximized Whether to show the restore glyph instead of maximize.
 */
void PaintWindowControls(const Surface& target, Rect box, bool maximized) noexcept {
    for (unsigned index = 0; index < 3; ++index) {
        const Rect button = WindowButton(box, index);
        if (Contains(button, g_x, g_y)) {
            PaintRounded(target, button, index == 0 ? 0x973b3e : kDockActive);
        }
        const int x = button.x_ + 10;
        const int y = button.y_ + 9;
        if (index == 0) {
            for (int pixel = 0; pixel < 10; ++pixel) {
                target.Fill({x + pixel, y + pixel, 2, 2}, kChromeText);
                target.Fill({x + 9 - pixel, y + pixel, 2, 2}, kChromeText);
            }
        } else if (index == 1) {
            if (maximized) {
                target.Fill({x + 3, y, 9, 1}, kChromeText);
                target.Fill({x + 11, y, 1, 9}, kChromeText);
            }
            const int top  = y + (maximized ? 3 : 0);
            const int size = maximized ? 9 : 11;
            target.Fill({x, top, size, 1}, kChromeText);
            target.Fill({x, top + size - 1, size, 1}, kChromeText);
            target.Fill({x, top, 1, size}, kChromeText);
            target.Fill({x + size - 1, top, 1, size}, kChromeText);
        } else {
            target.Fill({x, y + 9, 12, 2}, kChromeText);
        }
    }
}

/**
 * @brief Paints one visible window and its client view.
 * @param target Current damaged framebuffer strip.
 * @param index Window identifier.
 */
void PaintWindow(const Surface& target, unsigned index) noexcept {
    const Window& window = g_windows[index];
    if (window.state_ != WindowState::VISIBLE) {
        return;
    }

    const Rect box     = Frame(window);
    const Rect content = Content(window);
    const bool focused = index == Front();
    target.Fill(box, kBorder);
    target.Fill(
        {box.x_ + 1, box.y_ + 1, box.width_ - 2, kTitleHeight - 1}, focused ? kChrome : kSecondary);
    target.Fill(content, kPaper);
    target.DrawText(
        kAppNames[index], box.x_ + 16, box.y_ + 14, WindowButton(box, 2).x_ - 8, kChromeText, 16);
    PaintWindowControls(target, box, window.maximized_);
    if (index == 0) {
        PaintFiles(target, content);
    } else if (index == 1) {
        PaintNotes(target, content, focused);
    } else {
        PaintTerminalTabs(target, box);
        PaintTerminal(target, content, focused);
    }
}

/**
 * @brief Draws the status bar and Ubuntu-inspired dock using original MiniOS assets.
 * @param target Damaged framebuffer strip.
 */
void PaintPanel(const Surface& target) noexcept {
    target.Fill({0, 0, kWidth, kPanelHeight}, kTopBar);
    target.Fill({16, 11, 13, 13}, kDesktopFocus);
    target.Fill({19, 14, 7, 7}, kTopBar);
    target.DrawText("MiniOS", 40, 10, 168, kChromeText, 16);
    const unsigned active = Front();
    if (g_overview || active < kWindows) {
        PaintCentered(
            target,
            {190, 0, 420, kPanelHeight},
            g_overview ? "Applications" : kAppNames[active],
            kChromeText);
    }
    if (g_exit_pending || Contains(kExitButton, g_x, g_y)) {
        PaintRounded(target, kExitButton, g_exit_pending ? 0x7b3544 : kDockHover);
    }
    PaintCentered(target, kExitButton, g_exit_pending ? "Discard & exit" : "Console", kChromeMuted);

    target.Fill({0, kPanelHeight, kDockWidth, kHeight - kPanelHeight}, kDock);
    for (unsigned index = 0; index < kWindows; ++index) {
        const Rect slot    = DockButton(index);
        const bool focused = !g_overview && active == index;
        if (focused || Contains(slot, g_x, g_y)) {
            PaintRounded(target, slot, focused ? kDockActive : kDockHover);
        }
        PaintAppIcon(target, index, slot.x_ + (slot.width_ - 28) / 2, slot.y_ + 9);
        PaintCentered(
            target,
            {slot.x_ - 5, slot.y_ + 40, slot.width_ + 10, 19},
            kAppNames[index],
            focused ? kChromeText : kChromeMuted,
            9);
        if (g_windows[index].state_ != WindowState::CLOSED) {
            const int height = focused ? 16 : 6;
            target.Fill(
                {3, slot.y_ + (slot.height_ - height) / 2, 3, height},
                focused ? kDesktopFocus : kChromeMuted);
        }
    }

    if (g_overview || Contains(kApplications, g_x, g_y)) {
        PaintRounded(target, kApplications, g_overview ? kDockActive : kDockHover);
    }
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column) {
            target.Fill(
                {kApplications.x_ + 24 + column * 8, kApplications.y_ + 14 + row * 8, 4, 4},
                g_overview ? kDesktopFocus : kChromeMuted);
        }
    }
    PaintCentered(
        target,
        {kApplications.x_, kApplications.y_ + 40, kApplications.width_, 19},
        "Apps",
        kChromeMuted,
        9);
}

/**
 * @brief Shows the same three applications in a keyboard-selectable launcher.
 * @param target Damaged framebuffer strip.
 */
void PaintOverview(const Surface& target) noexcept {
    PaintRounded(target, kOverview, kOverviewPanel);
    target.DrawText(
        "Applications",
        kOverview.x_ + 24,
        kOverview.y_ + 22,
        kOverview.x_ + kOverview.width_ - 65,
        kChromeText,
        18);
    target.DrawText(
        "Esc",
        kOverview.x_ + kOverview.width_ - 53,
        kOverview.y_ + 24,
        kOverview.x_ + kOverview.width_ - 13,
        kChromeMuted,
        10);
    for (unsigned index = 0; index < kWindows; ++index) {
        const Rect row = OverviewRow(index);
        if (index == g_app_selection || Contains(row, g_x, g_y)) {
            PaintRounded(target, row, index == g_app_selection ? kDockActive : kDockHover);
        }
        PaintAppIcon(target, index, row.x_ + 12, row.y_ + 13);
        target.DrawText(
            kAppNames[index], row.x_ + 56, row.y_ + 20, row.x_ + row.width_ - 60, kChromeText, 14);
        target.DrawText(
            kAppKeys[index],
            row.x_ + row.width_ - 38,
            row.y_ + 21,
            row.x_ + row.width_ - 10,
            kChromeMuted,
            11);
    }
}

/**
 * @brief Returns the small extent affected by cursor movement.
 * @return Screen coordinates of the cursor outline.
 */
Rect PointerBounds() noexcept {
    return {g_x, g_y, 13, 18};
}

/**
 * @brief Renders the workspace, windows, dock and optional applications menu.
 * @param target The strip being repainted.
 * @param strip Its bounds on the screen.
 */
void PaintScene(const Surface& target, Rect strip) noexcept {
    PaintWorkspace(target, strip);
    for (const unsigned index : g_order) {
        PaintWindow(target, index);
    }
    PaintPanel(target);
    if (g_overview) {
        PaintOverview(target);
    }

    /*
     * Narrow dark outline and light fill keep the arrow visible over both color surfaces.
     */
    for (int row = 0; row < 16; ++row) {
        int width = row < 12 ? row / 2 + 2 : 3;
        int x     = g_x + (row < 12 ? 0 : 3);
        target.Fill({x, g_y + row, width, 1}, kInk);
        if (row > 1 && row < 12 && width > 2) {
            target.Fill({x + 1, g_y + row, width - 2, 1}, kPaper);
        }
    }
}

/**
 * @brief Composites only dirty pixels using one reusable strip buffer.
 * @return True when every affected strip was successfully presented.
 */
bool Repaint() noexcept {
    const int x      = Clamp(g_damage.x_, 0, kWidth);
    const int right  = Clamp(g_damage.x_ + g_damage.width_, 0, kWidth);
    const int bottom = Clamp(g_damage.y_ + g_damage.height_, 0, kHeight);
    if (right > x) {
        for (int y = Clamp(g_damage.y_, 0, kHeight); y < bottom; y += kRowsPerStrip) {
            const int  rows = Clamp(bottom - y, 1, kRowsPerStrip);
            const Rect strip{x, y, right - x, rows};
            Surface    surface(g_pixels, strip);
            PaintScene(surface, strip);
            if (!PresentPixels(
                    g_pixels,
                    {static_cast<uint32_t>(x),
                     static_cast<uint32_t>(y),
                     static_cast<uint32_t>(right - x),
                     static_cast<uint32_t>(rows)})) {
                return false;
            }
        }
    }
    g_damage = {};
    return true;
}

/**
 * @brief Opens or dismisses the launcher overlay.
 * @param enabled True to show the applications menu.
 */
void SetOverview(bool enabled) noexcept {
    g_overview = enabled;
    if (enabled) {
        g_drag                = -1;
        const unsigned active = Front();
        g_app_selection       = active < kWindows ? active : 0;
    }
    Damage(kScreen);
}

/**
 * @brief Launches, restores or raises one application.
 * @param index Application index.
 */
void Activate(unsigned index) noexcept {
    Window& window = g_windows[index];
    if (window.state_ == WindowState::CLOSED) {
        if (index == 0) {
            RefreshFiles();
        } else if (index == 1) {
            OpenNotes();
        } else {
            OpenTerminal();
        }
    }
    window.state_ = WindowState::VISIBLE;
    g_overview    = false;
    MoveInStack(index, kWindows - 1);
    Damage(kScreen);
}

/**
 * @brief Changes the current visibility while preserving a minimized application's state.
 * @param index A visible application.
 * @param next MINIMIZED to hide it or CLOSED to release owned resources.
 */
void Hide(unsigned index, WindowState next) noexcept {
    Window& window = g_windows[index];
    window.state_  = next;
    if (next == WindowState::CLOSED) {
        window.maximized_ = false;
        if (index == kTerminal) {
            CloseTerminal();
            RefreshFiles();
        }
    }
    MoveInStack(index, 0);
    Damage(kScreen);
}

/**
 * @brief Maximizes a window or restores its previous floating rectangle.
 * @param index Focused application index.
 */
void ToggleMaximize(unsigned index) noexcept {
    g_windows[index].maximized_ = !g_windows[index].maximized_;
    g_drag                      = -1;
    Damage(kWorkspace);
}

/**
 * @brief Raises the previous running window using the existing stacking order.
 */
void SwitchWindow() noexcept {
    const unsigned active = Front();
    for (unsigned layer = kWindows; layer > 0; --layer) {
        const unsigned index = g_order[layer - 1];
        if (index != active && g_windows[index].state_ != WindowState::CLOSED) {
            Activate(index);
            return;
        }
    }
}

/**
 * @brief Exits or exposes the confirmation action when an unsaved note exists.
 */
void ExitDesktop() noexcept {
    if (NotesDirty() && !g_exit_pending) {
        g_exit_pending = true;
        Activate(1);
        return;
    }
    CloseTerminal();
    g_done = true;
}

/**
 * @brief Dispatches the current click to the shell panel, launcher or topmost client view.
 */
void PressPointer() noexcept {
    if (Contains(kExitButton, g_x, g_y)) {
        ExitDesktop();
        return;
    }
    if (Contains(kApplications, g_x, g_y)) {
        SetOverview(!g_overview);
        return;
    }
    for (unsigned index = 0; index < kWindows; ++index) {
        if (Contains(DockButton(index), g_x, g_y)) {
            if (!g_overview && Front() == index) {
                Hide(index, WindowState::MINIMIZED);
            } else {
                Activate(index);
            }
            return;
        }
    }
    if (g_overview) {
        for (unsigned index = 0; index < kWindows; ++index) {
            if (Contains(OverviewRow(index), g_x, g_y)) {
                Activate(index);
                return;
            }
        }
        if (!Contains(kOverview, g_x, g_y)) {
            SetOverview(false);
        }
        return;
    }

    for (unsigned layer = kWindows; layer > 0; --layer) {
        const unsigned index  = g_order[layer - 1];
        Window&        window = g_windows[index];
        const Rect     box    = Frame(window);
        if (window.state_ != WindowState::VISIBLE || !Contains(box, g_x, g_y)) {
            continue;
        }
        if (Contains(WindowButton(box, 0), g_x, g_y)) {
            Hide(index, WindowState::CLOSED);
            return;
        }
        if (Contains(WindowButton(box, 2), g_x, g_y)) {
            Hide(index, WindowState::MINIMIZED);
            return;
        }
        if (Front() != index) {
            Activate(index);
        }
        if (Contains(WindowButton(box, 1), g_x, g_y)) {
            ToggleMaximize(index);
            return;
        }
        if (index == kTerminal && ClickTerminalTabs(box, g_x, g_y)) {
            Damage(box);
            return;
        }

        const Rect content = Content(window);
        if (g_y < content.y_ && !window.maximized_) {
            g_drag   = static_cast<int>(index);
            g_drag_x = g_x - box.x_;
            g_drag_y = g_y - box.y_;
        } else if (index == 0 && ClickFiles(content, g_x, g_y)) {
            Damage(box);
        } else if (index == 1 && Contains(NotesSaveBounds(content), g_x, g_y)) {
            SaveNotes();
            g_exit_pending = false;
            RefreshFiles();
            Damage(kScreen);
        }
        return;
    }
}

/**
 * @brief Invalidates a pointer-sensitive control under the current cursor.
 */
void DamageHover() noexcept {
    if (Contains(kExitButton, g_x, g_y)) {
        Damage(kExitButton);
        return;
    }
    if (Contains(kApplications, g_x, g_y)) {
        Damage(kApplications);
        return;
    }
    for (unsigned index = 0; index < kWindows; ++index) {
        if (Contains(DockButton(index), g_x, g_y)) {
            Damage(DockButton(index));
            return;
        }
        if (g_overview && Contains(OverviewRow(index), g_x, g_y)) {
            Damage(OverviewRow(index));
            return;
        }
    }
    if (g_overview) {
        return;
    }
    for (unsigned layer = kWindows; layer > 0; --layer) {
        const Window& window = g_windows[g_order[layer - 1]];
        const Rect    box    = Frame(window);
        if (window.state_ != WindowState::VISIBLE || !Contains(box, g_x, g_y)) {
            continue;
        }
        for (unsigned index = 0; index < 3; ++index) {
            const Rect button = WindowButton(box, index);
            if (Contains(button, g_x, g_y)) {
                Damage(button);
            }
        }
        return;
    }
}

/**
 * @brief Applies each tablet report as one movement and button transaction.
 */
void CommitPointer() noexcept {
    if (g_next_x != g_x || g_next_y != g_y) {
        DamageHover();
        Damage(PointerBounds());
        g_x = g_next_x;
        g_y = g_next_y;
        DamageHover();
        Damage(PointerBounds());
        if (g_drag >= 0) {
            Window& window = g_windows[g_drag];
            Damage(window.frame_);

            /*
             * Keep window commands and client controls fully reachable inside the workspace.
             */
            window.frame_.x_ = Clamp(g_x - g_drag_x, kDockWidth, kWidth - window.frame_.width_);
            window.frame_.y_ = Clamp(g_y - g_drag_y, kPanelHeight, kHeight - window.frame_.height_);
            Damage(window.frame_);
        }
    }
    if (g_next_left && !g_left) {
        PressPointer();
    }
    if (!g_next_left) {
        g_drag = -1;
    }
    g_left = g_next_left;
}

/**
 * @brief Translates the printable portion of a US keyboard layout.
 * @param code input key code supplied by the VirtIO keyboard.
 * @return Printable ASCII, newline, backspace or zero.
 */
char Character(uint16_t code) noexcept {
    const bool shift = g_shift != 0;
    if (code >= 2 && code <= 13) {
        return (shift ? "!@#$%^&*()_+" : "1234567890-=")[code - 2];
    }
    if (code >= 16 && code <= 27) {
        return (shift ? "QWERTYUIOP{}" : "qwertyuiop[]")[code - 16];
    }
    if (code >= 30 && code <= 41) {
        return (shift ? "ASDFGHJKL:\"~" : "asdfghjkl;'`")[code - 30];
    }
    if (code >= 44 && code <= 53) {
        return (shift ? "ZXCVBNM<>?" : "zxcvbnm,./")[code - 44];
    }
    switch (code) {
    case 14: return '\b';
    case 28: return '\n';
    case 43: return shift ? '|' : '\\';
    case 57: return ' ';
    default: return '\0';
    }
}

/**
 * @brief Dispatches terminal shortcuts and forwards the remaining keys to the selected shell.
 * @param code Keyboard key code.
 * @param value Press or repeat.
 */
void TerminalKey(uint16_t code, int32_t value) noexcept {
    const Rect frame   = Frame(g_windows[kTerminal]);
    bool       changed = false;
    if (g_control != 0 && g_shift != 0 && (code == 20 || code == 17)) {
        if (value == 1 && code == 20) {
            changed = NewTerminalTab();
        } else if (value == 1) {
            if (!CloseTerminalTab()) {
                Hide(kTerminal, WindowState::CLOSED);
                return;
            }
            changed = true;
        }
    } else if ((code == 104 || code == 109) && (g_control != 0 || g_shift != 0)) {
        changed = g_control != 0 ? SwitchTerminalTab(code == 104) : ScrollTerminal(code == 104);
    } else if (g_control != 0) {
        switch (code) {
        case 32: changed = TypeTerminal('\x04'); break;
        case 44: changed = TypeTerminal('\x1a'); break;
        case 46: changed = TypeTerminal('\x03'); break;
        default: break;
        }
    } else {
        const char* navigation = nullptr;
        switch (code) {
        case 102: navigation = "\x1b[H"; break;
        case 103: navigation = "\x1b[A"; break;
        case 104: navigation = "\x1b[5~"; break;
        case 105: navigation = "\x1b[D"; break;
        case 106: navigation = "\x1b[C"; break;
        case 107: navigation = "\x1b[F"; break;
        case 108: navigation = "\x1b[B"; break;
        case 109: navigation = "\x1b[6~"; break;
        default:  break;
        }
        changed = navigation != nullptr
                      ? SendTerminalKey(navigation, code == 104 || code == 109 ? 4 : 3)
                      : TypeTerminal(code == 15 ? '\t' : Character(code));
    }
    if (changed) {
        Damage(frame);
    }
}

/**
 * @brief Applies modifier tracking, application shortcuts and focused keyboard input.
 * @param code Keyboard key code.
 * @param value Press, repeat or release.
 */
void Key(uint16_t code, int32_t value) noexcept {
    if (code == 42 || code == 54) {
        const unsigned mask = code == 42 ? 1 : 2;
        g_shift             = value != 0 ? g_shift | mask : g_shift & ~mask;
        return;
    }
    if (code == 29 || code == 97) {
        const unsigned mask = code == 29 ? 1 : 2;
        g_control           = value != 0 ? g_control | mask : g_control & ~mask;
        return;
    }
    if (code == 125 || code == 126) {
        const unsigned mask = code == 125 ? 1 : 2;
        if (value == 1) {
            if (g_super == 0) {
                g_super_used = false;
            }
            g_super |= mask;
        } else if (value == 0 && (g_super & mask) != 0) {
            g_super &= ~mask;
            if (g_super == 0 && !g_super_used) {
                SetOverview(!g_overview);
            }
        }
        return;
    }
    if (value == 0) {
        return;
    }

    const unsigned active = Front();
    if (g_super != 0) {
        g_super_used = true;
        if (value == 1 && code == 15) {
            SwitchWindow();
        } else if (value == 1 && !g_overview && active < kWindows) {
            if ((code == 103 && !g_windows[active].maximized_) ||
                (code == 108 && g_windows[active].maximized_)) {
                ToggleMaximize(active);
            } else if (code == 108) {
                Hide(active, WindowState::MINIMIZED);
            }
        }
        return;
    }
    if (code >= 59 && code <= 61 && value == 1) {
        Activate(code - 59);
    } else if (code == 68 && value == 1) {
        ExitDesktop();
    } else if (g_overview) {
        if (code == 1) {
            SetOverview(false);
        } else if (code == 28) {
            Activate(g_app_selection);
        } else if (code == 103 || code == 108) {
            Damage(OverviewRow(g_app_selection));
            g_app_selection = (g_app_selection + (code == 103 ? kWindows - 1 : 1)) % kWindows;
            Damage(OverviewRow(g_app_selection));
        }
    } else if (active == 0 && KeyFiles(code)) {
        Damage(Frame(g_windows[active]));
    } else if (active == 1) {
        if (g_control != 0 && code == 31) {
            SaveNotes();
            g_exit_pending = false;
            RefreshFiles();
            Damage(kScreen);
        } else if (g_control == 0 && TypeNote(Character(code))) {
            if (g_exit_pending) {
                g_exit_pending = false;
                Damage(kExitButton);
            }
            Damage(Frame(g_windows[active]));
        }
    } else if (active == kTerminal) {
        TerminalKey(code, value);
    }
}

/**
 * @brief Converts device wire events into the desktop input state.
 * @param event Received VirtIO input event.
 */
void ApplyInput(const InputEvent& event) noexcept {
    if (event.type_ == 3) {
        if (event.code_ == 0) {
            g_next_x = Clamp(event.value_, 0, 32767) * (kWidth - 1) / 32767;
        } else if (event.code_ == 1) {
            g_next_y = Clamp(event.value_, 0, 32767) * (kHeight - 1) / 32767;
        }
    } else if (event.type_ == 1) {
        if (event.code_ == 272) {
            g_next_left = event.value_ != 0;
        } else {
            Key(event.code_, event.value_);
        }
    } else if (event.type_ == 0 && event.code_ == 0) {
        CommitPointer();
    }
}

}  // namespace

/**
 * @brief Starts the desktop in a normal user process and blocks on input when idle.
 * @param argc Unused startup argument count.
 * @param argv Unused argument array.
 * @param envp Unused process environment.
 * @return Zero after leaving the desktop or a nonzero device status.
 */
int UserMain(int argc, char** argv, char** envp) noexcept {
    static_cast<void>(argc);
    static_cast<void>(argv);
    static_cast<void>(envp);
    int width;
    int height;
    if (!AcquireDisplay(width, height) || width != kWidth || height != kHeight) {
        return 1;
    }
    RefreshFiles();
    while (!g_done) {
        const Window& terminal = g_windows[kTerminal];
        if (terminal.state_ != WindowState::CLOSED) {
            /*
             * Unselected and minimized terminals must keep draining their children.
             */
            const Rect changed = PumpTerminal(Content(terminal));
            if (terminal.state_ == WindowState::VISIBLE) {
                Damage(changed);
            }
        }
        if (!Repaint()) {
            CloseTerminal();
            return 2;
        }
        InputEvent     events[32];
        int            outputs[kTerminalTabs];
        const unsigned outputCount = TerminalOutputs(outputs);
        const int      count =
            ReadDisplayInput(events, sizeof(events) / sizeof(events[0]), outputs, outputCount);
        if (count < 0) {
            if (errno == EINTR) {
                continue;
            }
            CloseTerminal();
            return 3;
        }
        for (int index = 0; index < count && !g_done; ++index) {
            ApplyInput(events[index]);
        }
    }
    return 0;
}
