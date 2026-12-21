/**
 * @file file-access.cc
 * @brief Replaces a single destination only after writing and closing a complete document.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "codec.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdint>

namespace XOS::TS::Solid {

namespace {
using Path = std::filesystem::path;
}

/**
 * @brief Selects an output encoding without guessing from the source data.
 * @param path Destination with a conventional suffix.
 * @return Explicit format or AUTO for unknown file types.
 */
GeometryFormat Detail::Format(const Path& path) {
    auto extension = path.extension().string();
    for (auto& letter : extension) {
        if (letter >= 'A' && letter <= 'Z') {
            letter = char(letter - 'A' + 'a');
        }
    }
    if (extension == ".obj") {
        return GeometryFormat::OBJ;
    }
    if (extension == ".stl") {
        return GeometryFormat::STL;
    }
    if (extension == ".3mf") {
        return GeometryFormat::THREE_MF;
    }
    if (extension == ".glb") {
        return GeometryFormat::GLB;
    }
    if (extension == ".gltf") {
        return GeometryFormat::GLTF;
    }
    if (extension == ".step" || extension == ".stp") {
        return GeometryFormat::STEP;
    }
    if (extension == ".igs" || extension == ".iges") {
        return GeometryFormat::IGES;
    }
    if (extension == ".ply") {
        return GeometryFormat::PLY;
    }
    if (extension == ".pcd") {
        return GeometryFormat::PCD;
    }
    if (extension == ".xyz") {
        return GeometryFormat::XYZ;
    }
    if (extension == ".asc") {
        return GeometryFormat::ASC;
    }
    if (extension == ".pts") {
        return GeometryFormat::PTS;
    }
    if (extension == ".dxf") {
        return GeometryFormat::DXF;
    }
    return GeometryFormat::AUTO;
}

namespace {
/**
 * @brief Creates an exclusive sibling without truncating a preexisting file.
 * @param path Candidate temporary file.
 * @return Owned binary stream, null if unavailable.
 */
std::FILE* Create(const Path& path) noexcept {
#ifdef _WIN32
    return _wfopen(path.c_str(), L"wbx");
#else
    return std::fopen(path.c_str(), "wbx");
#endif
}
}

/**
 * @brief Encodes and publishes one file with a same-directory rename.
 * @param data Input geometry to serialize.
 * @param path Exact destination filename.
 * @param format Explicit encoding or AUTO for a suffix-based choice.
 * @return False for unsupported geometry, incomplete output or a failed replacement.
 */
bool SaveGeometryFile(const Geometry& data, const Path& path, GeometryFormat format) {
    if (!path.has_filename() || path.native().find(Path::value_type{}) != Path::string_type::npos) {
        return false;
    }
    if (format == GeometryFormat::AUTO) {
        format = Detail::Format(path);
        if (format == GeometryFormat::AUTO) {
            return false;
        }
    }
    std::string bytes;
    if (!SaveGeometry(data, format, bytes)) {
        return false;
    }

    return Detail::Publish(bytes, path);
}

/**
 * @brief Writes an immutable solid through the common atomic publication path.
 * @param body Source solid.
 * @param path File destination.
 * @param format Requested encoding or suffix-based detection.
 * @return True only when the complete file has been installed.
 */
bool SaveGeometryFile(const Body& body, const Path& path, GeometryFormat format) {
    if (format == GeometryFormat::AUTO) {
        format = Detail::Format(path);
    }
    std::string bytes;
    return format == GeometryFormat::STEP && SaveGeometry(body, format, bytes) &&
           Detail::Publish(bytes, path);
}

/**
 * @brief Publishes validated bytes with an exclusive temporary name.
 * @param bytes Fully encoded document.
 * @param path Single output file.
 * @return True after closing and renaming a complete file.
 */
bool Detail::Publish(std::string_view bytes, const Path& path) {
    if (bytes.empty() || bytes.size() > kMaxBytes || !path.has_filename() ||
        path.native().find(Path::value_type{}) != Path::string_type::npos) {
        return false;
    }

    /*
     * Exclusive creation protects against cross-process collisions. A
     * short write or failed close must never replace the previous model.
     */
    static std::atomic<std::uint64_t> sequence{0};
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    Path       temporary;
    std::FILE* file = nullptr;
    for (unsigned attempt = 0; attempt < 8 && !file; ++attempt) {
        const auto id = sequence.fetch_add(1, std::memory_order_relaxed);
        temporary     = path;
        temporary += ".tmp-" + std::to_string(now) + "-" + std::to_string(id);
        file = Create(temporary);
    }
    if (!file) {
        return false;
    }
    const auto      written = std::fwrite(bytes.data(), 1, bytes.size(), file);
    const auto      closed  = std::fclose(file);
    std::error_code error;
    if (!closed && written == bytes.size()) {
        std::filesystem::rename(temporary, path, error);
        if (!error) {
            return true;
        }
    }
    std::filesystem::remove(temporary, error);
    return false;
}

}
