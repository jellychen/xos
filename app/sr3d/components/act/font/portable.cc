/**
 * @file portable.cc
 * @brief Map native paths into the DirectWrite or FreeType decoder.
 */
#include "typeface.h"
#if !defined(__APPLE__)
#include "components/ui/backend/system-fonts.h"
#include "include/core/SkData.h"
#include "include/core/SkFontMgr.h"
#include <cstdio>

namespace XOS::Sr3d::Detail {

sk_sp<SkTypeface> LoadTypeface(Face face) {
    auto manager = UI::GetSystemFontManager();
    if (!manager) {
        return nullptr;
    }
#if defined(_WIN32)
    auto* stream = _wfopen(face->path_.c_str(), L"rb");
    if (!stream) {
        return nullptr;
    }
    auto data = SkData::MakeFromFILE(stream);
    std::fclose(stream);
    return data ? manager->makeFromData(std::move(data), face->index_) : nullptr;
#else
    return manager->makeFromFile(face->path_.c_str(), face->index_);
#endif
}

}
#endif
