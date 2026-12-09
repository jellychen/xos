/**
 * @file error.cc
 * @brief Formats portable connection and protocol errors.
 */

#include "error.h"

#include <string>

namespace XOS::Comet {
namespace {

/**
 * @brief Supplies stable error identity and diagnostics for Comet itself.
 */
class ErrorCategory final : public std::error_category {
public:

    /**
     * @brief Name this error domain.
     * @return Static category name.
     */
    const char* name() const noexcept override {
        return "comet";
    }

    /**
     * @brief Format a connection failure.
     * @param value Portable error number.
     * @return Owned diagnostic text.
     */
    std::string message(int value) const override {
        switch (static_cast<Error>(value)) {
        case Error::PROTOCOL:          return "invalid Comet frame";
        case Error::AUTH_REJECTED:     return "authentication rejected";
        case Error::AUTH_TIMEOUT:      return "authentication deadline expired";
        case Error::HEARTBEAT_TIMEOUT: return "heartbeat deadline expired";
        case Error::CONNECT_TIMEOUT:   return "connection deadline expired";
        case Error::SESSION_REPLACED:  return "session replaced";
        case Error::PEER_CLOSED:       return "peer closed";
        case Error::WRONG_SHARD:       return "session belongs to another listener shard";
        }
        return "unknown Comet error";
    }
};

}  // namespace

/**
 * @brief Convert a portable failure to its stable category.
 * @param error Portable error value.
 * @return Error in the Comet category.
 */
std::error_code MakeError(Error error) noexcept {
    static const ErrorCategory kCategory;
    return {static_cast<int>(error), kCategory};
}

}  // namespace XOS::Comet
