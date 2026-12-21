/**
 * @file win32-ime-session.h
 * @brief Tracks the focused editor's native IMM composition stream.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_WINDOWS_WIN32_IME_SESSION_H
#define NXR_UI_BACKEND_PLATFORM_WINDOWS_WIN32_IME_SESSION_H

#include <cstdint>

namespace XOS::UI::Detail {

/**
 * @brief Keep IMM messages scoped to the editor that received the composition.
 * @details Some IMEs deliver a result after the composition ends. Retain ownership until the
 *          editor changes or IMM starts another sequence.
 */
class Win32ImeSession final {
public:

    /**
     * @brief Start an explicitly signaled composition and invalidate older in-flight updates.
     */
    void Begin() noexcept {
        ++generation_;
        ObserveText();
    }

    /**
     * @brief Track a composition that supplied text without an explicit start message.
     */
    void ObserveText() noexcept {
        state_ = State::TRACKING;
    }

    /**
     * @brief Discard the old composition stream when its logical or native editor loses focus.
     */
    void RetireEditor() noexcept {
        ++generation_;
        if (state_ == State::TRACKING) {
            state_ = State::RETIRED;
        }
    }

    /**
     * @brief Allow a new IME key to produce text even if it has no composition start message.
     */
    void OnImeKey() noexcept {
        if (state_ == State::RETIRED) {
            state_ = State::IDLE;
        }
    }

    /**
     * @brief Check whether composition updates can be delivered to the focused editor.
     * @return True when IMM can send text to this editor.
     */
    [[nodiscard]] bool AcceptsText() const noexcept {
        return state_ != State::RETIRED;
    }

    /**
     * @brief Identify the current composition stream across reentrant editing callbacks.
     * @return Generation to compare after a native call or application callback.
     */
    [[nodiscard]] std::uint64_t GetGeneration() const noexcept {
        return generation_;
    }

private:

    /**
     * @brief Ownership of composition messages in the current editor.
     */
    enum class State {
        /**
         * @brief The editor can accept an initial or unbracketed IMM update.
         */
        IDLE,

        /**
         * @brief IMM has started composing or supplied data for the current editor.
         */
        TRACKING,

        /**
         * @brief A previous editor's messages may still be pending.
         */
        RETIRED,
    };

    /**
     * @brief Current ownership of composition messages.
     */
    State state_ = State::IDLE;

    /**
     * @brief Incremented when the editor changes or IMM explicitly starts another stream.
     */
    std::uint64_t generation_ = 0;
};

}

#endif
