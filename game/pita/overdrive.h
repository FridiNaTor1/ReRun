#pragma once

#include "pita/pack.h"

namespace rerun::pita {

// Translate the fields consumed by the match. Keep the pack intact for other rules and the comparison tool.
// Returns the input if nothing changes, otherwise a view of scratch.
const std::vector<Value>& matchFields(const BehaviourClass* behaviour, const std::vector<Value>& input,
                                      std::vector<Value>& scratch, bool overdriveRules, std::string_view packName = {},
                                      uint8_t classId = 0, Layout layout = Layout::Overdrive);

}  // namespace rerun::pita
