/**
 * @file of.h
 * @brief Minimal board-supplied OF identity.
 */

#ifndef MINIOS_COMPAT_DRIVER_OF_H
#define MINIOS_COMPAT_DRIVER_OF_H

#include "mod_devicetable.h"

/**
 * @brief Device identity provided by trusted platform enumeration.
 */
struct device_node {
    /**
     * @brief One stable compatible string.
     */
    const char* compatible;
};

#define of_match_ptr(table) (table)

#endif
