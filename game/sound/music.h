#pragma once
#include <memory>
#include <string_view>

#include "audio/samples.h"
#include "data/disc.h"

namespace rerun::sound {

// On the loading thread, before giving the mixer a seekable sample source.
std::shared_ptr<const audio::Samples> readMusic(const Disc& disc, std::string_view title);

}  // namespace rerun::sound
