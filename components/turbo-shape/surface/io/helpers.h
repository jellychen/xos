/**
 * @file helpers.h
 * @brief Helpers for halfedge mesh.
 */

#ifndef TS_SURFACE_IO_HELPERS_H
#define TS_SURFACE_IO_HELPERS_H

#include "base/require.h"
#include "surface/types.h"

namespace XOS::TS::Surface {

/**
 * @brief Reads the value.
 * @param in File used for this operation.
 * @param t Value used to initialize a new element.
 */
template <typename T>
void ReadValue(FILE* in, const T& t) {
    [[maybe_unused]] auto nItems = fread((char*)&t, 1, sizeof(t), in);
}

/**
 * @brief Writes the value.
 * @param out Destination for the computed values.
 * @param t Value used to initialize a new element.
 */
template <typename T>
void WriteValue(FILE* out, const T& t) {
    [[maybe_unused]] auto nItems = fwrite((char*)&t, 1, sizeof(t), out);
}

}

#endif
