/**
 * @file channel.h
 * @brief Synchronous control requests for a bound platform device.
 */

#ifndef MINIOS_COMPAT_DRIVER_CHANNEL_H
#define MINIOS_COMPAT_DRIVER_CHANNEL_H

#include "platform_device.h"

typedef int (*minios_command_fn)(void* state, u32 operation, u32 argument, u32* reply);

MINIOS_DRIVER_API int minios_set_command(struct platform_device* pdev, minios_command_fn callback);

/**
 * @brief Calls one bound instance at a serialized board control point.
 * @param name Registered driver name.
 * @param id Optional instance filter, null only when a unique binding is expected.
 * @param operation Device-defined opcode.
 * @param argument Single request word.
 * @param reply Output word written only on success.
 * @return Zero or negative errno.
 */
MINIOS_DRIVER_API int
minios_driver_call(const char* name, const int* id, u32 operation, u32 argument, u32* reply);

#endif
