/**
 * @file windows-tests.cc
 * @brief Tests Win32 and OLE MIME conversion without modifying the system clipboard.
 */

#include <components/clipboard/backend/windows-drag-data.h>

#include <common/functional/scope-exit.h>

#include <ole2.h>

#include <algorithm>
#include <array>

namespace {

using namespace XOS::Clipboard;

/** Check the legacy boundary, odd and even lengths, and distinct final bytes. */
bool TestLongMimeNames() {
    Data input;
    const std::string prefix = std::string(127, 'a') + "/";
    for (std::size_t length = 246; length <= 255; ++length) {
        const auto name = prefix + std::string(length - prefix.size(), 'b');
        if (input.SetOwned(name, {static_cast<std::byte>(length)})) {
            return false;
        }
    }
    if (input.SetOwned(prefix + std::string(126, 'b') + "c", {std::byte{1}})) {
        return false;
    }
    auto formats = Detail::PrepareWindowsFormats(input);
    if (!formats) {
        return false;
    }
    Data output;
    for (const auto& [format, memory] : formats.GetValue()) {
        const auto mime = Detail::WindowsMime(format);
        if (mime.size() == 246) {
            const auto legacy = L"XOS MIME " + std::wstring(mime.begin(), mime.end());
            if (RegisterClipboardFormatW(legacy.c_str()) != format) {
                return false;
            }
        }
        if (Detail::ReadWindowsFormat(format, memory.get(), mime, output)) {
            return false;
        }
    }
    return input.GetRepresentations() == output.GetRepresentations();
}

/**
 * @brief Verify native formats and an OLE text payload from the same portable item.
 * @return True when the Windows equivalents retain their original representations.
 */
bool TestNativeFormats() {
    Data                       input;
    constexpr std::string_view html   = "<p>clipboard</p>";
    constexpr std::string_view custom = "application/x-clipboard-windows-test";
    constexpr std::array       bytes{std::byte{0}, std::byte{30}, std::byte{255}};
    if (input.SetText("clipboard \xc3\xa9") || input.SetHtml(html) || input.Set(custom, bytes) ||
        input.SetUriList("file:///C:/Users/Public/clipboard-test.txt\r\n")) {
        return false;
    }
    auto formats = Detail::PrepareWindowsFormats(input);
    if (!formats) {
        return false;
    }
    Data portable;
    bool nativeFiles = false;
    for (const auto& [format, memory] : formats.GetValue()) {
        const auto mime = Detail::WindowsMime(format);
        if (mime.empty()) {
            return false;
        }
        if (format == CF_HDROP) {
            Data files;
            nativeFiles = !Detail::ReadWindowsFormat(format, memory.get(), mime, files) &&
                          files.Get(kUriList).has_value();
        } else if (Detail::ReadWindowsFormat(format, memory.get(), mime, portable)) {
            return false;
        }
    }
    if (!nativeFiles || portable.GetText() != input.GetText() || !portable.Get(kHtml) ||
        !std::ranges::equal(*portable.Get(kHtml), std::as_bytes(std::span(html))) ||
        !portable.Get(custom) || !std::ranges::equal(*portable.Get(custom), bytes)) {
        return false;
    }

    Detail::DragData offer(std::move(formats.GetValue()));
    FORMATETC        query{CF_UNICODETEXT, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    STGMEDIUM        result{};
    if (FAILED(offer.GetData(&query, &result))) {
        return false;
    }
    const XOS::Common::ScopeExit release([&]() noexcept { ReleaseStgMedium(&result); });
    Data                         decoded;
    return !Detail::ReadWindowsFormat(query.cfFormat, result.hGlobal, kText, decoded) &&
           decoded.GetText() == input.GetText();
}

}  // namespace

/**
 * @brief Run the native Windows clipboard format checks without using the user's clipboard.
 * @return Zero on success.
 */
int main() {
    if (FAILED(OleInitialize(nullptr))) {
        return 1;
    }
    const XOS::Common::ScopeExit cleanup([]() noexcept { OleUninitialize(); });
    return TestNativeFormats() && TestLongMimeNames() ? 0 : 1;
}
