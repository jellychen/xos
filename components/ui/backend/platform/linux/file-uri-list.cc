/**
 * @file file-uri-list.cc
 * @brief Validates and decodes local file URI lists for native drops.
 */

#include "file-uri-list.h"

#include <charconv>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Decode one filesystem path without interpreting or opening it.
 * @param uri One file URI, without its line ending.
 * @return Absolute path bytes, or an empty string for unsupported syntax.
 */
std::string DecodeFileUri(std::string_view uri) {
    if (!uri.starts_with("file://")) {
        return {};
    }
    uri.remove_prefix(7);
    const auto slash = uri.find('/');
    if (slash == std::string_view::npos || (slash != 0 && uri.substr(0, slash) != "localhost")) {
        return {};
    }
    uri.remove_prefix(slash);
    if (uri.starts_with("//") || uri.find_first_of("?#") != std::string_view::npos) {
        return {};
    }
    std::string path;
    path.reserve(uri.size());
    while (!uri.empty()) {
        char next = uri.front();
        uri.remove_prefix(1);
        if (next == '%') {
            if (uri.size() < 2) {
                return {};
            }
            unsigned   byte   = 0;
            const auto parsed = std::from_chars(uri.data(), uri.data() + 2, byte, 16);
            if (parsed.ec != std::errc{} || parsed.ptr != uri.data() + 2 || byte == 0) {
                return {};
            }
            next = static_cast<char>(byte);
            uri.remove_prefix(2);
        }
        if (next == '\0') {
            return {};
        }
        path.push_back(next);
    }
    return path;
}

}

/**
 * @brief Preserve the byte encoding and relative order of accepted local files.
 * @param list MIME payload in text/uri-list format.
 * @return Owned filesystem paths.
 */
std::vector<std::filesystem::path> ParseFileUriList(std::string_view list) {
    std::vector<std::filesystem::path> paths;
    while (!list.empty()) {
        const auto end  = list.find('\n');
        auto       line = list.substr(0, end);
        if (line.ends_with('\r')) {
            line.remove_suffix(1);
        }
        if (auto path = DecodeFileUri(line); !path.empty()) {
            paths.emplace_back(std::move(path));
        }
        if (end == std::string_view::npos) {
            break;
        }
        list.remove_prefix(end + 1);
    }
    return paths;
}

}
