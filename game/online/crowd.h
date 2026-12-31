#pragma once

#include <memory>

#include "data/disc.h"

namespace rerun::online {

class Service;
// A room full of players inside this program, to look at its page: the first `own` play here, the others at a machine each. `late` more of them
// come after ten seconds of the menus and go again after another two.
class Crowd {
public:
    Crowd(const Disc& disc, size_t own, size_t others, size_t late);
    ~Crowd();
    Service& service();
    void poll(uint64_t nowMs);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace rerun::online
