/**
 * @file file-path.h
 * @brief Validates native paths before passing them to ONNX APIs.
 */

#ifndef XOS_ONNX_FILE_PATH_H
#define XOS_ONNX_FILE_PATH_H

#include <filesystem>
#include <stdexcept>

namespace XOS::Onnx::Detail {

/**
 * @brief Rejects paths that would be empty or truncated by a native API.
 * @param path Native filesystem path.
 * @throws std::invalid_argument If the path is empty or contains an embedded NUL.
 */
inline void ValidateFilePath(const std::filesystem::path& path) {
    if (path.empty() || path.native().find(std::filesystem::path::value_type{}) !=
                            std::filesystem::path::string_type::npos) {
        throw std::invalid_argument("ONNX file path is empty or contains a NUL");
    }
}

}

#endif
