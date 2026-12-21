/**
 * @file io.cc
 * @brief Validates codec boundaries and publishes complete files and memory buffers.
 */

#include "io.h"

#include "codec.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>

namespace XOS::TS {

namespace {

using namespace Detail::Model;

/**
 * @brief Maps the shared subset without changing public Soup format values.
 * @param format Explicit format after detection.
 * @return Corresponding mesh encoding.
 * @throws std::invalid_argument For a format handled only by Soup.
 */
Encoding SharedFormat(SoupFormat format) {
    switch (format) {
    case SoupFormat::OBJ:       return Encoding::OBJ;
    case SoupFormat::OFF:       return Encoding::OFF;
    case SoupFormat::STL:       return Encoding::STL;
    case SoupFormat::STL_ASCII: return Encoding::STL_ASCII;
    case SoupFormat::GLTF:      return Encoding::GLTF;
    case SoupFormat::GLB:       return Encoding::GLB;
    case SoupFormat::THREE_MF:  return Encoding::THREE_MF;
    case SoupFormat::AMF:       return Encoding::AMF;
    default:                    throw std::invalid_argument("Unknown shared mesh encoding");
    }
}

/**
 * @brief Borrows mesh buffers for one write, including optional nonpacked face offsets.
 * @param soup Validated input with immutable buffers during the call.
 * @return Views valid until the soup changes.
 */
MeshView Borrow(const Soup& soup) {
    return {
        soup.Vertices().View(),
        soup.VerticesNormal().View(),
        soup.VerticesColor().View(),
        soup.FacesVerticesUv().View(),
        soup.VerticesUv().View(),
        soup.FacesVerticesCount().View(),
        soup.FacesIndices().View(),
        soup.LooseEdgesIndices().View(),
        soup.FacesVerticesStart().View()};
}

/**
 * @brief Maps common local file extensions without changing the caller's path.
 * @param file Input or output filename.
 * @return Known codec or automatic detection.
 */
SoupFormat Extension(const std::filesystem::path& file) {
    auto name = file.extension().string();
    for (auto& c : name) {
        if (c >= 'A' && c <= 'Z') {
            c += 'a' - 'A';
        }
    }
    constexpr std::pair<Text, SoupFormat> kTypes[] = {
        { ".obj",      SoupFormat::OBJ},
        { ".stl",      SoupFormat::STL},
        { ".srl",      SoupFormat::STL},
        { ".ply",      SoupFormat::PLY},
        { ".off",      SoupFormat::OFF},
        { ".glb",      SoupFormat::GLB},
        {".gltf",     SoupFormat::GLTF},
        { ".3mf", SoupFormat::THREE_MF},
        { ".amf",      SoupFormat::AMF},
        {".step",     SoupFormat::STEP},
        { ".stp",     SoupFormat::STEP},
        {".vrml",     SoupFormat::VRML},
        { ".wrl",     SoupFormat::VRML},
        { ".x3d",      SoupFormat::X3D},
        { ".vtk",      SoupFormat::VTK}
    };
    for (const auto& [suffix, type] : kTypes) {
        if (suffix == name) {
            return type;
        }
    }
    return SoupFormat::AUTO;
}

/**
 * @brief Recognizes binary signatures before attempting text heuristics.
 * @param bytes Complete input.
 * @return Most specific known family or the checked OBJ parser.
 */
SoupFormat Detect(Text bytes) {
    if (bytes.starts_with("glTF")) {
        return SoupFormat::GLB;
    }
    if (bytes.starts_with("PK\x03\x04")) {
        return SoupFormat::THREE_MF;
    }
    if (bytes.size() >= 84 && 84ull + 50ull * Read<uint32_t>(bytes, 80) == bytes.size()) {
        return SoupFormat::STL;
    }
    if (bytes.starts_with("# vtk DataFile")) {
        return SoupFormat::VTK;
    }
    const auto first = Word(bytes);
    if (first == "#VRML" || first == "#X3D") {
        return SoupFormat::VRML;
    }
    if (first == "solid") {
        return SoupFormat::STL;
    }
    if (first == "OFF") {
        return SoupFormat::OFF;
    }
    if (first == "ply") {
        return SoupFormat::PLY;
    }
    if (first.starts_with("ISO-10303-21")) {
        return SoupFormat::STEP;
    }
    if (first.starts_with('{')) {
        return SoupFormat::GLTF;
    }
    if (first.starts_with('<')) {
        if (first.starts_with("<X3D") || bytes.find("<X3D") != Text::npos) {
            return SoupFormat::X3D;
        }
        return SoupFormat::AMF;
    }
    return SoupFormat::OBJ;
}

/**
 * @brief Stages bytes in an exclusively created sibling file and cleans up on failure.
 * @param file Final path.
 * @param bytes Successfully encoded output.
 */
void Publish(const std::filesystem::path& file, Text bytes) {
    static std::atomic<uint64_t> serial{0};
    auto                         temporary = file;
    temporary += ".tmp-" + Decimal(std::chrono::steady_clock::now().time_since_epoch().count()) +
                 "-" + Decimal(serial++);
    auto* stream = std::fopen(temporary.string().c_str(), "wbx");
    Check(stream != nullptr, "Cannot create temporary output file");
    const auto      written = std::fwrite(bytes.data(), 1, bytes.size(), stream);
    const auto      closed  = std::fclose(stream);
    std::error_code ec;
    if (written == bytes.size() && closed == 0) {
        std::filesystem::rename(temporary, file, ec);
        if (!ec) {
            return;
        }
    }
    std::filesystem::remove(temporary, ec);
    throw std::runtime_error("Could not publish complete mesh file");
}

}

/**
 * @brief Completes reference and channel checks before releasing the decoded model.
 * @return Independently owned soup.
 */
std::shared_ptr<Soup> Detail::Model::SoupGeometry::Finish() {
    Check(!points_.empty() && (!sizes_.empty() || !lines_.empty()), "No mesh geometry");
    Check(
        points_.size() <= max_elements_ && indices_.size() <= max_elements_ &&
            lines_.size() <= max_elements_,
        "Model exceeds element limit");
    auto       soup = std::make_shared<Soup>();
    const auto copy = [](auto& target, const auto& data) {
        if (!data.empty()) {
            target.Resize(data.size());
            std::copy(data.begin(), data.end(), target.Data());
        }
    };
    copy(soup->Vertices(), points_);
    copy(soup->FacesIndices(), indices_);
    copy(soup->FacesVerticesCount(), sizes_);
    copy(soup->LooseEdgesIndices(), lines_);
    copy(soup->VerticesNormal(), normals_);
    copy(soup->VerticesColor(), colors_);
    copy(soup->FacesVerticesUv(), uv_);
    Check(soup->Check(), "Invalid mesh channels or indices");
    soup->CalcFacesVerticesStart();
    return soup;
}

/**
 * @brief Dispatches an immutable buffer with a single failure boundary for all formats.
 * @param bytes Encoded input.
 * @param format Requested codec.
 * @param options Resource and precision policy.
 * @param error Optional diagnostic.
 * @return Owned geometry or null.
 */
std::shared_ptr<Soup>
SoupIO::Load(Text bytes, SoupFormat format, const SoupLoadOptions& options, std::string* error) {
    try {
        Check(
            !bytes.empty() && bytes.size() <= options.max_bytes_ &&
                options.max_elements_ <= UINT32_MAX,
            "Empty input or invalid resource limits");
        if (bytes.starts_with("\xef\xbb\xbf")) {
            bytes.remove_prefix(3);
        }
        if (format == SoupFormat::AUTO) {
            format = Detect(bytes);
        }
        SoupGeometry mesh{options};
        switch (format) {
        case SoupFormat::VRML:
        case SoupFormat::X3D:
        case SoupFormat::VTK:       LoadIndexed(bytes, format, mesh); break;
        case SoupFormat::OBJ:
        case SoupFormat::OFF:       LoadText(bytes, SharedFormat(format), mesh); break;
        case SoupFormat::STL:
        case SoupFormat::STL_ASCII: LoadStl(bytes, SharedFormat(format), mesh); break;
        case SoupFormat::PLY:       LoadPly(bytes, format, mesh); break;
        case SoupFormat::GLTF:
        case SoupFormat::GLB:       LoadGltf(bytes, SharedFormat(format), mesh); break;
        case SoupFormat::THREE_MF:
        case SoupFormat::AMF:       LoadManufacturing(bytes, SharedFormat(format), mesh); break;
        case SoupFormat::STEP:      LoadStep(bytes, format, mesh); break;
        default:                    throw std::invalid_argument("Unknown input format");
        }
        auto soup = mesh.Finish();
        if (error) {
            error->clear();
        }
        return soup;
    } catch (const std::exception& failure) {
        if (error) {
            *error = failure.what();
        }
        return {};
    }
}

/**
 * @brief Reinterprets byte storage as a non-owning binary string view.
 * @param bytes Source buffer.
 * @param format Input family.
 * @param options Decode limits.
 * @param error Optional message.
 * @return Owned geometry or null.
 */
std::shared_ptr<Soup> SoupIO::Load(
    std::span<const uint8_t> bytes,
    SoupFormat               format,
    const SoupLoadOptions&   options,
    std::string*             error) {
    return Load(
        Text(reinterpret_cast<const char*>(bytes.data()), bytes.size()), format, options, error);
}

/**
 * @brief Checks file length before allocating storage or reading any records.
 * @param file Input path.
 * @param options Import limits.
 * @param error Optional message.
 * @param format Optional codec override.
 * @return Owned model or null.
 */
std::shared_ptr<Soup> SoupIO::LoadFile(
    const std::filesystem::path& file,
    const SoupLoadOptions&       options,
    std::string*                 error,
    SoupFormat                   format) {
    try {
        std::ifstream        input(file, std::ios::binary | std::ios::ate);
        const std::streamoff size = input.tellg();
        Check(
            size > 0 && uint64_t(size) <= options.max_bytes_,
            "Unavailable, empty or oversized model file");
        std::string bytes(size, '\0');
        Check(bool(input.seekg(0).read(bytes.data(), size)), "Incomplete mesh file");
        return Load(bytes, format == SoupFormat::AUTO ? Extension(file) : format, options, error);
    } catch (const std::exception& failure) {
        if (error) {
            *error = failure.what();
        }
        return {};
    }
}

/**
 * @brief Routes triangle-only outputs through the checked kernel triangulator.
 * @param soup Borrowed input.
 * @param format Explicit destination format.
 * @param bytes Result buffer preserved on failure.
 * @param error Optional diagnostic.
 * @return True after an entire model was encoded.
 */
bool SoupIO::Save(const Soup& soup, SoupFormat format, std::string& bytes, std::string* error) {
    if (error == &bytes) {
        return false;
    }
    try {
        Check(
            soup.Check() && soup.VerticesCount() > 0 && soup.VerticesCount() <= UINT32_MAX &&
                (soup.FacesCount() || !soup.LooseEdgesIndices().Empty()),
            "Invalid soup");
        for (const auto& point : soup.Vertices().View()) {
            Check(
                std::isfinite(point.x) && std::isfinite(point.y) && std::isfinite(point.z),
                "Nonfinite vertex");
        }
        Check(
            format == SoupFormat::OBJ || soup.LooseEdgesIndices().Empty(),
            "Format cannot preserve loose edges");
        std::string output;
        if (format == SoupFormat::OBJ || format == SoupFormat::OFF) {
            SaveText(Borrow(soup), SharedFormat(format), {}, output);
        } else if (
            format == SoupFormat::VRML || format == SoupFormat::X3D || format == SoupFormat::VTK) {
            SaveIndexed(soup, format, output);
        } else if (format == SoupFormat::PLY) {
            SavePly(soup, format, {}, output);
        } else {
            Check(
                format != SoupFormat::AUTO && format != SoupFormat::STEP,
                "Unknown or read-only output format");
            SoupTrianglesIndicesContainer container;
            Check(
                SoupTriangulator::PerformReadOnly(
                    &soup, &container, true, TriangulationMode::CHECKED),
                "Cannot triangulate entire mesh");
            const Triangles indices(container.Indices().Data(), container.Indices().Count());
            Check(!indices.empty(), "Empty triangle stream");
            switch (format) {
            case SoupFormat::STL:
            case SoupFormat::STL_ASCII:
                SaveStl(Borrow(soup), SharedFormat(format), indices, output);
                break;
            case SoupFormat::GLB:
            case SoupFormat::GLTF:
                SaveGltf(Borrow(soup), SharedFormat(format), indices, output);
                break;
            case SoupFormat::AMF:
            case SoupFormat::THREE_MF:
                SaveManufacturing(Borrow(soup), SharedFormat(format), indices, output);
                break;
            default: throw std::invalid_argument("Unsupported output format");
            }
        }
        if (error) {
            error->clear();
        }
        bytes.swap(output);
        return true;
    } catch (const std::exception& failure) {
        if (error) {
            *error = failure.what();
        }
        return false;
    }
}

/**
 * @brief Forwards existing pointer-based calls to the extension-selected writer.
 * @param soup Optional mesh.
 * @param file Output path.
 * @return False if the source is absent or cannot be saved.
 */
bool SoupIO::SaveFile(const Soup* soup, const std::filesystem::path& file) {
    return soup && SaveFile(*soup, file);
}

/**
 * @brief Completes serialization before touching a destination on disk.
 * @param soup Source geometry.
 * @param file Destination path.
 * @param format Output family override.
 * @param error Optional diagnostic.
 * @return True only on a complete write.
 */
bool SoupIO::SaveFile(
    const Soup&                  soup,
    const std::filesystem::path& file,
    SoupFormat                   format,
    std::string*                 error) {
    try {
        std::string bytes;
        if (!Save(soup, format == SoupFormat::AUTO ? Extension(file) : format, bytes, error)) {
            return false;
        }
        Publish(file, bytes);
        return true;
    } catch (const std::exception& failure) {
        if (error) {
            *error = failure.what();
        }
        return false;
    }
}

}
