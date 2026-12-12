/**
 * @file status.h
 * @brief Converts native component status codes into readable diagnostics.
 */

#ifndef XOS_XCOM_STATUS_H
#define XOS_XCOM_STATUS_H

#include "abi.h"

namespace XOS::Xcom {

/**
 * @brief Read the symbolic name of an XCOM status.
 * @param status Result from an XCOM operation or component callback.
 * @return Process-lifetime name, including a fallback for custom or unrecognized results.
 */
[[nodiscard]] constexpr const char* StatusName(XComStatus status) noexcept {
    switch (status) {
    case XCOM_OK:                 return "XCOM_OK";
    case XCOM_INVALID_ARGUMENT:   return "XCOM_INVALID_ARGUMENT";
    case XCOM_NO_INTERFACE:       return "XCOM_NO_INTERFACE";
    case XCOM_NOT_FOUND:          return "XCOM_NOT_FOUND";
    case XCOM_ALREADY_REGISTERED: return "XCOM_ALREADY_REGISTERED";
    case XCOM_ABI_MISMATCH:       return "XCOM_ABI_MISMATCH";
    case XCOM_LOAD_FAILED:        return "XCOM_LOAD_FAILED";
    case XCOM_UNSUPPORTED:        return "XCOM_UNSUPPORTED";
    case XCOM_OUT_OF_MEMORY:      return "XCOM_OUT_OF_MEMORY";
    case XCOM_FACTORY_FAILED:     return "XCOM_FACTORY_FAILED";
    case XCOM_INVALID_COMPONENT:  return "XCOM_INVALID_COMPONENT";
    case XCOM_SERVICE_CYCLE:      return "XCOM_SERVICE_CYCLE";
    case XCOM_SHUTDOWN:           return "XCOM_SHUTDOWN";
    case XCOM_ENTRY_NOT_FOUND:    return "XCOM_ENTRY_NOT_FOUND";
    case XCOM_AMBIGUOUS_CLASS:    return "XCOM_AMBIGUOUS_CLASS";
    default:                      return "XCOM_UNKNOWN_STATUS";
    }
}

}  // namespace XOS::Xcom

#endif  // XOS_XCOM_STATUS_H
