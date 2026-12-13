/**
 * @file terminal.cc
 * @brief Graphical pseudoterminal for a separately loaded POSIX shell.
 */

#include "user/desktop/terminal.h"

#include "user/desktop/terminal-screen.h"

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/signal.h"
#include "user/include/spawn.h"
#include "user/include/stdlib.h"
#include "user/include/sys/ioctl.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/wait.h"
#include "user/include/unistd.h"

namespace XOS::MiniOS::User {

namespace {

/*
 * Screen geometry uses the incumbent bitmap font and desktop spacing.
 */
constexpr int      kColumns            = Screen::column_count_;
constexpr int      kRows               = Screen::row_count_;
constexpr int      kGlyphSize          = 12;
constexpr int      kRowHeight          = 17;
constexpr int      kTop                = 14;
constexpr uint32_t kTerminalBackground = 0x211925;
constexpr uint32_t kTerminalText       = 0xf1e7f6;
constexpr uint32_t kTerminalStatus     = 0xd2c0de;
constexpr char     kInputHint[]        = "Ctrl+Shift+T new tab   Shift+PgUp history";

constexpr char kStorageError[] = "Unable to allocate terminal. Enter retries.";

constexpr uint32_t kColors[] = {
    kTerminalText,
    0x211925,
    0xcc6066,
    0x8ed6a0,
    0xe4c47b,
    0x7ca4e3,
    0xd18fcb,
    0x80cad1,
    0xe6dce9,
    0x95849c,
    0xf28791,
    0xa8efb6,
    0xf5dda3,
    0xa5c8f9,
    0xe9b9ed,
    0xa9eae9,
    0xffffff,
};

/**
 * @brief Position in the bounded ANSI input parser.
 */
enum class Sequence {
    /**
     * @brief Plain text and one-byte controls.
     */
    TEXT,

    /**
     * @brief Awaiting the byte after ESC.
     */
    ESCAPE,

    /**
     * @brief Reading numeric control-sequence parameters.
     */
    CSI,

    /**
     * @brief Skipping a control string until its terminator.
     */
    STRING,

    /**
     * @brief Testing for ESC followed by a string terminator.
     */
    STRING_ESCAPE,
};

/**
 * @brief PTY, parser, screen buffers and viewport belonging to one desktop tab.
 */
struct TerminalSession {
    /**
     * @brief Transcript, application screen and current drawing target.
     */
    Screen primary_;

    /**
     * @brief Alternate grid for full-screen applications.
     */
    Screen alternate_;

    /**
     * @brief Active grid borrowed from this session.
     */
    Screen* screen_;

    /**
     * @brief PTY geometry, status, shell PID and master descriptor.
     */
    winsize dimensions_;

    /**
     * @brief Optional terminal status text.
     */
    const char* status_;

    /**
     * @brief Process identifier of the child shell.
     */
    pid_t shell_;

    /**
     * @brief Master pseudo-terminal descriptor.
     */
    int master_;

    /**
     * @brief Visible dimensions, history offset and damaged row range.
     */
    int height_;

    /**
     * @brief Visible columns in character cells.
     */
    int width_;

    /**
     * @brief Rows scrolled back from the current output.
     */
    int scroll_;

    /**
     * @brief First row requiring redraw.
     */
    int first_dirty_;

    /**
     * @brief Last row requiring redraw, inclusive.
     */
    int last_dirty_;

    /**
     * @brief ANSI parser progress and current text and cursor attributes.
     */
    Sequence sequence_;

    /**
     * @brief Numeric arguments accumulated for the control sequence.
     */
    unsigned parameters_[6];

    /**
     * @brief Index of the current argument.
     */
    unsigned parameter_;

    /**
     * @brief Palette index for subsequent glyphs.
     */
    uint8_t ink_;

    /**
     * @brief Whether to render the cursor.
     */
    bool show_cursor_;

    /**
     * @brief Whether a private mode prefix was received.
     */
    bool private_sequence_;

    /**
     * @brief Whether to discard the sequence at its terminator.
     */
    bool invalid_sequence_;
};

/*
 * The compositor owns all tabs. The order is independent of the reusable session slots.
 */
constinit TerminalSession* g_sessions[kTerminalTabs]{};
constinit unsigned         g_tabs[kTerminalTabs]{};
constinit unsigned         g_count  = 0;
constinit unsigned         g_active = 0;

/**
 * @brief Closes and invalidates one descriptor owned by the desktop.
 * @param descriptor Writable descriptor slot, possibly empty.
 */
void Close(int& descriptor) noexcept {
    if (descriptor >= 0) {
        static_cast<void>(close(descriptor));
        descriptor = -1;
    }
}

/**
 * @brief Binds standard streams to the slave and starts a separate shell session.
 * @param slave Open slave descriptor.
 * @param child Writable PID result.
 * @return True after a successful spawn.
 */
bool SpawnShell(int slave, pid_t& child) noexcept {
    posix_spawn_file_actions_t actions;
    if (posix_spawn_file_actions_init(&actions) != 0) {
        return false;
    }
    char       path[]      = "/bin/sh";
    char       mode[]      = "--desktop-session";
    char*      arguments[] = {path, mode, nullptr};
    const bool started = posix_spawn_file_actions_adddup2(&actions, slave, STDIN_FILENO) == 0 &&
                         posix_spawn_file_actions_adddup2(&actions, slave, STDOUT_FILENO) == 0 &&
                         posix_spawn_file_actions_adddup2(&actions, slave, STDERR_FILENO) == 0 &&
                         posix_spawn(&child, path, &actions, nullptr, arguments, nullptr) == 0;
    static_cast<void>(posix_spawn_file_actions_destroy(&actions));
    return started;
}

/**
 * @brief Clamps a character coordinate to the active screen.
 * @param value Candidate zero-based coordinate.
 * @param extent Size in cells, at least one.
 * @return Coordinate between zero and extent minus one.
 */
int ClampCell(int value, int extent) noexcept {
    return value < 0 ? 0 : (value < extent ? value : extent - 1);
}

/**
 * @brief Includes a changed row in the next repaint.
 * @param session Terminal tab being updated.
 * @param row Screen-relative row.
 */
void DirtyRow(TerminalSession& session, int row) noexcept {
    if (row < session.first_dirty_) {
        session.first_dirty_ = row;
    }
    if (row > session.last_dirty_) {
        session.last_dirty_ = row;
    }
}

/**
 * @brief Invalidates the entire text viewport after a scroll or buffer switch.
 * @param session Terminal tab being updated.
 */
void DirtyScreen(TerminalSession& session) noexcept {
    session.first_dirty_ = 0;
    session.last_dirty_  = session.height_ - 1;
}

/**
 * @brief Erases an interval in a row of the visible grid.
 * @param session Terminal tab being updated.
 * @param row Screen-relative row.
 * @param first Inclusive first column.
 * @param last Exclusive end column.
 */
void Erase(TerminalSession& session, int row, int first, int last) noexcept {
    DirtyRow(session, row);
    const int storage = (session.screen_->top_ + row) % kRows;
    for (int column = first; column < last; ++column) {
        session.screen_->glyphs_[storage][column] = '\0';
        session.screen_->inks_[storage][column]   = 0;
    }
}

/**
 * @brief Moves down one row, scrolling when at the bottom of the viewport.
 * @param session Terminal tab being updated.
 */
void AdvanceRow(TerminalSession& session) noexcept {
    session.screen_->wrap_ = false;
    if (session.screen_->row_ + 1 < session.height_) {
        ++session.screen_->row_;
    } else {
        session.screen_->top_ = (session.screen_->top_ + 1) % kRows;
        if (session.screen_ == &session.primary_) {
            const int capacity = kRows - session.height_;
            if (session.primary_.history_ < capacity) {
                ++session.primary_.history_;
            }
            if (session.scroll_ != 0 && session.scroll_ < session.primary_.history_) {
                ++session.scroll_;
            }
        }
        Erase(session, session.screen_->row_, 0, kColumns);
        DirtyScreen(session);
    }
}

/**
 * @brief Writes a printable byte at the cursor, respecting deferred line wrap.
 * @param session Terminal tab being updated.
 * @param character Printable byte.
 */
void Put(TerminalSession& session, char character) noexcept {
    if (session.screen_->wrap_) {
        session.screen_->column_ = 0;
        AdvanceRow(session);
    }
    DirtyRow(session, session.screen_->row_);
    const int storage = (session.screen_->top_ + session.screen_->row_) % kRows;
    session.screen_->glyphs_[storage][session.screen_->column_] = character;
    session.screen_->inks_[storage][session.screen_->column_]   = session.ink_;
    if (session.screen_->column_ + 1 < session.width_) {
        ++session.screen_->column_;
    } else {
        session.screen_->wrap_ = true;
    }
}

/**
 * @brief Applies cursor and screen erasure without moving the cursor.
 * @param session Terminal tab being updated.
 * @param wholeDisplay True for erase-display, false for erase-line.
 * @param mode Zero from cursor, one through cursor, or two for the entire area.
 */
void EraseDisplay(TerminalSession& session, bool wholeDisplay, unsigned mode) noexcept {
    if (wholeDisplay && mode == 3) {
        session.screen_->history_ = 0;
        session.scroll_           = 0;
        DirtyScreen(session);
    }
    if (mode > 2) {
        return;
    }

    const int first = wholeDisplay && mode != 0 ? 0 : session.screen_->row_;
    const int end   = wholeDisplay && mode != 1 ? session.height_ : session.screen_->row_ + 1;
    for (int row = first; row < end; ++row) {
        Erase(
            session,
            row,
            row == session.screen_->row_ && mode == 0 ? session.screen_->column_ : 0,
            row == session.screen_->row_ && mode == 1 ? session.screen_->column_ + 1
                                                      : session.width_);
    }
}

/**
 * @brief Changes the foreground color of subsequent glyphs.
 * @param session Terminal tab being updated.
 */
void SetRendition(TerminalSession& session) noexcept {
    for (unsigned index = 0; index <= session.parameter_; ++index) {
        const unsigned value = session.parameters_[index];
        if (value == 0 || value == 39) {
            session.ink_ = 0;
        } else if (value >= 30 && value <= 37) {
            session.ink_ = static_cast<uint8_t>(value - 29);
        } else if (value >= 90 && value <= 97) {
            session.ink_ = static_cast<uint8_t>(value - 81);
        } else if (value == 38 || value == 48 || value == 58) {
            /*
             * Skip the operands of unsupported indexed or RGB color commands.
             */
            if (index + 1 <= session.parameter_) {
                index += session.parameters_[index + 1] == 2 ? 4 : 2;
            }
        }
    }
}

/**
 * @brief Switches to a clean application screen or restores the shell screen.
 * @param session Terminal tab being updated.
 * @param active True to enter alternate-screen mode.
 */
void SetAlternateScreen(TerminalSession& session, bool active) noexcept {
    Screen* screen = active ? &session.alternate_ : &session.primary_;
    if (screen == session.screen_) {
        return;
    }
    if (active) {
        session.alternate_ = {};
    }
    session.screen_ = screen;
    session.scroll_ = 0;
    DirtyScreen(session);
}

/**
 * @brief Executes a complete ANSI control sequence.
 * @param session Terminal tab being updated.
 * @param command Final byte.
 */
void ApplySequence(TerminalSession& session, char command) noexcept {
    if (session.invalid_sequence_) {
        return;
    }
    if (session.private_sequence_) {
        if (command == 'h' || command == 'l') {
            const bool enabled = command == 'h';
            for (unsigned index = 0; index <= session.parameter_; ++index) {
                switch (session.parameters_[index]) {
                case 25:   session.show_cursor_ = enabled; break;
                case 47:
                case 1047:
                case 1049: SetAlternateScreen(session, enabled); break;
                default:   break;
                }
            }
        }
        return;
    }

    const int amount = session.parameters_[0] == 0 ? 1 : static_cast<int>(session.parameters_[0]);
    switch (command) {
    case 'A':
        session.screen_->row_ = ClampCell(session.screen_->row_ - amount, session.height_);
        break;
    case 'B':
        session.screen_->row_ = ClampCell(session.screen_->row_ + amount, session.height_);
        break;
    case 'C':
        session.screen_->column_ = ClampCell(session.screen_->column_ + amount, session.width_);
        break;
    case 'D':
        session.screen_->column_ = ClampCell(session.screen_->column_ - amount, session.width_);
        break;
    case 'G': session.screen_->column_ = ClampCell(amount - 1, session.width_); break;
    case 'f':
    case 'H':
        session.screen_->row_ = ClampCell(amount - 1, session.height_);
        session.screen_->column_ =
            ClampCell(static_cast<int>(session.parameters_[1]) - 1, session.width_);
        break;
    case 'd': session.screen_->row_ = ClampCell(amount - 1, session.height_); break;
    case 'J': EraseDisplay(session, true, session.parameters_[0]); break;
    case 'K': EraseDisplay(session, false, session.parameters_[0]); break;
    case 'm': SetRendition(session); return;
    case 's':
        session.screen_->saved_row_    = session.screen_->row_;
        session.screen_->saved_column_ = session.screen_->column_;
        return;
    case 'u':
        session.screen_->row_    = ClampCell(session.screen_->saved_row_, session.height_);
        session.screen_->column_ = ClampCell(session.screen_->saved_column_, session.width_);
        break;
    default: return;
    }
    session.screen_->wrap_ = false;
}

/**
 * @brief Consumes basic terminal controls and incremental escape sequences.
 * @param session Terminal tab being updated.
 * @param character Byte from the master output stream.
 */
void Append(TerminalSession& session, char character) noexcept {
    if (session.sequence_ == Sequence::STRING || session.sequence_ == Sequence::STRING_ESCAPE) {
        if (character == '\x07' ||
            (session.sequence_ == Sequence::STRING_ESCAPE && character == '\\')) {
            session.sequence_ = Sequence::TEXT;
        } else {
            session.sequence_ = character == '\x1b' ? Sequence::STRING_ESCAPE : Sequence::STRING;
        }
        return;
    }
    if (character == '\x1b') {
        session.sequence_ = Sequence::ESCAPE;
        return;
    }
    if (session.sequence_ == Sequence::ESCAPE) {
        session.sequence_ = Sequence::TEXT;
        switch (character) {
        case '[':
            session.sequence_ = Sequence::CSI;
            for (unsigned& parameter : session.parameters_) {
                parameter = 0;
            }
            session.parameter_        = 0;
            session.private_sequence_ = false;
            session.invalid_sequence_ = false;
            break;
        case ']':
        case 'P':
        case '^':
        case '_': session.sequence_ = Sequence::STRING; break;
        case '7':
            session.screen_->saved_row_    = session.screen_->row_;
            session.screen_->saved_column_ = session.screen_->column_;
            break;
        case '8':
            session.screen_->row_    = ClampCell(session.screen_->saved_row_, session.height_);
            session.screen_->column_ = ClampCell(session.screen_->saved_column_, session.width_);
            session.screen_->wrap_   = false;
            break;
        default: break;
        }
        return;
    }
    if (session.sequence_ == Sequence::CSI) {
        if (character >= '0' && character <= '9') {
            unsigned& parameter = session.parameters_[session.parameter_];
            if (parameter < 1000) {
                parameter = parameter * 10 + static_cast<unsigned>(character - '0');
            }
        } else if (
            character == ';' &&
            session.parameter_ + 1 < sizeof(session.parameters_) / sizeof(unsigned)) {
            ++session.parameter_;
        } else if (character == '?' && session.parameter_ == 0 && session.parameters_[0] == 0) {
            session.private_sequence_ = true;
        } else if (character >= '@' && character <= '~') {
            ApplySequence(session, character);
            session.sequence_ = Sequence::TEXT;
        } else {
            session.invalid_sequence_ = true;
        }
        return;
    }

    switch (character) {
    case '\n': AdvanceRow(session); break;
    case '\r':
        session.screen_->column_ = 0;
        session.screen_->wrap_   = false;
        break;
    case '\b':
        if (session.screen_->column_ > 0 && !session.screen_->wrap_) {
            --session.screen_->column_;
        }
        session.screen_->wrap_ = false;
        break;
    case '\t':
        session.screen_->column_ =
            ClampCell((session.screen_->column_ + 8) / 8 * 8, session.width_);
        session.screen_->wrap_ = false;
        break;
    default:
        if (character >= ' ' && character <= '~') {
            Put(session, character);
        }
        break;
    }
}

/**
 * @brief Keeps a screen cursor visible when the window changes dimensions.
 * @param screen Buffer to update.
 * @param width New column count.
 * @param height New row count.
 * @param oldHeight Previous row count.
 * @param keepHistory Whether displaced rows belong to the transcript history.
 */
void ResizeScreen(Screen& screen, int width, int height, int oldHeight, bool keepHistory) noexcept {
    if (screen.row_ >= height) {
        const int shift = screen.row_ - height + 1;
        screen.top_     = (screen.top_ + shift) % kRows;
        screen.row_ -= shift;
        if (keepHistory) {
            screen.history_ += shift;
        }
    }
    if (screen.history_ > kRows - height) {
        screen.history_ = kRows - height;
    }
    for (int row = oldHeight; row < height; ++row) {
        const int storage = (screen.top_ + row) % kRows;
        __builtin_memset(screen.glyphs_[storage], 0, kColumns);
        __builtin_memset(screen.inks_[storage], 0, kColumns);
    }
    screen.column_ = ClampCell(screen.column_, width);
    screen.wrap_   = false;
}

/**
 * @brief Synchronizes the viewport and slave window size with the desktop.
 * @param session Terminal tab being updated.
 * @param bounds Terminal client area in pixels.
 * @return True when the cell or pixel geometry changed.
 */
bool Resize(TerminalSession& session, Rect bounds) noexcept {
    const winsize next{
        static_cast<unsigned short>(1 + ClampCell((bounds.height_ - 52) / kRowHeight - 1, kRows)),
        static_cast<unsigned short>(1 + ClampCell((bounds.width_ - 30) / kGlyphSize - 1, kColumns)),
        static_cast<unsigned short>(bounds.width_ - 30),
        static_cast<unsigned short>(bounds.height_ - 52),
    };
    if (next.ws_row == session.dimensions_.ws_row && next.ws_col == session.dimensions_.ws_col &&
        next.ws_xpixel == session.dimensions_.ws_xpixel &&
        next.ws_ypixel == session.dimensions_.ws_ypixel) {
        return false;
    }

    const int oldHeight = session.height_;
    session.dimensions_ = next;
    session.height_     = next.ws_row;
    session.width_      = next.ws_col;
    ResizeScreen(session.primary_, session.width_, session.height_, oldHeight, true);
    ResizeScreen(session.alternate_, session.width_, session.height_, oldHeight, false);
    if (session.scroll_ > session.primary_.history_) {
        session.scroll_ = session.primary_.history_;
    }
    if (session.master_ >= 0) {
        static_cast<void>(ioctl(session.master_, TIOCSWINSZ, &session.dimensions_));
    }
    return true;
}

/**
 * @brief Records process exit without waiting for a live shell.
 * @param session Terminal tab being updated.
 * @return True when the status changed.
 */
bool CollectShell(TerminalSession& session) noexcept {
    if (session.shell_ <= 0 || waitpid(session.shell_, nullptr, WNOHANG) != session.shell_) {
        return false;
    }

    session.shell_ = 0;
    return true;
}

/**
 * @brief Releases one tab's PTY and reaps its shell.
 * @param session Session to close.
 */
void CloseSession(TerminalSession& session) noexcept {
    Close(session.master_);
    if (session.shell_ > 0) {
        /*
         * A shell which has yet to call setsid() needs to be signalled by PID.
         */
        if (kill(-session.shell_, SIGKILL) != 0) {
            static_cast<void>(kill(session.shell_, SIGKILL));
        }
        while (waitpid(session.shell_, nullptr, 0) < 0 && errno == EINTR) {
        }
        session.shell_ = 0;
    }
}

/**
 * @brief Reaps the shell, unmaps its buffers and makes the tab number reusable.
 * @param slot Index in the session storage array.
 */
void ReleaseTab(unsigned slot) noexcept {
    TerminalSession* session = g_sessions[slot];
    CloseSession(*session);
    static_cast<void>(munmap(session, sizeof(*session)));
    g_sessions[slot] = nullptr;
}

/**
 * @brief Starts a fresh shell with its standard streams attached to a new slave.
 * @param session Inactive or unused tab slot.
 */
void StartSession(TerminalSession& session) noexcept {
    __builtin_memset(&session, 0, sizeof(session));
    session.screen_      = &session.primary_;
    session.height_      = 1;
    session.width_       = kColumns;
    session.show_cursor_ = true;
    session.sequence_    = Sequence::TEXT;
    session.master_      = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC | O_NONBLOCK);

    char path[24];
    int  slave = -1;
    if (session.master_ >= 0 && grantpt(session.master_) == 0 && unlockpt(session.master_) == 0 &&
        ptsname_r(session.master_, path, sizeof(path)) == 0) {
        slave = open(path, O_RDWR | O_NOCTTY | O_CLOEXEC);
    }
    if (slave < 0 || !SpawnShell(slave, session.shell_)) {
        Close(slave);
        Close(session.master_);
        session.status_ = "Unable to start shell. Enter retries.";
        return;
    }
    Close(slave);
    session.status_ = kInputHint;
}

/**
 * @brief Consumes one bounded read from a tab and calculates the affected rows.
 * @param session Session whose PTY is being drained.
 * @param bounds Terminal client area.
 * @return Damaged rectangle, possibly empty.
 */
Rect PumpSession(TerminalSession& session, Rect bounds) noexcept {
    const bool resized = Resize(session, bounds);
    if (session.master_ < 0) {
        static_cast<void>(CollectShell(session));
        return resized ? bounds : Rect{};
    }
    char          message[512];
    const ssize_t count = read(session.master_, message, sizeof(message));
    if (count > 0) {
        session.first_dirty_    = session.height_;
        session.last_dirty_     = -1;
        const int  rowBefore    = session.screen_->row_;
        const int  columnBefore = session.screen_->column_;
        const bool cursorBefore = session.show_cursor_;
        const int  scrollBefore = session.scroll_;
        for (ssize_t index = 0; index < count; ++index) {
            Append(session, message[index]);
        }
        if (rowBefore != session.screen_->row_ || columnBefore != session.screen_->column_ ||
            cursorBefore != session.show_cursor_) {
            DirtyRow(session, rowBefore);
            DirtyRow(session, session.screen_->row_);
        }
        if (resized || scrollBefore != session.scroll_) {
            return bounds;
        }
        if (session.first_dirty_ <= session.last_dirty_) {
            if (session.scroll_ != 0) {
                return bounds;
            }

            return {
                bounds.x_,
                bounds.y_ + kTop + session.first_dirty_ * kRowHeight,
                bounds.width_,
                (session.last_dirty_ - session.first_dirty_ + 1) * kRowHeight};
        }
        return {};
    }

    const int error = errno;
    if (count < 0 && (error == EAGAIN || error == EINTR)) {
        return resized ? bounds : Rect{};
    }
    Close(session.master_);
    static_cast<void>(CollectShell(session));
    session.status_ = count == 0 || error == EIO ? "Shell exited. Enter reopens."
                                                 : "Shell output failed. Enter reopens.";
    return bounds;
}

/**
 * @brief Places a terminal tab or its add button in the title bar.
 * @param frame Terminal window rectangle.
 * @param index Zero-based tab position, or the tab count for the add button.
 * @return Clickable rectangle.
 */
Rect TabBounds(Rect frame, unsigned index) noexcept {
    return {
        frame.x_ + 150 + 80 * static_cast<int>(index),
        frame.y_ + 9,
        index == g_count ? 28 : 76,
        26};
}

}  // namespace

/**
 * @brief Starts a new shell on a pseudoterminal.
 */
void OpenTerminal() noexcept {
    if (g_count == 0) {
        static_cast<void>(NewTerminalTab());
    }
}

/**
 * @brief Closes the terminal and terminates and collects the shell session.
 */
void CloseTerminal() noexcept {
    for (unsigned index = 0; index < g_count; ++index) {
        ReleaseTab(g_tabs[index]);
    }
    g_count  = 0;
    g_active = 0;
}

/**
 * @brief Starts and selects another independent shell tab.
 * @return True if a tab was added.
 */
bool NewTerminalTab() noexcept {
    if (g_count == kTerminalTabs) {
        return false;
    }

    /*
     * Keep the transcript outside the fixed executable image aperture.
     */
    void* storage = mmap(
        nullptr,
        sizeof(TerminalSession),
        PROT_READ | PROT_WRITE,
        MAP_PRIVATE | MAP_ANONYMOUS,
        -1,
        0);
    if (storage == MAP_FAILED) {
        return false;
    }
    unsigned slot = 0;
    while (g_sessions[slot] != nullptr) {
        ++slot;
    }
    g_sessions[slot] = static_cast<TerminalSession*>(storage);
    StartSession(*g_sessions[slot]);
    g_active          = g_count;
    g_tabs[g_count++] = slot;
    return true;
}

/**
 * @brief Closes the selected shell tab and selects an adjacent one.
 * @return True if the window has a remaining tab.
 */
bool CloseTerminalTab() noexcept {
    if (g_count == 0) {
        return false;
    }
    ReleaseTab(g_tabs[g_active]);
    --g_count;
    for (unsigned next = g_active; next < g_count; ++next) {
        g_tabs[next] = g_tabs[next + 1];
    }
    if (g_active >= g_count) {
        g_active = g_count == 0 ? 0 : g_count - 1;
    }
    return g_count != 0;
}

/**
 * @brief Selects an adjacent tab, wrapping at the ends.
 * @param previous True to select the tab to the left.
 * @return True when the selection changed.
 */
bool SwitchTerminalTab(bool previous) noexcept {
    if (g_count < 2) {
        return false;
    }
    g_active = (g_active + (previous ? g_count - 1 : 1)) % g_count;
    return true;
}

/**
 * @brief Moves the active transcript by one page.
 * @param older True to move toward earlier output.
 * @return True when the transcript view moved.
 */
bool ScrollTerminal(bool older) noexcept {
    if (g_count == 0) {
        return false;
    }
    TerminalSession& session = *g_sessions[g_tabs[g_active]];
    const int        limit   = session.screen_ == &session.primary_ ? session.primary_.history_ : 0;
    const int        page    = session.height_ > 1 ? session.height_ - 1 : 1;
    const int        next    = ClampCell(session.scroll_ + (older ? page : -page), limit + 1);
    const bool       changed = next != session.scroll_;
    session.scroll_          = next;
    return changed;
}

/**
 * @brief Lists all tab PTY masters so any session can wake the compositor.
 * @param descriptors Receives the live file descriptors.
 * @return Number of descriptors written.
 */
unsigned TerminalOutputs(int (&descriptors)[kTerminalTabs]) noexcept {
    unsigned count = 0;
    for (unsigned index = 0; index < g_count; ++index) {
        const int master = g_sessions[g_tabs[index]]->master_;
        if (master >= 0) {
            descriptors[count++] = master;
        }
    }
    return count;
}

/**
 * @brief Drains a bounded amount of output from each tab without waiting.
 * @param bounds Terminal content rectangle.
 * @return Screen rectangle changed by output or an empty rectangle.
 */
Rect PumpTerminal(Rect bounds) noexcept {
    Rect active{};
    for (unsigned index = 0; index < g_count; ++index) {
        const Rect changed = PumpSession(*g_sessions[g_tabs[index]], bounds);
        if (index == g_active) {
            active = changed;
        }
    }
    return active;
}

/**
 * @brief Forwards an encoded navigation key to the active PTY.
 * @param sequence Terminal input bytes.
 * @param length Byte count.
 * @return True when input returned the viewport to the live output.
 */
bool SendTerminalKey(const char* sequence, size_t length) noexcept {
    if (g_count == 0) {
        return false;
    }
    TerminalSession& session = *g_sessions[g_tabs[g_active]];
    if (session.master_ < 0) {
        return false;
    }

    const bool scrolled = session.scroll_ != 0;
    session.scroll_     = 0;
    static_cast<void>(write(session.master_, sequence, length));
    return scrolled;
}

/**
 * @brief Forwards a printable byte, nonprinting line control or EOF to the shell.
 * @param character Keyboard byte, including terminal control characters.
 * @return True when the view or status changed.
 */
bool TypeTerminal(char character) noexcept {
    if (character == '\0') {
        return false;
    }
    if (g_count == 0) {
        return character == '\n' && NewTerminalTab();
    }
    TerminalSession& session = *g_sessions[g_tabs[g_active]];
    if (session.master_ < 0) {
        if (character == '\n') {
            CloseSession(session);
            StartSession(session);
            return true;
        }

        return false;
    }

    const bool scrolled = session.scroll_ != 0;
    session.scroll_     = 0;
    if (write(session.master_, &character, 1) == 1) {
        const bool changed = session.status_ != kInputHint;
        session.status_    = kInputHint;
        return scrolled || changed;
    }

    session.status_ = errno == EIO ? "Shell exited. Enter reopens." : "Input busy. Try again.";
    return true;
}

/**
 * @brief Applies a pointer click within the terminal tabs or add button.
 * @param frame Terminal window rectangle.
 * @param x Pointer abscissa in screen coordinates.
 * @param y Pointer ordinate in screen coordinates.
 * @return True when a tab control handled the click.
 */
bool ClickTerminalTabs(Rect frame, int x, int y) noexcept {
    for (unsigned index = 0; index < g_count; ++index) {
        const Rect tab = TabBounds(frame, index);
        if (Contains(tab, x, y)) {
            if (index == g_active && g_count > 1 && x >= tab.x_ + 62) {
                static_cast<void>(CloseTerminalTab());
            } else {
                g_active = index;
            }
            return true;
        }
    }
    return g_count < kTerminalTabs && Contains(TabBounds(frame, g_count), x, y) && NewTerminalTab();
}

/**
 * @brief Draws the tab strip in the terminal window title bar.
 * @param target Damage strip.
 * @param frame Terminal window rectangle.
 */
void PaintTerminalTabs(const Surface& target, Rect frame) noexcept {
    for (unsigned index = 0; index < g_count; ++index) {
        const Rect tab      = TabBounds(frame, index);
        const bool selected = index == g_active;
        target.Fill(tab, selected ? kTerminalBackground : 0x47334a);
        if (selected) {
            target.Fill({tab.x_, tab.y_ + tab.height_ - 2, tab.width_, 2}, kHighlight);
        }
        const char label[] = {
            'S', 'h', 'e', 'l', 'l', ' ', static_cast<char>('1' + g_tabs[index]), '\0'};
        target.DrawText(label, tab.x_ + 6, tab.y_ + 8, tab.x_ + tab.width_, kTerminalText, 8);
        if (selected && g_count > 1) {
            target.DrawText("x", tab.x_ + 62, tab.y_ + 7, tab.x_ + tab.width_, kTerminalStatus, 10);
        }
    }
    if (g_count < kTerminalTabs) {
        const Rect add = TabBounds(frame, g_count);
        target.Fill(add, 0x47334a);
        target.Fill({add.x_ + 9, add.y_ + 12, 10, 2}, kTerminalText);
        target.Fill({add.x_ + 13, add.y_ + 8, 2, 10}, kTerminalText);
    }
}

/**
 * @brief Draws the transcript and a status line in the given content area.
 * @param target Damage strip.
 * @param bounds Terminal content rectangle.
 * @param focused Whether the active insertion cursor should be visible.
 */
void PaintTerminal(const Surface& target, Rect bounds, bool focused) noexcept {
    target.Fill(bounds, kTerminalBackground);
    const int left   = bounds.x_ + 15;
    const int right  = bounds.x_ + bounds.width_ - 15;
    const int status = bounds.y_ + bounds.height_ - 31;
    if (g_count == 0) {
        target.DrawText(kStorageError, left, status + 10, right, kTerminalStatus);
        return;
    }

    const TerminalSession& session = *g_sessions[g_tabs[g_active]];
    for (int row = 0; row < session.height_; ++row) {
        const int y       = bounds.y_ + kTop + kRowHeight * row;
        const int storage = (session.screen_->top_ + row + kRows - session.scroll_) % kRows;
        for (int column = 0; column < session.width_; ++column) {
            const char cell = session.screen_->glyphs_[storage][column];
            if (cell > ' ') {
                const char glyph[] = {cell, '\0'};
                target.DrawText(
                    glyph,
                    left + column * kGlyphSize,
                    y,
                    right,
                    kColors[session.screen_->inks_[storage][column]],
                    kGlyphSize);
            }
        }
    }
    if (focused && session.master_ >= 0 && session.show_cursor_ && session.scroll_ == 0) {
        const int caret = left + session.screen_->column_ * kGlyphSize;
        target.Fill({caret, bounds.y_ + 25 + kRowHeight * session.screen_->row_, 7, 1}, kHighlight);
    }
    target.Fill({left, status, right - left, 1}, kSecondary);
    const char* hint = session.scroll_ == 0 ? session.status_ : "Scrollback   Shift+PgDn to return";
    target.DrawText(hint, left, status + 10, right, kTerminalStatus);
}

}  // namespace XOS::MiniOS::User
