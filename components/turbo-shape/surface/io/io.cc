/**
 * @file io.cc
 * @brief Io for halfedge mesh.
 */

#include "io.h"

#include "io-format-obj.h"

namespace XOS::TS::Surface {

/**
 * @brief Reads the requested data from the supplied source.
 * @param file Path of the file to process.
 * @return Shared ownership of the resulting mesh.
 * @throws IOException Could not find reader for.
 */
std::shared_ptr<Mesh> IO::Read(const std::filesystem::path& file) {
    auto ext = file.extension().string();

    /*
     * Transform the extension to lowercase.
     */
    std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);

    if (".obj" == ext) {
        auto mesh = std::make_shared<Mesh>();

        /*
         * Call the obj reader.
         */
        ObjReader(*mesh.get(), file);

        return mesh;
    }

    /*
     * Throw an exception if the extension is not.obj.
     */
    throw IOException("Could not find reader for " + file.string());
}

/**
 * @brief Writes the supplied data to the destination.
 * @param mesh Surface mesh borrowed for the operation.
 * @param file Path of the file to process.
 * @param flags Flags selecting the requested behavior.
 * @return True on success, false if the input or operation is invalid.
 * @throws IOException Could not find writer for.
 */
bool IO::Write(const Mesh* mesh, const std::filesystem::path& file, const IOFlags& flags) {
    if (!mesh) {
        return false;
    }

    auto ext = file.extension().string();

    /*
     * Convert the extension to lowercase.
     */
    std::transform(ext.begin(), ext.end(), ext.begin(), tolower);

    if (".obj" == ext) {
        /*
         * Call the obj writer.
         */
        ObjWriter(*mesh, file, flags);

        return true;
    }

    /*
     * Throw an exception if the extension is not.obj.
     */
    throw IOException("Could not find writer for " + file.string());
}

}
