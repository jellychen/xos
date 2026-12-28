/**
 * @file geometry.cc
 * @brief Dispatches bounded file and memory transfers for complete geometry documents.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "geometry.h"
#include "scan.h"

#include "solid/runtime/work-scope.h"

#include <fstream>
#include <string>

namespace XOS::TS::Solid {

namespace {
/**
 * @brief Discards all candidate geometry on failure.
 * @param status Diagnostic to return.
 * @param format Selected decoder, if known.
 * @return Empty result with status.
 */
Geometry Failure(ReadStatus status, GeometryFormat format) {
    Geometry error;
    error.status_ = status;
    error.format_ = format;
    return error;
}
}

/**
 * @brief Detects geometry encodings and enforces all-or-nothing decoder results.
 * @param bytes Borrowed source bytes.
 * @param format Optional explicit format.
 * @return Owned result or error.
 */
Geometry LoadGeometry(std::string_view bytes, GeometryFormat format) {
    if (bytes.size() > Detail::kMaxBytes) {
        return Failure(ReadStatus::LIMIT, format);
    }
    /*
     * A binary STL permits arbitrary header bytes, including a UTF-8 mark.
     * Check the record count before stripping the mark from text documents.
     */
    if (bytes.starts_with("\xef\xbb\xbf") &&
        !((format == GeometryFormat::AUTO || format == GeometryFormat::STL) &&
          Detail::DetectMesh(bytes) == GeometryFormat::STL)) {
        bytes.remove_prefix(3);
    }
    if (format == GeometryFormat::AUTO) {
        format = Detail::DetectMesh(bytes);
    }
    if (format == GeometryFormat::AUTO && bytes.size() >= 80 && bytes[72] == 'S' &&
        Detail::Trim(bytes.substr(73, 7)) == "1") {
        format = GeometryFormat::IGES;
    }
    if (bytes.empty()) {
        return Failure(ReadStatus::EMPTY, format);
    }
    if (format == GeometryFormat::AUTO) {
        auto text  = bytes;
        auto first = Detail::Line(text);
        while (first.empty() && !text.empty()) {
            first = Detail::Line(text);
        }
        if (first.starts_with("ISO-10303-21")) {
            format = GeometryFormat::STEP;
        } else if (
            (first == "0" && Detail::Line(text) == "SECTION") ||
            (first == "999" && !text.empty() && Detail::Trim(text).find("SECTION") != text.npos)) {
            format = GeometryFormat::DXF;
        } else {
            format = Detail::DetectScan(bytes);
        }
    }
    if (format == GeometryFormat::DXF || format == GeometryFormat::STEP) {
        bytes = Detail::Trim(bytes);
    }
    if (!Detail::MeshEncoding(format) && format != GeometryFormat::PLY &&
        format != GeometryFormat::PCD && bytes.find('\0') != bytes.npos) {
        return Failure(ReadStatus::UNSUPPORTED, format);
    }
    Geometry candidate;
    candidate.format_ = format;
    if (Detail::MeshEncoding(format)) {
        candidate.status_ = Detail::ReadMesh(bytes, candidate);
    } else if (format == GeometryFormat::STEP) {
        candidate.status_ = Detail::ReadStep(bytes, candidate);
    } else if (format == GeometryFormat::IGES) {
        candidate.status_ = Detail::ReadIges(bytes, candidate);
    } else if (format == GeometryFormat::DXF) {
        candidate.status_ = Detail::ReadDxf(bytes, candidate);
    } else {
        candidate.status_ = Detail::ReadScan(bytes, candidate);
    }
    if (!candidate) {
        return Failure(candidate.status_, format);
    }
    if (candidate.curves_.empty() && candidate.surfaces_.empty() && candidate.cloud_.Empty() &&
        candidate.mesh_.Empty() && candidate.bodies_.empty() &&
        candidate.circular_sheets_.empty()) {
        return Failure(ReadStatus::EMPTY, format);
    }
    return candidate;
}

/**
 * @brief Reads the size before allocating and rejects a short read.
 * @param path Source location.
 * @param format Optional explicit format.
 * @return Geometry or diagnostic.
 */
Geometry LoadGeometryFile(const std::filesystem::path& path, GeometryFormat format) {
    if (!path.has_filename() || path.native().find(std::filesystem::path::value_type{}) !=
                                    std::filesystem::path::string_type::npos) {
        return Failure(ReadStatus::FILE_ERROR, format);
    }
    std::ifstream input(path, std::ios::in | std::ios::binary | std::ios::ate);
    if (!input) {
        return Failure(ReadStatus::FILE_ERROR, format);
    }
    const std::streamoff size = input.tellg();
    if (size < 0) {
        return Failure(ReadStatus::FILE_ERROR, format);
    }
    if (size > std::streamoff(Detail::kMaxBytes)) {
        return Failure(ReadStatus::LIMIT, format);
    }
    if ((format == GeometryFormat::STEP ||
         (format == GeometryFormat::AUTO && Detail::Format(path) == GeometryFormat::STEP)) &&
        WorkScope::Cancelled()) {
        return Failure(ReadStatus::CANCELLED, GeometryFormat::STEP);
    }
    std::string bytes(std::size_t(size), '\0');
    if (!input.seekg(0) || !input.read(bytes.data(), size) ||
        input.peek() != std::char_traits<char>::eof()) {
        return Failure(ReadStatus::FILE_ERROR, format);
    }
    if (format == GeometryFormat::AUTO) {
        format = Detail::Format(path);
    }
    return LoadGeometry(bytes, format);
}

/**
 * @brief Emits a complete document in a private buffer before swapping it into place.
 * @param data Source geometry.
 * @param format Output encoding, or AUTO for the detected source format.
 * @param output Destination kept unchanged on failure.
 * @return True when every shape was serialized.
 */
bool SaveGeometry(const Geometry& data, GeometryFormat format, std::string& output) {
    if (format == GeometryFormat::AUTO) {
        format = data.format_;
    }
    const auto* assembly = data.assembly_.parts_.empty() ? nullptr : &data.assembly_;
    if (assembly || !data.bodies_.empty() || !data.circular_sheets_.empty()) {
        return format == GeometryFormat::STEP && data.mesh_.Empty() && data.cloud_.Empty() &&
               Detail::WriteStepBodies(
                   data.bodies_,
                   output,
                   data.circular_sheets_,
                   assembly,
                   data.curves_.empty() && data.surfaces_.empty() ? nullptr : &data);
    }
    if (!data.mesh_.Empty()) {
        return data.curves_.empty() && data.surfaces_.empty() && data.cloud_.Empty() &&
               Detail::WriteMesh(data.mesh_, format, output);
    }
    if (!data.cloud_.Empty()) {
        return data.curves_.empty() && data.surfaces_.empty() &&
               Detail::WriteScan(data.cloud_, format, output);
    }
    if (data.curves_.empty() && data.surfaces_.empty()) {
        return false;
    }
    if (format == GeometryFormat::IGES) {
        return Detail::WriteIges(data, output);
    }
    if (format == GeometryFormat::STEP) {
        return Detail::WriteStep(data, output);
    }
    return format == GeometryFormat::DXF && Detail::WriteDxf(data, output);
}

/**
 * @brief Serializes one closed planar solid directly into memory.
 * @param body Immutable solid.
 * @param format Requested STEP encoding or AUTO.
 * @param output Destination preserved on failure.
 * @return True after writing the complete model.
 */
bool SaveGeometry(const Body& body, GeometryFormat format, std::string& output) {
    return (format == GeometryFormat::STEP || format == GeometryFormat::AUTO) &&
           Detail::WriteStepBodies(std::span(&body, 1), output);
}

}
