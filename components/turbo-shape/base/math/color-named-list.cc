/**
 * @file color-named-list.cc
 * @brief Color named list for geometry primitives.
 */

#include "color-named-list.h"

#include "base/containers/strings.h"

namespace XOS::TS::Math {

/**
 * @brief Retrieves the requested color named list value.
 * @param name Property or resource name.
 * @return Value stored at the requested location.
 */
Color ColorNamedList::Get(const char* name) {
    static std::unordered_map<std::string, Color> namedMap = {
        {         "ALICE_BLUE", Color::Hex32(0xF0F8FFFF)},
        {      "ANTIQUE_WHITE", Color::Hex32(0xFAEBD7FF)},
        {               "AQUA", Color::Hex32(0x00FFFFFF)},
        {         "AQUAMARINE", Color::Hex32(0x7FFFD4FF)},
        {              "AZURE", Color::Hex32(0xF0FFFFFF)},
        {              "BEIGE", Color::Hex32(0xF5F5DCFF)},
        {             "BISQUE", Color::Hex32(0xFFE4C4FF)},
        {              "BLACK", Color::Hex32(0x000000FF)},
        {    "BLANCHED_ALMOND", Color::Hex32(0xFFEBCDFF)},
        {               "BLUE", Color::Hex32(0x0000FFFF)},
        {        "BLUE_VIOLET", Color::Hex32(0x8A2BE2FF)},
        {              "BROWN", Color::Hex32(0xA52A2AFF)},
        {          "BURLYWOOD", Color::Hex32(0xDEB887FF)},
        {         "CADET_BLUE", Color::Hex32(0x5F9EA0FF)},
        {         "CHARTREUSE", Color::Hex32(0x7FFF00FF)},
        {          "CHOCOLATE", Color::Hex32(0xD2691EFF)},
        {              "CORAL", Color::Hex32(0xFF7F50FF)},
        {    "CORNFLOWER_BLUE", Color::Hex32(0x6495EDFF)},
        {           "CORNSILK", Color::Hex32(0xFFF8DCFF)},
        {            "CRIMSON", Color::Hex32(0xDC143CFF)},
        {               "CYAN", Color::Hex32(0x00FFFFFF)},
        {          "DARK_BLUE", Color::Hex32(0x00008BFF)},
        {          "DARK_CYAN", Color::Hex32(0x008B8BFF)},
        {     "DARK_GOLDENROD", Color::Hex32(0xB8860BFF)},
        {          "DARK_GRAY", Color::Hex32(0xA9A9A9FF)},
        {         "DARK_GREEN", Color::Hex32(0x006400FF)},
        {         "DARK_KHAKI", Color::Hex32(0xBDB76BFF)},
        {       "DARK_MAGENTA", Color::Hex32(0x8B008BFF)},
        {   "DARK_OLIVE_GREEN", Color::Hex32(0x556B2FFF)},
        {        "DARK_ORANGE", Color::Hex32(0xFF8C00FF)},
        {        "DARK_ORCHID", Color::Hex32(0x9932CCFF)},
        {           "DARK_RED", Color::Hex32(0x8B0000FF)},
        {        "DARK_SALMON", Color::Hex32(0xE9967AFF)},
        {     "DARK_SEA_GREEN", Color::Hex32(0x8FBC8FFF)},
        {    "DARK_SLATE_BLUE", Color::Hex32(0x483D8BFF)},
        {    "DARK_SLATE_GRAY", Color::Hex32(0x2F4F4FFF)},
        {     "DARK_TURQUOISE", Color::Hex32(0x00CED1FF)},
        {        "DARK_VIOLET", Color::Hex32(0x9400D3FF)},
        {          "DEEP_PINK", Color::Hex32(0xFF1493FF)},
        {      "DEEP_SKY_BLUE", Color::Hex32(0x00BFFFFF)},
        {           "DIM_GRAY", Color::Hex32(0x696969FF)},
        {        "DODGER_BLUE", Color::Hex32(0x1E90FFFF)},
        {          "FIREBRICK", Color::Hex32(0xB22222FF)},
        {       "FLORAL_WHITE", Color::Hex32(0xFFFAF0FF)},
        {       "FOREST_GREEN", Color::Hex32(0x228B22FF)},
        {            "FUCHSIA", Color::Hex32(0xFF00FFFF)},
        {          "GAINSBORO", Color::Hex32(0xDCDCDCFF)},
        {        "GHOST_WHITE", Color::Hex32(0xF8F8FFFF)},
        {               "GOLD", Color::Hex32(0xFFD700FF)},
        {          "GOLDENROD", Color::Hex32(0xDAA520FF)},
        {               "GRAY", Color::Hex32(0xBEBEBEFF)},
        {              "GREEN", Color::Hex32(0x00FF00FF)},
        {       "GREEN_YELLOW", Color::Hex32(0xADFF2FFF)},
        {           "HONEYDEW", Color::Hex32(0xF0FFF0FF)},
        {           "HOT_PINK", Color::Hex32(0xFF69B4FF)},
        {         "INDIAN_RED", Color::Hex32(0xCD5C5CFF)},
        {             "INDIGO", Color::Hex32(0x4B0082FF)},
        {              "IVORY", Color::Hex32(0xFFFFF0FF)},
        {              "KHAKI", Color::Hex32(0xF0E68CFF)},
        {           "LAVENDER", Color::Hex32(0xE6E6FAFF)},
        {     "LAVENDER_BLUSH", Color::Hex32(0xFFF0F5FF)},
        {         "LAWN_GREEN", Color::Hex32(0x7CFC00FF)},
        {      "LEMON_CHIFFON", Color::Hex32(0xFFFACDFF)},
        {         "LIGHT_BLUE", Color::Hex32(0xADD8E6FF)},
        {        "LIGHT_CORAL", Color::Hex32(0xF08080FF)},
        {         "LIGHT_CYAN", Color::Hex32(0xE0FFFFFF)},
        {    "LIGHT_GOLDENROD", Color::Hex32(0xFAFAD2FF)},
        {         "LIGHT_GRAY", Color::Hex32(0xD3D3D3FF)},
        {        "LIGHT_GREEN", Color::Hex32(0x90EE90FF)},
        {         "LIGHT_PINK", Color::Hex32(0xFFB6C1FF)},
        {       "LIGHT_SALMON", Color::Hex32(0xFFA07AFF)},
        {    "LIGHT_SEA_GREEN", Color::Hex32(0x20B2AAFF)},
        {     "LIGHT_SKY_BLUE", Color::Hex32(0x87CEFAFF)},
        {   "LIGHT_SLATE_GRAY", Color::Hex32(0x778899FF)},
        {   "LIGHT_STEEL_BLUE", Color::Hex32(0xB0C4DEFF)},
        {       "LIGHT_YELLOW", Color::Hex32(0xFFFFE0FF)},
        {               "LIME", Color::Hex32(0x00FF00FF)},
        {         "LIME_GREEN", Color::Hex32(0x32CD32FF)},
        {              "LINEN", Color::Hex32(0xFAF0E6FF)},
        {            "MAGENTA", Color::Hex32(0xFF00FFFF)},
        {             "MAROON", Color::Hex32(0xB03060FF)},
        {  "MEDIUM_AQUAMARINE", Color::Hex32(0x66CDAAFF)},
        {        "MEDIUM_BLUE", Color::Hex32(0x0000CDFF)},
        {      "MEDIUM_ORCHID", Color::Hex32(0xBA55D3FF)},
        {      "MEDIUM_PURPLE", Color::Hex32(0x9370DBFF)},
        {   "MEDIUM_SEA_GREEN", Color::Hex32(0x3CB371FF)},
        {  "MEDIUM_SLATE_BLUE", Color::Hex32(0x7B68EEFF)},
        {"MEDIUM_SPRING_GREEN", Color::Hex32(0x00FA9AFF)},
        {   "MEDIUM_TURQUOISE", Color::Hex32(0x48D1CCFF)},
        {  "MEDIUM_VIOLET_RED", Color::Hex32(0xC71585FF)},
        {      "MIDNIGHT_BLUE", Color::Hex32(0x191970FF)},
        {         "MINT_CREAM", Color::Hex32(0xF5FFFAFF)},
        {         "MISTY_ROSE", Color::Hex32(0xFFE4E1FF)},
        {           "MOCCASIN", Color::Hex32(0xFFE4B5FF)},
        {       "NAVAJO_WHITE", Color::Hex32(0xFFDEADFF)},
        {          "NAVY_BLUE", Color::Hex32(0x000080FF)},
        {           "OLD_LACE", Color::Hex32(0xFDF5E6FF)},
        {              "OLIVE", Color::Hex32(0x808000FF)},
        {         "OLIVE_DRAB", Color::Hex32(0x6B8E23FF)},
        {             "ORANGE", Color::Hex32(0xFFA500FF)},
        {         "ORANGE_RED", Color::Hex32(0xFF4500FF)},
        {             "ORCHID", Color::Hex32(0xDA70D6FF)},
        {     "PALE_GOLDENROD", Color::Hex32(0xEEE8AAFF)},
        {         "PALE_GREEN", Color::Hex32(0x98FB98FF)},
        {     "PALE_TURQUOISE", Color::Hex32(0xAFEEEEFF)},
        {    "PALE_VIOLET_RED", Color::Hex32(0xDB7093FF)},
        {        "PAPAYA_WHIP", Color::Hex32(0xFFEFD5FF)},
        {         "PEACH_PUFF", Color::Hex32(0xFFDAB9FF)},
        {               "PERU", Color::Hex32(0xCD853FFF)},
        {               "PINK", Color::Hex32(0xFFC0CBFF)},
        {               "PLUM", Color::Hex32(0xDDA0DDFF)},
        {        "POWDER_BLUE", Color::Hex32(0xB0E0E6FF)},
        {             "PURPLE", Color::Hex32(0xA020F0FF)},
        {     "REBECCA_PURPLE", Color::Hex32(0x663399FF)},
        {                "RED", Color::Hex32(0xFF0000FF)},
        {         "ROSY_BROWN", Color::Hex32(0xBC8F8FFF)},
        {         "ROYAL_BLUE", Color::Hex32(0x4169E1FF)},
        {       "SADDLE_BROWN", Color::Hex32(0x8B4513FF)},
        {             "SALMON", Color::Hex32(0xFA8072FF)},
        {        "SANDY_BROWN", Color::Hex32(0xF4A460FF)},
        {          "SEA_GREEN", Color::Hex32(0x2E8B57FF)},
        {           "SEASHELL", Color::Hex32(0xFFF5EEFF)},
        {             "SIENNA", Color::Hex32(0xA0522DFF)},
        {             "SILVER", Color::Hex32(0xC0C0C0FF)},
        {           "SKY_BLUE", Color::Hex32(0x87CEEBFF)},
        {         "SLATE_BLUE", Color::Hex32(0x6A5ACDFF)},
        {         "SLATE_GRAY", Color::Hex32(0x708090FF)},
        {               "SNOW", Color::Hex32(0xFFFAFAFF)},
        {       "SPRING_GREEN", Color::Hex32(0x00FF7FFF)},
        {         "STEEL_BLUE", Color::Hex32(0x4682B4FF)},
        {                "TAN", Color::Hex32(0xD2B48CFF)},
        {               "TEAL", Color::Hex32(0x008080FF)},
        {            "THISTLE", Color::Hex32(0xD8BFD8FF)},
        {             "TOMATO", Color::Hex32(0xFF6347FF)},
        {        "TRANSPARENT", Color::Hex32(0xFFFFFF00)},
        {          "TURQUOISE", Color::Hex32(0x40E0D0FF)},
        {             "VIOLET", Color::Hex32(0xEE82EEFF)},
        {           "WEB_GRAY", Color::Hex32(0x808080FF)},
        {          "WEB_GREEN", Color::Hex32(0x008000FF)},
        {         "WEB_MAROON", Color::Hex32(0x800000FF)},
        {         "WEB_PURPLE", Color::Hex32(0x800080FF)},
        {              "WHEAT", Color::Hex32(0xF5DEB3FF)},
        {              "WHITE", Color::Hex32(0xFFFFFFFF)},
        {        "WHITE_SMOKE", Color::Hex32(0xF5F5F5FF)},
        {             "YELLOW", Color::Hex32(0xFFFF00FF)},
        {       "YELLOW_GREEN", Color::Hex32(0x9ACD32FF)},
    };

    std::string copyName = name;

    /*
     * Convert to uppercase.
     */
    Base::Strings::ToUpper(copyName);

    /*
     * Look for the name in the map.
     */
    auto iter = namedMap.find(copyName);

    if (namedMap.end() != iter) {
        return iter->second;
    }

    /*
     * Otherwise, return an empty string.
     */
    return {0, 0, 0, 0};
}

}
