/**
 * @file io.h
 * @brief Io for halfedge mesh.
 */

#ifndef TS_SURFACE_IO_IO_H
#define TS_SURFACE_IO_IO_H

#include "base/require.h"
#include "surface/types.h"
#include "surface/mesh.h"
#include "io-flags.h"

namespace XOS::TS::Surface {

/**
 * @brief IO for halfedge connectivity.
 */
class IO final {
public:

    /**
     * @brief Reads the requested data from the supplied source.
     * @param file Path of the file to process.
     * @return Shared ownership of the resulting mesh.
     */
    static std::shared_ptr<Mesh> Read(const std::filesystem::path& file);

    /**
     * @brief Writes the supplied data to the destination.
     * @param mesh Surface mesh borrowed for the operation.
     * @param file Path of the file to process.
     * @param flags Flags selecting the requested behavior.
     * @return True on success, false if the input or operation is invalid.
     */
    static bool
    Write(const Mesh* mesh, const std::filesystem::path& file, const IOFlags& flags = IOFlags());
};

}

#endif
