/**
 * @file error.h
 * @brief Declares codec errors with machine-readable status codes.
 */

#ifndef NXR_COMPONENTS_ZLIB_ERROR_H
#define NXR_COMPONENTS_ZLIB_ERROR_H

#include <stdexcept>
#include <string>
#include <string_view>

namespace XOS::Zlib {

/**
 * @brief Reports a native codec failure or an unexpected end of a stream.
 */
class Error final : public std::runtime_error {
public:

    /**
     * @brief Capture a codec failure and its diagnostic.
     * @param status Native numeric status, or zero for an error raised by the stream.
     * @param code Symbolic status name copied by the exception.
     * @param message Diagnostic copied by the exception.
     */
    Error(int status, std::string_view code, const char* message);

    /**
     * @brief Return the native numeric status.
     * @return Codec status, or zero for an error raised by the stream.
     */
    [[nodiscard]] int Status() const noexcept;

    /**
     * @brief Return a stable symbolic code.
     * @return Symbolic name borrowed from this exception.
     */
    [[nodiscard]] std::string_view Code() const noexcept;

private:

    /**
     * @brief The numeric status and corresponding symbolic code.
     */
    int         status_;
    std::string code_;
};

}  // namespace XOS::Zlib

#endif
