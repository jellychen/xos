/**
 * @file module.h
 * @brief Built-in driver metadata for the static MiniOS image.
 */

#ifndef MINIOS_COMPAT_DRIVER_MODULE_H
#define MINIOS_COMPAT_DRIVER_MODULE_H

#include "types.h"
#define THIS_MODULE NULL
#define MODULE_LICENSE(value)
#define MODULE_AUTHOR(value)
#define MODULE_DESCRIPTION(value)
#define MODULE_DEVICE_TABLE(type, table)
#define MODULE_ALIAS(value)
#define ARRAY_SIZE(values) (sizeof(values) / sizeof((values)[0]))

#endif
