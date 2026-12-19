/**
 * @file soup-io.cc
 * @brief Bridges in-memory byte sequences and local files to the native model codecs.
 */

#include "modules.h"

#include "soup/io/io.h"
#include "soup/soup.h"

#include <cmath>
#include <cstring>
#include <filesystem>
#include <span>
#include <string>

namespace XOS::TS::Scripter::Detail {

namespace {

/**
 * @brief Maps a Python format name to a supported kernel codec.
 * @param name Lowercase codec name or auto for detection.
 * @return Native file format identifier.
 * @throws std::invalid_argument When the supplied name has no codec.
 */
SoupFormat Format(std::string_view name) {
    constexpr std::pair<std::string_view, SoupFormat> kFormats[] = {
        {     "auto",      SoupFormat::AUTO},
        {      "obj",       SoupFormat::OBJ},
        {      "stl",       SoupFormat::STL},
        {"stl_ascii", SoupFormat::STL_ASCII},
        {      "ply",       SoupFormat::PLY},
        {      "off",       SoupFormat::OFF},
        {      "glb",       SoupFormat::GLB},
        {     "gltf",      SoupFormat::GLTF},
        {      "3mf",  SoupFormat::THREE_MF},
        {      "amf",       SoupFormat::AMF},
        {     "step",      SoupFormat::STEP},
        {     "vrml",      SoupFormat::VRML},
        {      "x3d",       SoupFormat::X3D},
        {      "vtk",       SoupFormat::VTK}
    };
    for (const auto& [key, format] : kFormats) {
        if (name == key) {
            return format;
        }
    }
    throw std::invalid_argument("unknown soup format");
}

/**
 * @brief Reads the format and STEP sampling limits shared by both import paths.
 * @param args Options following the path or byte string.
 * @return Codec identifier and owned load options.
 * @throws std::invalid_argument For invalid sampling tolerances or excessive options.
 */
std::pair<SoupFormat, SoupLoadOptions> Options(const Py::Arguments& args) {
    CheckArguments(args, {"format", "chord_tolerance", "angular_tolerance", "max_segments"});
    SoupLoadOptions options;
    options.chord_tolerance_   = args.GetOr(1, "chord_tolerance", options.chord_tolerance_);
    options.angular_tolerance_ = args.GetOr(2, "angular_tolerance", options.angular_tolerance_);
    options.max_segments_      = args.GetOr(3, "max_segments", options.max_segments_);
    if (!(options.chord_tolerance_ > 0 && std::isfinite(options.chord_tolerance_) &&
          options.angular_tolerance_ > 0 && std::isfinite(options.angular_tolerance_) &&
          options.max_segments_ > 0)) {
        throw std::invalid_argument("invalid STEP sampling parameters");
    }
    return {Format(args.GetOr<std::string>(0, "format", "auto")), options};
}

/**
 * @brief Rejects truncated paths before filesystem conversion.
 * @param name UTF-8 file name.
 * @return Local path using the platform character representation.
 * @throws std::invalid_argument For empty or embedded-null names.
 */
std::filesystem::path File(std::string_view name) {
    if (name.empty() || name.find('\0') != name.npos) {
        throw std::invalid_argument("invalid model path");
    }
    const auto    bytes = std::as_bytes(std::span(name));
    std::u8string utf8(bytes.size(), u8'\0');
    std::memcpy(utf8.data(), bytes.data(), bytes.size());
    return std::filesystem::path(utf8);
}

}

/**
 * @brief Binds checked buffer and file transfer while preserving embedded zero bytes.
 * @param module Python package receiving the bindings.
 * @param types Native classes registered in the same interpreter.
 * @throws std::exception If the interpreter rejects a binding.
 */
void BindSoupIo(const Py::Object& module, Types& types) {
    const auto& type = types.soup_;
    module
        .Bind(
            "loads",
            [type](std::span<const std::byte> bytes, const Py::Arguments& args) {
                const auto [format, options] = Options(args);
                std::string            error;
                const std::string_view data(
                    reinterpret_cast<const char*>(bytes.data()), bytes.size());
                auto mesh = SoupIO::Load(data, format, options, &error);
                return Wrap(type, std::move(mesh), error.c_str());
            })
        .Bind(
            "load",
            [type](std::string_view file, const Py::Arguments& args) {
                const auto [format, options] = Options(args);
                std::string error;
                auto        mesh = SoupIO::LoadFile(File(file), options, &error, format);
                return Wrap(type, std::move(mesh), error.c_str());
            })
        .Bind(
            "dumps",
            [](const Polygon& mesh, std::string_view format) {
                std::string bytes, error;
                if (!SoupIO::Save(*mesh, Format(format), bytes, &error)) {
                    throw std::runtime_error(error);
                }
                return Py::Object::From(std::as_bytes(std::span(bytes)));
            })
        .Bind("save", [](const Polygon& mesh, std::string_view file, const Py::Arguments& args) {
            CheckArguments(args, {"format"});
            const auto  format = Format(args.GetOr<std::string>(0, "format", "auto"));
            std::string error;
            if (!SoupIO::SaveFile(*mesh, File(file), format, &error)) {
                throw std::runtime_error(error);
            }
        });
}

}
