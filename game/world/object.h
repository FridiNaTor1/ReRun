#pragma once
// The base of everything that lives in a world (Dtype, 0x198f90) and the two kinds of reference to it.
// The original counts both kinds in the object (+4): with the last owning reference the object lets go of what it
// holds and counts as gone, its memory stays until the last weak reference is gone too. Kept so, because the moment
// when a thing goes decides what still happens in a step.
#include <cstdint>
#include <utility>

namespace rerun::world {

class World;
class StateHash;
struct Message;
struct Delivery;

class Object {
public:
    explicit Object(World& w);
    virtual ~Object();
    Object(const Object&) = delete;
    Object& operator=(const Object&) = delete;

    World& world;
    // Given in the order of creation and never again
    const uint32_t id;

    // vtable +c. Here: a message for something shared by all copies of a pack finds the copy it came from (0x19cc50)
    virtual void receive(const Message& message, const Delivery& delivery);
    // Builtin command 7: lets go of everything before the end
    virtual void drop() {}
    // Everything that a step can change, in a fixed order
    virtual void state(StateHash&) const {}

    bool gone() const { return gone_; }
    void own() { strong_++; }
    void disown() {
        if (--strong_ == 0 && !gone_) {
            gone_ = true;
            weak_++;
            drop();
            leave();
        }
    }
    void watch() { weak_++; }
    void leave() {
        if (--weak_ == 0 && gone_ && strong_ == 0) delete this;
    }
    Object* next() const { return next_; }

private:
    friend class World;
    Object* next_ = nullptr;  // all of the world's, by id
    Object* previous_ = nullptr;
    uint32_t strong_ = 0, weak_ = 0;
    bool gone_ = false;
};

// Owns
template <typename T>
class Ref {
public:
    Ref() = default;
    Ref(T* p) : p_(p) { take(); }  // NOLINT: from a plain pointer on purpose
    Ref(const Ref& o) : p_(o.p_) { take(); }
    Ref(Ref&& o) noexcept : p_(std::exchange(o.p_, nullptr)) {}
    template <typename U>
    Ref(const Ref<U>& o) : p_(o.get()) {  // NOLINT
        take();
    }
    ~Ref() { release(); }
    Ref& operator=(Ref o) noexcept {
        std::swap(p_, o.p_);
        return *this;
    }
    T* get() const { return p_; }
    T* operator->() const { return p_; }
    T& operator*() const { return *p_; }
    explicit operator bool() const { return p_ != nullptr; }
    bool operator==(const Ref& o) const { return p_ == o.p_; }
    bool operator==(const T* o) const { return p_ == o; }

private:
    void take() {
        if (p_) p_->own();
    }
    void release() {
        if (T* p = std::exchange(p_, nullptr)) p->disown();
    }
    T* p_ = nullptr;
};

// Knows; nothing when the thing is gone
template <typename T>
class Weak {
public:
    Weak() = default;
    Weak(T* p) : p_(p) { take(); }  // NOLINT
    Weak(const Weak& o) : p_(o.p_) { take(); }
    Weak(Weak&& o) noexcept : p_(std::exchange(o.p_, nullptr)) {}
    ~Weak() {
        if (p_) p_->leave();
    }
    Weak& operator=(Weak o) noexcept {
        std::swap(p_, o.p_);
        return *this;
    }
    T* get() const { return p_ && !p_->gone() ? p_ : nullptr; }
    T* operator->() const { return get(); }
    T& operator*() const { return *get(); }
    explicit operator bool() const { return get() != nullptr; }
    bool operator==(const T* o) const { return get() == o; }

private:
    void take() {
        if (p_) p_->watch();
    }
    T* p_ = nullptr;
};

// 0x199160: the object as this class, or nothing
template <typename T, typename U>
T* as(U* object) {
    return object && !object->gone() ? dynamic_cast<T*>(object) : nullptr;
}

}  // namespace rerun::world
