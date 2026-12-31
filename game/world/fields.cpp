#include "world/fields.h"

#include <algorithm>

#include "world/pack.h"

namespace rerun::world {

template <typename T>
const T& Fields::named(std::string_view name) {
    for (size_t i = 0; i < values_.size(); i++)
        if (values_[i].name == name) {
            used_[i] = true;
            if (watcher) watcher->read(name, 0, values_[i], 0, 0);
            if (const T* v = std::get_if<T>(&values_[i].data)) return *v;
            throw FormatError(std::string(what_) + ": field " + std::string(name) + " is of another kind");
        }
    throw FormatError(std::string(what_) + " has no field " + std::string(name));
}

bool Fields::has(std::string_view name) const {
    return std::any_of(values_.begin(), values_.end(), [&](const pita::Value& v) { return v.name == name; });
}

template <typename T>
const T& Fields::at(uint16_t offset) {
    for (const pita::Value& v : values_)
        if (v.name.empty() && v.offset == offset)
            if (const T* data = std::get_if<T>(&v.data)) {
                if (watcher) watcher->read({}, offset, v, 0, 0);
                return *data;
            }
    throw FormatError(std::string(what_) + " has nothing of that kind at " + std::to_string(offset));
}

void Fields::operator()(std::string_view name, int32_t& out) { out = named<int32_t>(name); }
void Fields::operator()(std::string_view name, float& out) { out = named<float>(name); }
void Fields::operator()(std::string_view name, Scalar& out) { out.bits = std::bit_cast<uint32_t>(named<float>(name)); }
void Fields::operator()(std::string_view name, physics::V3& out) { out = named<Vec3>(name); }
void Fields::operator()(std::string_view name, uint8_t& out) { out = static_cast<uint8_t>(named<int32_t>(name)); }
void Fields::operator()(std::string_view name, bool& out) { out = named<bool>(name); }
void Fields::operator()(std::string_view name, std::string& out) { out = named<std::string>(name); }
void Fields::operator()(std::string_view name, std::array<Scalar, 2>& out) {
    const auto& v = named<std::array<float, 2>>(name);
    out = {Scalar{std::bit_cast<uint32_t>(v[0])}, Scalar{std::bit_cast<uint32_t>(v[1])}};
}
void Fields::operator()(std::string_view name, MessageList& out) { out = messages(named<pita::References>(name)); }
void Fields::operator()(std::string_view name, Ref<Object>& out) { out = object(named<pita::Reference>(name).index); }
void Fields::operator()(std::string_view name, Weak<Object>& out) { out = object(named<pita::Reference>(name).index); }

const uint8_t* Fields::bytes(uint16_t offset, size_t size) {
    for (const pita::Value& v : values_) {
        const auto* words = v.name.empty() ? std::get_if<std::vector<uint8_t>>(&v.data) : nullptr;
        if (words && offset >= v.offset && offset + size <= v.offset + words->size()) {
            if (watcher) watcher->read({}, offset, v, static_cast<size_t>(offset - v.offset), size);
            return words->data() + (offset - v.offset);
        }
    }
    throw FormatError(std::string(what_) + " has no bytes at " + std::to_string(offset));
}

physics::V3 Fields::vector(uint16_t offset) {
    return {number(offset), number(static_cast<uint16_t>(offset + 4)), number(static_cast<uint16_t>(offset + 8))};
}
physics::Pose Fields::place(uint16_t offset) {
    const auto turn = [&](int i) { return number(static_cast<uint16_t>(offset + 12 + 4 * i)); };
    return {vector(offset), {turn(0), turn(1), turn(2), turn(3)}};
}
const std::string& Fields::text(uint16_t offset) { return at<std::string>(offset); }
const std::vector<uint8_t>& Fields::data(uint16_t offset) { return at<std::vector<uint8_t>>(offset); }
MessageList Fields::messages(uint16_t offset) { return messages(at<pita::References>(offset)); }
std::vector<Ref<Object>> Fields::list(uint16_t offset) {
    std::vector<Ref<Object>> out;
    for (const uint32_t index : at<pita::References>(offset)) out.emplace_back(object(index));
    return out;
}
Object* Fields::reference(uint16_t offset) { return object(at<pita::Reference>(offset).index); }

std::vector<std::string_view> Fields::unused() const {
    std::vector<std::string_view> out;
    for (size_t i = 0; i < values_.size(); i++)
        if (!values_[i].name.empty() && !used_[i]) out.push_back(values_[i].name);
    return out;
}

Object* Fields::object(uint32_t index) const {
    if (index == pita::kNothing) return nullptr;
    if (index >= objects_.size()) throw FormatError(std::string(what_) + " refers to object " + std::to_string(index));
    return objects_[index].get();
}

MessageList Fields::messages(const pita::References& list) const {
    MessageList out;
    for (const uint32_t index : list) {
        auto* message = as<Message>(object(index));
        if (!message) throw FormatError(std::string(what_) + ": object " + std::to_string(index) + " in a list of messages is none");
        out.emplace_back(message);
    }
    return out;
}

}  // namespace rerun::world
