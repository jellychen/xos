/**
 * @file v.cc
 * @brief Share material labels between the inspector and tree.
 */

#include "v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Read a target-specific preset key.
 * @param index Zero-based option index.
 * @param value Current display value.
 * @return A localized material key.
 */
Key PresetTitle(int index, int value) {
    static constexpr Key keys[][4] = {
        {"@pbrGraphite",    "@pbrMist",   "@pbrBlue",     "@pbrGrey"},
        {    "@pbrGold",  "@pbrSilver", "@pbrCopper", "@pbrTitanium"},
        {     "@pbrIce", "@pbrCrystal",  "@pbrAmber",    "@pbrFrost"},
        { "@pbrCeladon",    "@pbrMoon", "@pbrIndigo",     "@pbrOnyx"},
        {   "@pbrIvory",     "@pbrWax",   "@pbrRose",     "@pbrJade"},
        {     "@pbrRed",   "@pbrWhite", "@pbrPurple",   "@pbrCarbon"}
    };
    return keys[index][value];
}

}
