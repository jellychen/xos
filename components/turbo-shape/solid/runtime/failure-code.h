/**
 * @file failure-code.h
 * @brief Owns the stable identity of a failed operation independently of its message.
 * @details C++20 adaptation of SolidCraft runtime and SolidCore sessions. See solid/NOTICE.
 */

#ifndef TS_SOLID_RUNTIME_FAILURE_CODE_H
#define TS_SOLID_RUNTIME_FAILURE_CODE_H

#include <cstdint>
#include <string>

namespace XOS::TS::Solid {

/**
 * @brief Failure identity safe to retain after the call and transfer to another thread.
 */
struct FailureCode {
    /**
     * @brief Public call name and stable numeric failure kind. Zero identifies a session refusal.
     */
    std::string   call_;
    std::uint16_t kind_{};

    /**
     * @brief Kernel operation or refusal name and original class, independent of the numeric kind.
     */
    std::string operation_, class_{"unclassed"};

    /**
     * @brief Compares the full identity including the class.
     * @param other Code to compare.
     * @return True when all four fields match.
     */
    [[nodiscard]] bool operator==(const FailureCode& other) const = default;
};

}

#endif
