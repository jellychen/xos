/**
 * @file issuer.h
 * @brief Defines the trusted distribution key separately from editable checkout links.
 */

#ifndef APP_POCKET_FOLDER_BIZ_LICENSE_ISSUER_H
#define APP_POCKET_FOLDER_BIZ_LICENSE_ISSUER_H

#include <string_view>

namespace XOS::PocketFolder {

/**
 * @brief Release builds supply the issuer's SPKI public PEM, never a private key.
 */
inline constexpr std::string_view kIssuer = "";

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_BIZ_LICENSE_ISSUER_H
