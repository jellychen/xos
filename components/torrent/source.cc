/**
 * @file source.cc
 * @brief Implements owning BitTorrent source values.
 */

#include "source.h"

#include <utility>

namespace XOS::Torrent {

/**
 * @brief Moves a selected source into storage.
 * @param value Owned path or URI.
 */
Source::Source(std::variant<std::filesystem::path, std::string>&& value)
    : value_(std::move(value)) {
}

/**
 * @brief Copies a path for the background metadata reader.
 * @param path Local metadata file.
 * @return The torrent source.
 */
Source Source::FromFile(const std::filesystem::path& path) {
    return Source(path);
}

/**
 * @brief Copies a URI for the background metadata reader.
 * @param uri Magnet link.
 * @return The torrent source.
 */
Source Source::FromMagnet(std::string_view uri) {
    return Source(std::string(uri));
}

}
