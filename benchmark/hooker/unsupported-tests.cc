/**
 * @file unsupported-tests.cc
 * @brief Verifies the public contract when global observation is unavailable.
 */

#include <components/hooker/hooker.h>

#include <initializer_list>

/**
 * @brief Check both entry points without requiring an interactive display or input devices.
 * @return Zero when every valid request is refused before delivery and invalid input is rejected.
 */
int main() {
    using namespace XOS::Hooker;

    if (IsCurrentSystemSupported() != XOS::SystemSupport::UNSUPPORTED) {
        return 1;
    }

    /*
     * Device selection must not bypass the unavailable backend or invoke the caller's handler.
     */
    for (const auto devices : {Devices::KEYBOARD, Devices::MOUSE, Devices::KEYBOARD_AND_MOUSE}) {
        const Options options{.devices_ = devices};
        const auto    opened = Hook::Start(options);
        if (opened || opened.GetError().code_ != ErrorCode::UNSUPPORTED ||
            opened.GetError().message_.empty()) {
            return 2;
        }

        /*
         * Return immediately on unexpected delivery so a regression cannot keep the test running.
         */
        bool       called   = false;
        const auto listened = Hook::Listen(
            [&called](const Event&) {
                called = true;
                return false;
            },
            options);
        if (called || listened || listened.GetError().code_ != ErrorCode::UNSUPPORTED ||
            listened.GetError().message_ != opened.GetError().message_) {
            return 3;
        }
    }

    /*
     * Caller errors remain actionable even when this build cannot create a session.
     */
    const auto invalidQueue = Hook::Start({.queue_capacity_ = 0});
    const auto emptyHandler = Hook::Listen({});
    if (invalidQueue || invalidQueue.GetError().code_ != ErrorCode::INVALID_ARGUMENT ||
        emptyHandler || emptyHandler.GetError().code_ != ErrorCode::INVALID_ARGUMENT) {
        return 4;
    }
    return 0;
}
