/**
 * @file tool-files.cc
 * @brief Provides portable text loading and UTF-8 path diagnostics.
 */

#include "tool-files.h"

#include "common/uuid/uuid.h"

#include <fstream>
#include <iterator>
#include <stdexcept>

namespace XOS::Xcom::Tools {

/**
 * @brief Preserve the path's UTF-8 spelling when formatting diagnostic text.
 * @param path Native filesystem path.
 * @return UTF-8 path bytes.
 */
std::string PathText(const std::filesystem::path& path) {
    const auto text = path.u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

/**
 * @brief Read a whole file through its binary stream buffer.
 * @param path Native file path.
 * @return Owned file contents.
 * @throws std::runtime_error If opening the file fails.
 */
std::string ReadText(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("cannot read " + PathText(path));
    }
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

/**
 * @brief Close and check each staged file before publishing it.
 * @param path Destination reserved by the caller.
 * @param contents Borrowed UTF-8 output.
 * @throws std::runtime_error If writing the staging file fails.
 */
void WriteText(const std::filesystem::path& path, std::string_view contents) {
    std::ofstream output(path, std::ios::binary);
    output << contents;
    output.close();
    if (!output) {
        throw std::runtime_error("cannot write " + PathText(path));
    }
}

/**
 * @brief Get a unique identifier for a new declaration or private staging directory.
 * @return Version-four UUID in canonical text form.
 * @throws std::system_error If native entropy is unavailable.
 */
std::string NewUuid() {
    const auto generated = Common::UUID::GenerateRandomV4();
    if (!generated) {
        throw std::system_error(generated.GetError(), "cannot generate a UUID");
    }
    return generated.GetValue().AsLowercaseString();
}

}  // namespace XOS::Xcom::Tools
