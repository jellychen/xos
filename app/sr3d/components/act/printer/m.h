/**
 * @file m.h
 * @brief Store local state for the printer window.
 */

#ifndef APP_SR3D_COMPONENTS_ACT_PRINTER_M_H
#define APP_SR3D_COMPONENTS_ACT_PRINTER_M_H

#include <charconv>
#include <string>

namespace XOS::Sr3d::Detail {

/**
 * @brief An independent snapshot retained only while this window is open.
 */
struct PrinterModel {
    /**
     * @brief Documentation address for the offline preview.
     */
    std::string address_ = "192.0.2.24";
    /**
     * @brief Port text validated on submission.
     */
    std::string port_ = "8080";
    /**
     * @brief Address or port is incomplete.
     */
    bool invalid_ = false;

    /** @brief Accept a single address, preserving IPv6 punctuation and local host names. */
    [[nodiscard]] bool HasAddress() const noexcept {
        return !address_.empty() && address_.find_first_of(" \t\r\n\v\f") == std::string::npos;
    }

    /** @brief Require a complete decimal port number in the usable range. */
    [[nodiscard]] bool HasPort() const noexcept {
        unsigned   value = 0;
        const auto end   = port_.data() + port_.size();
        const auto parsed = std::from_chars(port_.data(), end, value);
        return parsed.ec == std::errc{} && parsed.ptr == end && value > 0 && value <= 65535;
    }
};

}

#endif
