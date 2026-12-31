#pragma once
// Fills the members of functions and messages from what a file holds for them.
#include <array>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "io/byte_reader.h"
#include "pita/pack.h"
#include "world/message.h"
#include "world/object.h"

namespace rerun::world {

class Fields {
public:
    Fields(const std::vector<pita::Value>& values, const std::vector<Ref<Object>>& objects, std::string_view what,
           std::span<const pita::SpeedLine> speedLines = {})
        : values_(values), objects_(objects), what_(what), speedLines_(speedLines), used_(values.size()) {
        if (watcher) watcher->open(what_);
    }

    // For tools that compare installations: told of everything that a match reads, in its order
    struct Watcher {
        virtual ~Watcher() = default;
        virtual void open(std::string_view what) = 0;
        virtual void read(std::string_view name, uint16_t offset, const pita::Value& value, size_t from, size_t size) = 0;  // bytes `from` on of a block
    };
    static inline thread_local Watcher* watcher = nullptr;

    // Named fields of a behaviour
    bool has(std::string_view name) const;  // for fields that only the later versions' classes have
    void operator()(std::string_view name, int32_t& out);
    void operator()(std::string_view name, float& out);
    void operator()(std::string_view name, Scalar& out);  // a number that may be a signal
    void operator()(std::string_view name, physics::V3& out);
    void operator()(std::string_view name, uint8_t& out);
    void operator()(std::string_view name, bool& out);
    void operator()(std::string_view name, std::string& out);
    void operator()(std::string_view name, std::array<Scalar, 2>& out);
    void operator()(std::string_view name, MessageList& out);
    void operator()(std::string_view name, Ref<Object>& out);  // textures, sounds
    void operator()(std::string_view name, Weak<Object>& out);

    // Fields of the engine's own classes, by their offset in the original's object
    uint32_t word(uint16_t offset) { return le32(bytes(offset, 4)); }
    uint16_t half(uint16_t offset) { return le16(bytes(offset, 2)); }
    uint8_t byte(uint16_t offset) { return bytes(offset, 1)[0]; }
    float number(uint16_t offset) { return leFloat(bytes(offset, 4)); }
    physics::V3 vector(uint16_t offset);
    physics::Pose place(uint16_t offset);
    const std::string& text(uint16_t offset);
    const std::vector<uint8_t>& data(uint16_t offset);
    MessageList messages(uint16_t offset);
    std::vector<Ref<Object>> list(uint16_t offset);
    Object* reference(uint16_t offset);

    std::span<const pita::SpeedLine> speedLines() const { return speedLines_; }  // only of dwSpeedLiner

    // Named fields that nobody asked for: a class that forgets one is a mistake
    std::vector<std::string_view> unused() const;

private:
    template <typename T>
    const T& named(std::string_view name);
    template <typename T>
    const T& at(uint16_t offset);
    const uint8_t* bytes(uint16_t offset, size_t size);
    Object* object(uint32_t index) const;
    MessageList messages(const pita::References& list) const;

    const std::vector<pita::Value>& values_;
    const std::vector<Ref<Object>>& objects_;
    std::string_view what_;
    std::span<const pita::SpeedLine> speedLines_;
    std::vector<bool> used_;
};

}  // namespace rerun::world
