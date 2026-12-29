/**
 * @file maker.h
 * @brief Declares the native compact project editor and package generator.
 */

#ifndef XOS_SETUPMAN_WINDOWS_MAKER_H
#define XOS_SETUPMAN_WINDOWS_MAKER_H

#include "../paths.h"

namespace XOS::SetupMan::Detail {

/**
 * @brief Open a visual project, with all platforms optional until generation.
 * @param wizard Windows installer template beside SetupMan.
 * @return Zero after normal window closure or one after initialization failure.
 */
int ShowMaker(const fs::path& wizard);

}

#endif
