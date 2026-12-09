/**
 * @file parameter.h
 * @brief Describes a validated native method parameter.
 */

#ifndef XOS_XCOM_TOOLS_PARAMETER_H
#define XOS_XCOM_TOOLS_PARAMETER_H

#include <string>

namespace XOS::Xcom::Tools {

/**
 * @brief Carries a parameter's C spelling and generated argument name.
 */
struct Parameter {
    /**
     * @brief ABI-compatible C type including any pointer qualifier.
     */
    std::string type_;

    /**
     * @brief Validated C and C++ identifier with the generated argument prefix.
     */
    std::string name_;
};

}  // namespace XOS::Xcom::Tools

#endif  // XOS_XCOM_TOOLS_PARAMETER_H
