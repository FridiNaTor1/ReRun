#pragma once
#include "io/text.h"

namespace rerun {

// All regions use the same menu text. Norwegian has one translation, in Bokmål.
inline std::string languageTag(std::string_view locale) {
    const auto tag = lowerText(locale.substr(0, locale.find_first_of("-_.")));
    return tag == "no" || tag == "nn" ? "nb" : tag;
}

}  // namespace rerun
