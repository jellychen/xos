/**
 * @file file-icon.cc
 * @brief Maps display names to portable vector artwork.
 */

#include "file-icon.h"
#include "../shared/strings.h"
#include <string>
#include <algorithm>

namespace XOS::PocketFolder {

/**
 * @brief Select a file icon without probing or loading the file.
 * @param path Workspace-relative or absolute name.
 * @param missing True when a historical path is absent from the current workspace.
 * @return Asset relative to the resources directory.
 */
std::string_view FileIcon(std::string_view path, bool missing) {
    if (missing) {
        return "files/missing.svg";
    }
    const auto name = path.substr(path.rfind('/') + 1);
    const auto dot  = name.rfind('.');
    if (dot == name.npos || dot == 0 || dot + 1 == name.size()) {
        return "files/file.svg";
    }
    std::string ext(name.substr(dot + 1));
    std::transform(ext.begin(), ext.end(), ext.begin(), [](char c) {
        return static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
    });
    if (ext == "txt" || ext == "md" || ext == "markdown" || ext == "mdown" || ext == "mkd" ||
        ext == "rtf" || ext == "log" || ext == "epub" || ext == "doc" || ext == "docx" ||
        ext == "pages" || ext == "odt") {
        return "files/text.svg";
    }
    if (ext == "pdf") {
        return "files/pdf.svg";
    }
    if (ext == "csv" || ext == "xls" || ext == "xlsx" || ext == "numbers" || ext == "ods") {
        return "files/sheet.svg";
    }
    if (ext == "avif" || ext == "jpg" || ext == "jpeg" || ext == "png" || ext == "heif" ||
        ext == "heic" || ext == "bmp" || ext == "gif" || ext == "ico" || ext == "webp" ||
        ext == "svg" || ext == "tiff" || ext == "tif" || ext == "raw" || ext == "psd") {
        return "files/photo.svg";
    }
    if (ext == "mp4" || ext == "webm" || ext == "mov" || ext == "avi" || ext == "mkv" ||
        ext == "m4v" || ext == "mpg") {
        return "files/film.svg";
    }
    if (ext == "mp3" || ext == "flac" || ext == "m4a" || ext == "wav" || ext == "aac" ||
        ext == "aiff" || ext == "ogg") {
        return "files/audio.svg";
    }
    if (ext == "h" || ext == "c" || ext == "cc" || ext == "cpp" || ext == "hpp" || ext == "js" ||
        ext == "ts" || ext == "py" || ext == "swift" || ext == "java" || ext == "html" ||
        ext == "css" || ext == "rs" || ext == "json" || ext == "xml" || ext == "go" ||
        ext == "lua" || ext == "sh" || ext == "toml" || ext == "yml" || ext == "yaml") {
        return "files/source.svg";
    }
    if (ext == "zip" || ext == "7z" || ext == "rar" || ext == "tar" || ext == "gz" ||
        ext == "zst" || ext == "xz" || ext == "dmg" || ext == "iso") {
        return "files/archive.svg";
    }
    if (ext == "ppt" || ext == "pptx" || ext == "keynote" || ext == "key") {
        return "files/slides.svg";
    }
    return "files/unknown.svg";
}

/**
 * @brief Match localized file kinds to the same artwork as the list and inspector.
 * @param art Bundled icon path.
 * @return Localized display name, including the fallback for unknown types.
 */
std::string FileKind(std::string_view art) {
    if (art.starts_with("images/")) {
        return Text("directory");
    }
    static constexpr std::pair<std::string_view, std::string_view> kKinds[] = {
        {  "files/photo.svg",   "kindImage"},
        {  "files/audio.svg",   "kindAudio"},
        {   "files/film.svg",   "kindVideo"},
        {    "files/pdf.svg",     "kindPDF"},
        { "files/source.svg",  "kindSource"},
        {"files/archive.svg", "kindArchive"},
        {  "files/sheet.svg",   "kindSheet"},
        { "files/slides.svg",  "kindSlides"},
        {   "files/text.svg",    "kindText"},
        {"files/missing.svg", "kindMissing"}
    };
    for (const auto& [icon, key] : kKinds) {
        if (icon == art) {
            return Text(key);
        }
    }
    return Text("kindFile");
}

}  // namespace XOS::PocketFolder
