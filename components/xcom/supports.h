/**
 * @file supports.h
 * @brief Describes the canonical interface used to identify every component object.
 */

#ifndef XOS_XCOM_SUPPORTS_H
#define XOS_XCOM_SUPPORTS_H

#include "id.h"
#include "interface.h"

namespace XOS::Xcom {

/**
 * @brief Names the canonical identity interface exposed by every component.
 */
struct Supports {
    /**
     * @brief Table type for the interface's three lifetime and identity operations.
     */
    using VTable = XcomInterfaceOps;

    /**
     * @brief Stable interface ID shared by native C and C++ consumers.
     */
    static constexpr Id id_ = XCOM_SUPPORTS_ID_INIT;
};

}  // namespace XOS::Xcom

#endif  // XOS_XCOM_SUPPORTS_H
