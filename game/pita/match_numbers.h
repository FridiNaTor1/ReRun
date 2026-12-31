#pragma once

#include <span>

#include "pita/pack.h"

namespace rerun::pita {

// Batches of one disc that others lack: made from a similar one, under another name. Its values come from matchNumbers()
struct MadeBatch {
    std::string_view name, from, pack;
};
std::span<const MadeBatch> madeBatches();

// True when it changed one of the values, which already have the original's names
bool matchNumbers(std::string_view type, std::vector<Value>& values, bool overdriveRules, std::string_view pack, Layout layout);

}  // namespace rerun::pita
