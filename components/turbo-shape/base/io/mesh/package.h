/**
 * @file package.h
 * @brief Local 3MF package operations with no archive extraction to disk.
 */

#ifndef TS_BASE_IO_MESH_PACKAGE_H
#define TS_BASE_IO_MESH_PACKAGE_H

#include "codec.h"

namespace XOS::TS::Detail::Model {

/**
 * @brief Reads a single model part using its central directory size and CRC.
 * @param bytes Complete in-memory ZIP file.
 * @param limit Maximum uncompressed part size.
 * @return Uncompressed model XML.
 */
[[nodiscard]] std::string Unpack(Text bytes, size_t limit);

/**
 * @brief Encodes the model and the required content type and start-part relationships.
 * @param model Complete model XML.
 * @param bytes Destination package.
 */
void Pack(Text model, std::string& bytes);

}

#endif
