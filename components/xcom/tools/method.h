/**
 * @file method.h
 * @brief Describes one method in the ordered native interface layout.
 */

#ifndef XOS_XCOM_TOOLS_METHOD_H
#define XOS_XCOM_TOOLS_METHOD_H

#include "parameter.h"

#include <vector>

namespace XOS::Xcom::Tools {

/**
 * @brief Owns the validated names and ABI signature of a native method.
 */
struct Method {
    /**
     * @brief Name of the generated C++ method.
     */
    std::string name_;

    /**
     * @brief Function pointer field in the ABI table.
     */
    std::string field_;

    /**
     * @brief ABI-compatible C return type.
     */
    std::string result_;

    /**
     * @brief Parameters in their declared ABI order.
     */
    std::vector<Parameter> parameters_;
};

}  // namespace XOS::Xcom::Tools

#endif  // XOS_XCOM_TOOLS_METHOD_H
