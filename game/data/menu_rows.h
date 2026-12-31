#pragma once
// Both menu lists keep four lines per item. Tools need both numeric
// columns even where the menus display only the name and picture.
#include <array>
#include <string>
#include <vector>

#include "io/byte_reader.h"

namespace rerun {

using MenuRow = std::array<std::string, 4>;
std::vector<MenuRow> readMenuRows(Bytes data);

}  // namespace rerun
