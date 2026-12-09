/**
 * @file class-info.h
 * @brief Exposes copied class metadata for plugin inspection and discovery.
 */

#ifndef XOS_XCOM_CLASS_INFO_H
#define XOS_XCOM_CLASS_INFO_H

#include "id.h"

#include <string>
#include <vector>

namespace XOS::Xcom {

/**
 * @brief Owns a class ID and all aliases without retaining the defining native image.
 */
struct ClassInfo {
    /**
     * @brief Registered class UUID.
     */
    Id id_;

    /**
     * @brief Case-sensitive aliases in descriptor order.
     */
    std::vector<std::string> contracts_;
};

}  // namespace XOS::Xcom

#endif  // XOS_XCOM_CLASS_INFO_H
