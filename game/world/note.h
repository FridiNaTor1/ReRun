#pragma once
// What functions note on a pack for one another (piPack +c4: a chain of records, found by the address of their class). A note lives as
// long as its pack. Whoever needs a new kind declares a struct in a header beside the function that writes it (game/funcs).
#include <memory>
#include <vector>

#include "world/state_hash.h"

namespace rerun::world {

struct Note {
    virtual ~Note() = default;
    virtual void state(StateHash&) const = 0;  // everything a step reads
};

class Notes {
public:
    template <typename T>
    const T* find() const {
        for (const auto& note : notes_)
            if (const auto* found = dynamic_cast<const T*>(note.get())) return found;
        return nullptr;
    }
    // Makes it when it is not there
    template <typename T>
    T& get() {
        if (const T* found = find<T>()) return const_cast<T&>(*found);
        notes_.push_back(std::make_unique<T>());
        return static_cast<T&>(*notes_.back());
    }
    template <typename T>
    void remove() {
        std::erase_if(notes_, [](const auto& note) { return dynamic_cast<const T*>(note.get()) != nullptr; });
    }
    void clear() { notes_.clear(); }
    void state(StateHash& h) const {
        h.add(static_cast<uint32_t>(notes_.size()));
        for (const auto& note : notes_) note->state(h);
    }

private:
    std::vector<std::unique_ptr<Note>> notes_;
};

}  // namespace rerun::world
