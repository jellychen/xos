/**
 * @file windows.cc
 * @brief Reads and publishes clipboard formats through the Win32 clipboard.
 */

#include "windows-data.h"
#include "../mime-name.h"

#include "common/functional/scope-exit.h"

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <memory>
#include <type_traits>

namespace XOS::Clipboard {
namespace {

using Detail::GlobalMemory;

/**
 * @brief Portable namespace for private registered formats on the Windows clipboard.
 */
constexpr std::wstring_view kFormatPrefix = L"XOS MIME ";
constexpr std::wstring_view kPackedPrefix = L"XOS MIME2 ";
constexpr std::size_t kMaxFormatName = 255;
constexpr std::size_t kMaxPlainMime = kMaxFormatName - kFormatPrefix.size();
constexpr int kPairBase = 0x4e00;

/**
 * @brief Keep existing format names where possible and pack longer ASCII names.
 * @param name Borrowed ASCII name.
 * @return Owned native identifier.
 */
std::wstring FormatName(std::string_view name) {
    if (name.size() <= kMaxPlainMime) {
        std::wstring result(kFormatPrefix);
        result.append(name.begin(), name.end());
        return result;
    }
    // Win32 compares names case-insensitively. Map pairs of 7-bit characters
    // to uncased BMP code points U+4E00..U+8DFF, padding an odd tail with zero.
    std::wstring result(kPackedPrefix);
    result.reserve(result.size() + (name.size() + 1) / 2);
    for (std::size_t i = 0; i < name.size(); i += 2) {
        const int second = i + 1 < name.size() ? name[i + 1] : 0;
        result.push_back(static_cast<wchar_t>(kPairBase + name[i] * 128 + second));
    }
    return result;
}

/** Decode only canonical private formats, including names supplied by other apps. */
std::string PrivateMime(std::wstring_view name) {
    std::string mime;
    if (name.starts_with(kFormatPrefix)) {
        name.remove_prefix(kFormatPrefix.size());
        mime.reserve(name.size());
        for (wchar_t ch : name) {
            if (ch > 127) {
                return {};
            }
            mime.push_back(static_cast<char>(ch));
        }
    } else if (name.starts_with(kPackedPrefix)) {
        name.remove_prefix(kPackedPrefix.size());
        mime.reserve(name.size() * 2);
        for (std::size_t i = 0; i < name.size(); ++i) {
            const int pair = name[i] - kPairBase;
            if (pair < 0 || pair >= 128 * 128) {
                return {};
            }
            mime.push_back(static_cast<char>(pair / 128));
            if (pair % 128 || i + 1 < name.size()) {
                mime.push_back(static_cast<char>(pair % 128));
            }
        }
        if (mime.size() <= kMaxPlainMime) {
            return {};
        }
    }
    if (!Detail::IsMimeName(mime)) {
        return {};
    }
    return mime;
}

/**
 * @brief Convert bounded UTF-16 display text to portable UTF-8.
 * @param value Borrowed Unicode value.
 * @return UTF-8 bytes, or no value if the input cannot be converted.
 */
std::optional<std::string> EncodeText(std::wstring_view value) {
    if (value.empty()) {
        return std::string();
    }
    const int count = WideCharToMultiByte(
        CP_UTF8,
        WC_ERR_INVALID_CHARS,
        value.data(),
        static_cast<int>(value.size()),
        nullptr,
        0,
        nullptr,
        nullptr);
    if (count <= 0 || static_cast<std::size_t>(count) > Data::kMaxBytes) {
        return std::nullopt;
    }
    std::string text(static_cast<std::size_t>(count), '\0');
    if (!WideCharToMultiByte(
            CP_UTF8,
            WC_ERR_INVALID_CHARS,
            value.data(),
            static_cast<int>(value.size()),
            text.data(),
            count,
            nullptr,
            nullptr)) {
        return std::nullopt;
    }
    return text;
}

/**
 * @brief Convert portable UTF-8 clipboard text to Win32 Unicode text.
 * @param text Borrowed validated UTF-8 text.
 * @return Native text, or no value if the input cannot be converted.
 */
std::optional<std::wstring> DecodeText(std::string_view text) {
    if (text.empty()) {
        return std::wstring();
    }
    const int count = MultiByteToWideChar(
        CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (count <= 0) {
        return std::nullopt;
    }
    std::wstring value(static_cast<std::size_t>(count), L'\0');
    if (!MultiByteToWideChar(
            CP_UTF8,
            MB_ERR_INVALID_CHARS,
            text.data(),
            static_cast<int>(text.size()),
            value.data(),
            count)) {
        return std::nullopt;
    }
    return value;
}

/**
 * @brief Wrap UTF-8 HTML in the native CF_HTML envelope.
 * @param html Borrowed HTML fragment.
 * @return Native header and fragment, followed by a NUL terminator.
 */
std::string EncodeHtml(std::string_view html) {
    constexpr std::string_view prefix = "<html><body><!--StartFragment-->";
    constexpr std::string_view suffix = "<!--EndFragment--></body></html>";
    constexpr char             pattern[] =
        "Version:1.0\r\nStartHTML:%010zu\r\nEndHTML:%010zu\r\n"
        "StartFragment:%010zu\r\nEndFragment:%010zu\r\n";
    const auto  header = static_cast<std::size_t>(std::snprintf(
        nullptr, 0, pattern, std::size_t{}, std::size_t{}, std::size_t{}, std::size_t{}));
    const auto  start  = header + prefix.size();
    const auto  end    = start + html.size();
    std::string result(end + suffix.size() + 1, '\0');
    std::snprintf(result.data(), header + 1, pattern, header, end + suffix.size(), start, end);
    result.replace(header, prefix.size(), prefix);
    result.replace(start, html.size(), html);
    result.replace(end, suffix.size(), suffix);
    return result;
}

/**
 * @brief Locate one offset in the CF_HTML header.
 * @param html Borrowed native HTML storage.
 * @param name Header field name including its delimiter.
 * @return Offset, or no value when absent or outside the native payload.
 */
std::optional<std::size_t> HtmlOffset(std::string_view html, std::string_view name) {
    const auto field = html.substr(0, 4096).find(name);
    if (field == std::string_view::npos) {
        return std::nullopt;
    }
    const auto  offset = html.substr(field + name.size());
    std::size_t value  = 0;
    const auto  result = std::from_chars(offset.data(), offset.data() + offset.size(), value);
    return result.ec == std::errc{} && value <= html.size() ? std::optional<std::size_t>(value)
                                                            : std::nullopt;
}

/**
 * @brief Read the desktop shell's list of dropped or copied files.
 * @param handle Borrowed CF_HDROP object.
 * @param data Destination for the portable URI list.
 * @return Success or a data size error.
 */
std::error_code ReadFiles(HDROP handle, Data& data) {
    std::string urls;
    const UINT  count = DragQueryFileW(handle, 0xffffffff, nullptr, 0);
    for (UINT i = 0; i < count; ++i) {
        const UINT length = DragQueryFileW(handle, i, nullptr, 0);
        if (length == 0 || length > 32767) {
            continue;
        }
        std::wstring path(length + 1, L'\0');
        if (!DragQueryFileW(handle, i, path.data(), length + 1)) {
            continue;
        }
        std::wstring url(length * 12 + 32, L'\0');
        DWORD        capacity = static_cast<DWORD>(url.size());
        if (FAILED(UrlCreateFromPathW(path.c_str(), url.data(), &capacity, 0))) {
            continue;
        }
        const std::wstring_view native(url);
        const auto              text = EncodeText(native.substr(0, native.find(L'\0')));
        if (!text) {
            continue;
        }
        if (urls.size() + text->size() + 2 > Data::kMaxBytes) {
            return std::make_error_code(std::errc::message_size);
        }
        urls.append(*text);
        urls.append("\r\n");
    }
    if (urls.empty()) {
        return {};
    }
    return data.Set(kUriList, std::as_bytes(std::span(urls)));
}

/**
 * @brief Map registered formats imported from the desktop or an XOS application.
 * @param format Native clipboard format identifier.
 * @param htmlFormat Native identifier for the HTML envelope.
 * @param pngFormat Native identifier for encoded PNG.
 * @return Portable MIME name, or empty for unsupported native formats.
 */
std::string MimeFor(UINT format, UINT htmlFormat, UINT pngFormat) {
    if (format == CF_UNICODETEXT) {
        return std::string(kText);
    }
    if (format == htmlFormat) {
        return std::string(kHtml);
    }
    if (format == pngFormat) {
        return std::string(kPng);
    }
    if (format == CF_HDROP) {
        return std::string(kUriList);
    }
    wchar_t    name[kMaxFormatName + 1]{};
    const auto count = GetClipboardFormatNameW(format, name, static_cast<int>(std::size(name)));
    if (count <= 0) {
        return {};
    }
    return PrivateMime({name, static_cast<std::size_t>(count)});
}

/**
 * @brief Allocate and populate movable memory before opening the clipboard for publication.
 * @param bytes Borrowed representation bytes.
 * @param withLength Whether to store a private-format byte count before its data.
 * @return Owned native memory, or null on allocation failure.
 */
GlobalMemory Allocate(std::span<const std::byte> bytes, bool withLength) {
    const auto   prefix = withLength ? sizeof(std::uint32_t) : 0;
    GlobalMemory storage(
        GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, std::max<std::size_t>(1, prefix + bytes.size())),
        GlobalFree);
    if (!storage) {
        return storage;
    }
    auto* writable = static_cast<std::byte*>(GlobalLock(storage.get()));
    if (!writable) {
        storage.reset();
        return storage;
    }
    if (withLength) {
        const auto length = static_cast<std::uint32_t>(bytes.size());
        std::memcpy(writable, &length, sizeof(length));
    }
    if (!bytes.empty()) {
        std::memcpy(writable + prefix, bytes.data(), bytes.size());
    }
    GlobalUnlock(storage.get());
    return storage;
}

/**
 * @brief Build an Explorer-compatible file drop from the local URIs in an item.
 * @param bytes Borrowed UTF-8 URI list.
 * @return Owned native file list, or null if there are no local file URLs.
 */
GlobalMemory MakeFileDrop(std::span<const std::byte> bytes) {
    std::wstring paths;
    if (!bytes.empty()) {
        std::string_view list(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        while (!list.empty()) {
            const auto end  = list.find_first_of("\r\n");
            const auto line = list.substr(0, end);
            if (line.starts_with("file:")) {
                const auto url = DecodeText(line);
                if (url) {
                    std::wstring path(32768, L'\0');
                    DWORD        size = static_cast<DWORD>(path.size());
                    if (SUCCEEDED(PathCreateFromUrlW(url->c_str(), path.data(), &size, 0))) {
                        const std::wstring_view native(path);
                        paths.append(native.substr(0, native.find(L'\0')));
                        paths.push_back(L'\0');
                    }
                }
            }
            if (end == std::string_view::npos) {
                break;
            }
            list.remove_prefix(end + 1);
        }
    }
    if (paths.empty()) {
        return GlobalMemory(nullptr, GlobalFree);
    }
    paths.push_back(L'\0');
    DROPFILES header{};
    header.pFiles                  = sizeof(header);
    header.fWide                   = TRUE;
    const auto             payload = std::as_bytes(std::span(paths));
    std::vector<std::byte> format(sizeof(header) + payload.size());
    std::memcpy(format.data(), &header, sizeof(header));
    std::memcpy(format.data() + sizeof(header), payload.data(), payload.size());
    return Allocate(format, false);
}

}  // namespace

/**
 * @brief Resolve one advertised Windows format to its portable name.
 * @param format Native format identifier.
 * @return MIME name or an empty value for unrelated native formats.
 */
std::string Detail::WindowsMime(UINT format) {
    return MimeFor(
        format, RegisterClipboardFormatW(L"HTML Format"), RegisterClipboardFormatW(L"PNG"));
}

/**
 * @brief Decode one native clipboard representation from borrowed memory.
 * @param format Win32 format, including formatted text and shell files.
 * @param handle Borrowed movable memory object.
 * @param mime Portable format name paired with the handle.
 * @param data Item receiving the decoded representation.
 * @return Success or a size or conversion error.
 */
std::error_code
Detail::ReadWindowsFormat(UINT format, HGLOBAL handle, std::string_view mime, Data& data) {
    if (format == CF_HDROP) {
        return ReadFiles(reinterpret_cast<HDROP>(handle), data);
    }
    const auto size = GlobalSize(handle);
    if (size > Data::kMaxBytes * 2 + 4096) {
        return std::make_error_code(std::errc::message_size);
    }
    const auto* memory = static_cast<const std::byte*>(GlobalLock(handle));
    if (!memory) {
        return std::make_error_code(std::errc::io_error);
    }
    const Common::ScopeExit unlock([handle]() noexcept { GlobalUnlock(handle); });
    if (format == CF_UNICODETEXT) {
        std::wstring_view text(reinterpret_cast<const wchar_t*>(memory), size / sizeof(wchar_t));
        const auto        encoded = EncodeText(text.substr(0, text.find(L'\0')));
        return encoded ? data.SetText(*encoded)
                       : std::make_error_code(std::errc::illegal_byte_sequence);
    }
    if (mime == kHtml) {
        const std::string_view html(reinterpret_cast<const char*>(memory), size);
        const auto             start = HtmlOffset(html, "StartFragment:");
        const auto             end   = HtmlOffset(html, "EndFragment:");
        if (start && end && *end >= *start) {
            return data.Set(kHtml, {memory + *start, *end - *start});
        }
    } else if (mime == kPng) {
        return data.Set(kPng, {memory, size});
    } else if (size >= sizeof(std::uint32_t)) {
        std::uint32_t length = 0;
        std::memcpy(&length, memory, sizeof(length));
        if (length <= size - sizeof(length)) {
            return data.Set(mime, {memory + sizeof(length), length});
        }
    }
    return std::make_error_code(std::errc::illegal_byte_sequence);
}

/**
 * @brief Read the requested portion of one Win32 clipboard snapshot.
 * @param requested Optional lowercase MIME name.
 * @return Owned representations or an error if the clipboard is busy.
 */
ReadResult Detail::ReadNative(std::string_view requested) {
    if (!OpenClipboard(nullptr)) {
        return ReadResult::Failure(std::make_error_code(std::errc::device_or_resource_busy));
    }
    const Common::ScopeExit close([]() noexcept { CloseClipboard(); });
    const UINT              htmlFormat = RegisterClipboardFormatW(L"HTML Format");
    const UINT              pngFormat  = RegisterClipboardFormatW(L"PNG");
    Data                    data;
    UINT                    format = 0;
    while ((format = EnumClipboardFormats(format)) != 0) {
        const auto mime = MimeFor(format, htmlFormat, pngFormat);
        if (mime.empty() || (!requested.empty() && mime != requested) || data.Get(mime)) {
            continue;
        }
        const auto handle = static_cast<HGLOBAL>(GetClipboardData(format));
        if (!handle) {
            continue;
        }
        const auto error = ReadWindowsFormat(format, handle, mime, data);
        if (error == std::errc::message_size || (error && !requested.empty())) {
            return ReadResult::Failure(error);
        }
    }
    return ReadResult::Success(std::move(data));
}

/**
 * @brief Prepare Win32 clipboard formats for a future publication or drag.
 * @param data Borrowed portable representations.
 * @return Owned native formats or a preparation error.
 */
Common::Result<Detail::WindowsFormats, std::error_code> Detail::PrepareWindowsFormats(
    const Data& data) {
    using Result = Common::Result<WindowsFormats, std::error_code>;
    WindowsFormats formats;
    for (const auto& [mime, bytes] : data.GetRepresentations()) {
        UINT         format = 0;
        GlobalMemory memory(nullptr, GlobalFree);
        if (mime == kText) {
            const auto text = DecodeText(*data.GetText());
            if (!text) {
                return Result::Failure(std::make_error_code(std::errc::invalid_argument));
            }
            format = CF_UNICODETEXT;
            memory = Allocate(std::as_bytes(std::span(text->c_str(), text->size() + 1)), false);
        } else if (mime == kHtml) {
            const std::string_view html =
                bytes.empty()
                    ? std::string_view{}
                    : std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size());
            const auto native = EncodeHtml(html);
            format            = RegisterClipboardFormatW(L"HTML Format");
            memory            = Allocate(std::as_bytes(std::span(native)), false);
        } else if (mime == kPng) {
            format = RegisterClipboardFormatW(L"PNG");
            memory = Allocate(bytes, false);
        } else {
            const auto name = FormatName(mime);
            format          = RegisterClipboardFormatW(name.c_str());
            memory          = Allocate(bytes, true);
        }
        if (!format || !memory) {
            return Result::Failure(std::make_error_code(std::errc::io_error));
        }
        formats.emplace_back(format, std::move(memory));
        if (mime == kUriList) {
            auto files = MakeFileDrop(bytes);
            if (files) {
                formats.emplace_back(CF_HDROP, std::move(files));
            }
        }
    }
    return Result::Success(std::move(formats));
}

/**
 * @brief Publish prepared Win32 clipboard formats from one owned update.
 * @param data Borrowed portable representations.
 * @return Success or a native access or publication error.
 */
std::error_code Detail::WriteNative(const Data& data) {
    auto formats = PrepareWindowsFormats(data);
    if (!formats) {
        return formats.GetError();
    }

    // A real owner is required because EmptyClipboard clears an owner set to null.
    const auto owner = CreateWindowExW(
        0,
        L"STATIC",
        L"",
        0,
        0,
        0,
        0,
        0,
        HWND_MESSAGE,
        nullptr,
        GetModuleHandleW(nullptr),
        nullptr);
    if (!owner) {
        return std::make_error_code(std::errc::io_error);
    }
    const Common::ScopeExit destroy([owner]() noexcept { DestroyWindow(owner); });
    if (!OpenClipboard(owner)) {
        return std::make_error_code(std::errc::device_or_resource_busy);
    }
    const Common::ScopeExit close([]() noexcept { CloseClipboard(); });
    if (!EmptyClipboard()) {
        return std::make_error_code(std::errc::io_error);
    }
    for (auto& [format, memory] : formats.GetValue()) {
        if (!SetClipboardData(format, memory.get())) {
            return std::make_error_code(std::errc::io_error);
        }
        static_cast<void>(memory.release());
    }
    return {};
}

}  // namespace XOS::Clipboard
