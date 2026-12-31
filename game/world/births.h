#pragma once
#include <string>
#include <vector>

#include "world/pack.h"

namespace rerun::world {

// Only the thread stepping a numbered world collects these. A shot can be
// born before start() has finished giving the level its permanent numbers.
class Births {
public:
    struct Event {
        Weak<Pack> source, pack;
        std::string name;
    };

    explicit Births(bool collect) : previous_(current_) { current_ = collect ? this : nullptr; }
    ~Births() { current_ = previous_; }
    Births(const Births&) = delete;
    Births& operator=(const Births&) = delete;

    static void record(Pack* source, Pack& pack, std::string_view event) {
        if (current_ && source) current_->events.push_back({source->rootPack(), &pack, std::string(event)});
    }

    std::vector<Event> events;

private:
    inline static thread_local Births* current_ = nullptr;
    Births* previous_;
};

}  // namespace rerun::world
