/**
 * @file file-picker-art.h
 * @brief Small vector file marks shared by the virtual list and the larger inspector.
 */

#ifndef NXR_UI_VIEW_X_FILE_PICKER_ART_H
#define NXR_UI_VIEW_X_FILE_PICKER_ART_H

#include "file-picker-model.h"
#include "../../renderer/fit-rect.h"
#include "../base/element.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPicture.h"
#include "include/core/SkPictureRecorder.h"
#include "include/core/SkRRect.h"
#include "include/core/SkStream.h"
#include "modules/svg/include/SkSVGDOM.h"

#include <algorithm>
#include <chrono>
#include <initializer_list>
#include <string>
#include <string_view>

namespace XOS::UI::Detail {

/**
 * @brief Vector artwork used in the file chooser.
 */
enum class PickerSymbol {
    /**
     * @brief Vector symbol for folder.
     */
    FOLDER,

    /**
     * @brief Vector symbol for photo.
     */
    PHOTO,

    /**
     * @brief Vector symbol for vector.
     */
    VECTOR,

    /**
     * @brief Vector symbol for code.
     */
    CODE,

    /**
     * @brief Vector symbol for document.
     */
    DOCUMENT,

    /**
     * @brief Vector symbol for archive.
     */
    ARCHIVE,

    /**
     * @brief Vector symbol for audio.
     */
    AUDIO,

    /**
     * @brief Vector symbol for video.
     */
    VIDEO,

    /**
     * @brief Vector symbol for file.
     */
    FILE,

    /**
     * @brief Vector symbol for browse.
     */
    BROWSE,

    /**
     * @brief Vector symbol for multiple.
     */
    MULTIPLE,

    /**
     * @brief Vector symbol for search.
     */
    SEARCH
};

/**
 * @brief Classify an already case-folded name. No path conversion or file access on row reuse.
 * @param entry Directory item being examined.
 * @return Symbol for this type of directory entry.
 */
inline PickerSymbol PickerEntrySymbol(const PickerEntry& entry) {
    using enum PickerSymbol;
    if (entry.directory_) {
        return FOLDER;
    }
    const std::string_view name = entry.key_;
    const auto             dot  = name.rfind('.');
    if (dot == 0 || dot == name.npos) {
        return FILE;
    }
    const auto ext   = name.substr(dot + 1);
    const auto oneOf = [ext](std::initializer_list<std::string_view> suffixes) {
        return std::ranges::find(suffixes, ext) != suffixes.end();
    };
    if (oneOf({"png", "jpg", "jpeg", "webp", "bmp", "gif", "heic", "avif", "tiff"})) {
        return PHOTO;
    }
    if (oneOf({"svg", "eps", "ai"})) {
        return VECTOR;
    }
    if (oneOf(
            {"xml",
             "json",
             "js",
             "ts",
             "html",
             "css",
             "h",
             "cc",
             "cpp",
             "c",
             "rs",
             "py",
             "lua",
             "swift"})) {
        return CODE;
    }
    if (oneOf({"pdf", "txt", "md", "doc", "docx", "odt", "rtf", "pages"})) {
        return DOCUMENT;
    }
    if (oneOf({"zip", "tar", "gz", "rar", "7z", "bz2", "xz"})) {
        return ARCHIVE;
    }
    if (oneOf({"mp3", "wav", "m4a", "flac", "ogg", "aac"})) {
        return AUDIO;
    }
    if (oneOf({"mp4", "mov", "mkv", "webm", "avi", "m4v"})) {
        return VIDEO;
    }
    return FILE;
}

/**
 * @brief Map the picker symbol to its resource name.
 * @param symbol Symbol.
 * @return A borrowed view of the picker symbol name.
 */
inline std::string_view PickerSymbolName(PickerSymbol symbol) {
    using enum PickerSymbol;
    switch (symbol) {
    case FOLDER:   return "Folder";
    case VECTOR:   return "Vector image";
    case CODE:     return "Source code";
    case DOCUMENT: return "Document";
    case ARCHIVE:  return "Archive";
    case AUDIO:    return "Audio";
    case VIDEO:    return "Video";
    case PHOTO:    return "Image";
    default:       return "File";
    }
}

/**
 * @brief Only compile the fixed, built-in artwork. User SVG files are never interpreted here.
 * @param body Body.
 * @return Shared picture containing the recorded symbol.
 */
inline sk_sp<SkPicture> RecordPickerSymbol(std::string_view body) {
    const auto xml =
        std::string("<svg xmlns='http://www.w3.org/2000/svg' width='64' height='64'>") +
        std::string(body) + "</svg>";
    SkMemoryStream input(xml.data(), xml.size(), false);
    const auto     svg = SkSVGDOM::Builder().make(input);
    if (!svg) {
        return {};
    }
    SkPictureRecorder recorder;
    svg->render(recorder.beginRecording(64, 64));
    return recorder.finishRecordingAsPicture();
}

/**
 * @brief Share a single immutable display list per symbol, independent of the window and device
 * scale.
 * @param symbol Symbol.
 * @param dark Whether the dark appearance is active.
 * @return Recorded artwork for the requested symbol.
 */
inline const SkPicture* PickerPicture(PickerSymbol symbol, bool dark) {
    using enum PickerSymbol;
    if (dark && symbol == FOLDER) {
        static const auto silver = RecordPickerSymbol(R"svg(
          <defs><linearGradient id="a" x2="0" y2="1">
            <stop stop-color="#E7E7E7"/><stop offset="1" stop-color="#A5A5A5"/>
          </linearGradient></defs>
          <path fill="#858585" d="M3 16Q3 10 9 10H23Q26 10 29 13L32 16H55Q61 16 61 22V48Q61 54 55 54H9Q3 54 3 48Z"/>
          <rect x="7" y="19" width="50" height="23" fill="#FFFFFF" rx="4"/>
          <rect x="3" y="22" width="58" height="32" fill="url(#a)" rx="6"/>
          <path stroke="white" stroke-opacity=".75" d="M9 22.5H55"/>)svg");
        return silver.get();
    }
    switch (symbol) {
    case FOLDER: {
        static const auto icon = RecordPickerSymbol(R"svg(
          <defs><linearGradient id="a" x2="0" y2="1">
            <stop stop-color="#A7C8FF"/><stop offset="1" stop-color="#5E90EC"/>
          </linearGradient></defs>
          <path fill="#4574CB" d="M3 16Q3 10 9 10H23Q26 10 29 13L32 16H55Q61 16 61 22V48Q61 54 55 54H9Q3 54 3 48Z"/>
          <rect x="7" y="19" width="50" height="23" fill="#F3F7FF" rx="4"/>
          <rect x="3" y="22" width="58" height="32" fill="url(#a)" rx="6"/>
          <path stroke="white" stroke-opacity=".55" d="M9 22.5H55"/>)svg");
        return icon.get();
    }
    case PHOTO: {
        static const auto icon = RecordPickerSymbol(R"svg(
          <defs><linearGradient id="a" x2=".2" y2="1">
            <stop stop-color="#CDC4F5"/><stop offset="1" stop-color="#938AC3"/>
          </linearGradient></defs>
          <rect x="4" y="8" width="56" height="48" rx="9" fill="url(#a)"/>
          <circle cx="42" cy="22" r="6" fill="#FFF9EA"/>
          <path fill="#E1DFFF" d="M10 43 22 28Q24 26 26 28L43 49H15Q10 49 10 43Z"/>
          <path fill="#FFF" d="M26 49 40 34Q42 32 44 34L54 43Q54 49 48 49Z"/>)svg");
        return icon.get();
    }
    case VECTOR: {
        static const auto icon = RecordPickerSymbol(R"svg(
          <rect x="5" y="5" width="54" height="54" rx="14" fill="#DD9D9D"/>
          <path d="M32 13 17 35 24 45H40L47 35Z" fill="#FFEEF1"/>
          <path d="M32 14V33" stroke="#BA5361" stroke-width="3"/>
          <circle cx="32" cy="33" r="4" fill="#BA5361"/>
          <path d="M25 51H39" stroke="white" stroke-linecap="round" stroke-width="4"/>)svg");
        return icon.get();
    }
    case CODE: {
        static const auto icon = RecordPickerSymbol(R"svg(
          <path fill="#EAC699" d="M10 11Q10 4 17 4H39L54 19V53Q54 60 47 60H17Q10 60 10 53Z"/>
          <path fill="#FFE7C2" d="M38 4V14Q38 20 44 20H54Z"/>
          <path d="m23 30-7 7 7 7m18-14 7 7-7 7m-6-18-6 22" stroke="#8D5222"
                fill="none" stroke-width="3.7" stroke-linecap="round" stroke-linejoin="round"/>)svg");
        return icon.get();
    }
    case AUDIO: {
        static const auto icon = RecordPickerSymbol(R"svg(
          <rect x="5" y="5" width="54" height="54" rx="14" fill="#E7779F"/>
          <path fill="white" d="M24 20 47 15V42a7 6 0 1 1-4-5.5V25L28 28V46a7 6 0 1 1-4-5.5Z"/>)svg");
        return icon.get();
    }
    case VIDEO: {
        static const auto icon = RecordPickerSymbol(R"svg(
          <rect x="4" y="8" width="56" height="48" rx="10" fill="#849BFA"/>
          <path d="M25 20 45 32 25 44Z" fill="white" stroke="white" stroke-linejoin="round" stroke-width="3"/>)svg");
        return icon.get();
    }
    case ARCHIVE: {
        static const auto icon = RecordPickerSymbol(R"svg(
          <rect x="6" y="12" width="52" height="44" rx="6" fill="#DBA765"/>
          <rect x="3" y="8" width="58" height="13" rx="4" fill="#FFDB9B"/>
          <path d="M26 8H38V36L32 32 26 36Z" fill="#B87A47"/>)svg");
        return icon.get();
    }
    case DOCUMENT: {
        static const auto icon = RecordPickerSymbol(R"svg(
          <path fill="#A5C5EA" d="M10 11Q10 4 17 4H39L54 19V53Q54 60 47 60H17Q10 60 10 53Z"/>
          <path fill="#E2F2FF" d="M38 4V14Q38 20 44 20H54Z"/>
          <path d="M21 28H43M21 37H43M21 46H35" stroke="#456CA4" stroke-linecap="round" stroke-width="4"/>)svg");
        return icon.get();
    }
    case FILE: {
        static const auto icon = RecordPickerSymbol(R"svg(
          <path fill="#B5BFCE" d="M10 11Q10 4 17 4H39L54 19V53Q54 60 47 60H17Q10 60 10 53Z"/>
          <path fill="#E8EDF6" d="M38 4V14Q38 20 44 20H54Z"/>)svg");
        return icon.get();
    }
    case MULTIPLE: {
        static const auto icon = RecordPickerSymbol(R"svg(
          <rect x="14" y="11" width="35" height="44" rx="5" transform="rotate(-17 32 32)" fill="#888888"/>
          <rect x="16" y="10" width="35" height="44" rx="5" transform="rotate(14 32 32)" fill="#B6B6B6"/>
          <rect x="14" y="9" width="35" height="46" rx="5" fill="#E7E7E7"/>
          <path d="M22 21H41M22 28H36M22 35H29" stroke="#A4A4A4" stroke-width="3" stroke-linecap="round"/>)svg");
        return icon.get();
    }
    case BROWSE: {
        static const auto icon = RecordPickerSymbol(R"svg(
          <defs><linearGradient id="a" x2=".6" y2="1">
            <stop stop-color="#DADADA"/><stop offset="1" stop-color="#717171"/>
          </linearGradient></defs>
          <rect x="12" y="11" width="37" height="43" rx="5" fill="#515151" transform="rotate(-15 30 32)"/>
          <rect x="17" y="10" width="35" height="43" rx="5" fill="#999999" transform="rotate(11 32 32)"/>
          <rect x="8" y="17" width="46" height="36" rx="6" fill="url(#a)" stroke="#FFFFFF" stroke-opacity=".65" stroke-width=".6"/>
          <path d="M14 42 23 32Q24 31 25 32L31 38 36 34Q37 33 38 34L47 45Q47 47 44 47H18Q14 47 14 42" fill="#F8F8F8" fill-opacity=".85"/>
          <circle cx="38" cy="26" r="3" fill="#F8F8F8"/>)svg");
        return icon.get();
    }
    case SEARCH: {
        static const auto icon = RecordPickerSymbol(R"svg(
          <circle cx="27" cy="27" r="18" fill="#AAAAAA" fill-opacity=".15" stroke="#8B8B8B" stroke-width="4"/>
          <path d="m41 41 13 13" stroke-linecap="round" stroke-width="6" stroke="#8B8B8B"/>)svg");
        return icon.get();
    }
    }
    return nullptr;
}

/**
 * @brief Render a vector symbol inside the picker control.
 * @param canvas Canvas borrowed for the drawing operation.
 * @param picture Recorded drawing commands.
 * @param center Center of the target geometry.
 * @param edge Edge.
 */
inline void
DrawPickerSymbol(SkCanvas& canvas, const SkPicture* picture, SkPoint center, float edge) {
    if (!picture || edge <= 0) {
        return;
    }
    SkAutoCanvasRestore restore(&canvas, true);
    canvas.translate(center.x() - edge / 2, center.y() - edge / 2);
    canvas.scale(edge / 64, edge / 64);
    canvas.drawPicture(picture);
}

/**
 * @brief A non-interactive mark, replaced by the complete photo as soon as decoding succeeds.
 */
class PickerArt final : public Element {
public:

    /**
     * @brief Update the dark.
     * @param dark Whether the dark appearance is active.
     */
    void SetDark(bool dark) {
        if (dark_ == dark) {
            return;
        }
        dark_ = dark;
        if (!image_) {
            SetSymbol(symbol_);
        }
    }

    /**
     * @brief Update the symbol.
     * @param symbol Symbol for symbol.
     */
    void SetSymbol(PickerSymbol symbol) {
        symbol_            = symbol;
        const auto picture = PickerPicture(symbol, dark_);
        if (picture == picture_ && !image_) {
            return;
        }
        if (image_) {
            StopAnimations();
            SetOpacity(1);
        }
        picture_ = picture;
        image_.reset();
        Invalidate();
    }

    /**
     * @brief Update the photo.
     * @param photo Photo for photo.
     */
    void SetPhoto(sk_sp<SkImage> photo) {
        image_ = std::move(photo);
        Invalidate();

        /*
         * Keep the new image readable from the first frame. Never animate its dimensions.
         */
        if (HasDisplayClock() && !GetWindowAppearance().reduced_motion_) {
            SetOpacity(.78f);
            if (!AnimateOpacity(1, std::chrono::milliseconds(115), Easing::EaseOut())) {
                SetOpacity(1);
            }
        }
    }

private:

    /**
     * @brief Paint the visible content in local coordinates using the current interaction state.
     * @param canvas Canvas borrowed for the drawing operation.
     * @param bounds Rectangle delimiting the operation.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override {
        if (!image_) {
            const auto edge = std::min({bounds.width(), bounds.height(), 112.f});
            DrawPickerSymbol(canvas, picture_, {bounds.centerX(), bounds.centerY()}, edge);
            return;
        }
        const auto          rect    = FitRect(SkSize::Make(image_->dimensions()), bounds);
        const auto          outline = SkRRect::MakeRectXY(rect, 9, 9);
        SkAutoCanvasRestore restore(&canvas, true);
        canvas.clipRRect(outline, true);
        canvas.drawImageRect(image_, rect, SkSamplingOptions(SkFilterMode::kLinear));
        SkPaint edge;
        edge.setAntiAlias(true);
        edge.setStyle(SkPaint::kStroke_Style);
        edge.setStrokeWidth(1);
        edge.setColor(0x44FFFFFF);
        canvas.drawRRect(outline, edge);
    }

    /**
     * @brief True when the dark appearance palette is in use.
     */
    bool dark_ = false;

    /**
     * @brief Vector mark representing the file type.
     */
    PickerSymbol symbol_ = PickerSymbol::FOLDER;

    /**
     * @brief Picture used by the file picker art.
     */
    const SkPicture* picture_ = nullptr;

    /**
     * @brief Raster preview displayed when available.
     */
    sk_sp<SkImage> image_;
};

}

#endif
