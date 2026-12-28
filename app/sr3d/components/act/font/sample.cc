/**
 * @file sample.cc
 * @brief Record each name once using the selected face with system glyph fallback.
 */
#include "sample.h"
#include "row.h"
#include "components/ui/renderer/text/text-layout.h"
#include "include/core/SkPictureRecorder.h"
#include "modules/skparagraph/include/FontCollection.h"
#include "modules/skparagraph/include/Paragraph.h"
#include "modules/skparagraph/include/ParagraphBuilder.h"
#include "modules/skunicode/include/SkUnicode.h"

namespace XOS::Sr3d::Detail {

FontSample PrepareSample(Face face, const std::string& name) {
    using namespace skia::textlayout;
    FontSample result;
    result.face_ = LoadTypeface(face);
    if (!result.face_) {
        return result;
    }
    TextStyle text;
    text.setFontSize(15);
    text.setColor(0xffededee);
    auto           fonts = UI::Detail::MakeFaceFonts(text, result.face_);
    ParagraphStyle style;
    style.setTextStyle(text);
    style.setMaxLines(1);
    style.setEllipsis(SkString("…"));
    auto builder = ParagraphBuilder::make(style, std::move(fonts), UI::Detail::GetTextUnicode());
    if (!builder) {
        return {};
    }
    builder->addText(name.data(), name.size());
    auto paragraph = builder->Build();
    if (!paragraph) {
        return {};
    }
    paragraph->layout(FontRow::kNameWidth);
    result.width_ = std::min(FontRow::kNameWidth, paragraph->getLongestLine());
    SkPictureRecorder recorder;
    auto*             canvas = recorder.beginRecording(FontRow::kNameWidth + 4, FontRow::kHeight);
    paragraph->paint(canvas, 1, (FontRow::kHeight - paragraph->getHeight()) * .5f);
    result.name_ = recorder.finishRecordingAsPicture();
    return result;
}

}
