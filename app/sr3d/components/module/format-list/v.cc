/**
 * @file v.cc
 * @brief Select the format independently of the file name.
 */

#include "v.h"
#include "../choice-cell/v.h"
#include "../button/v.h"
#include <array>

namespace XOS::Sr3d::Detail {

/**
 * @brief Select the format independently of the file name.
 * @param selected Currently selected index.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
Node FormatList(int selected, const Dispatch& send) {
    /*
     * Keep the displayed order identical to the export model format list.
     */
    constexpr std::array kLabels = {"3MF", "STL", "OBJ"};
    constexpr std::array kIcons  = {"square-stack", "mesh", "box"};
    constexpr std::array kHints  = {"@mfHint", "@stlHint", "@objHint"};
    auto                 list    = Build::Column().Gap(8);
    for (int index = 0; index < 3; ++index) {
        list.Children(ChoiceCell(
                          kLabels[index],
                          kHints[index],
                          kIcons[index],
                          selected == index,
                          Bind(send, Command::FORMAT, index))
                          .Id(kLabels[index]));
    }
    return list;
}

}
