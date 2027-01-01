#include "world/memory.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <stdexcept>
#include <utility>
#ifdef _WIN32
#include <malloc.h>
#endif

#include "data/disc.h"
#include "platform/pages.h"
#include "world/actor_numbers.h"
#include "world/births.h"
#include "io/text.h"
#include "match_memory.h"
#include "world/picture.h"
#include "world/world.h"

using rerun::matchMemory;

namespace {

// Only programs using world::Memory link this file. The range stays reserved
// for the life of the process. Delete needs no lock and no lookup by thread.
constexpr size_t kRoom = size_t{1} << 30, kChunk = 1 << 20;
constexpr size_t kSlices = sizeof(size_t) >= 8 ? 2 * rerun::match::kMaxPlayers : 1;
constexpr size_t kUnit = __STDCPP_DEFAULT_NEW_ALIGNMENT__, kSmall = 1024 / kUnit;
constinit std::atomic<uintptr_t> base{};
constinit std::array<std::atomic_flag, kSlices> busy{};

struct Block {
    size_t bucket, padding;
};
static_assert(sizeof(Block) <= kUnit);

// Everything that can change the next allocation is in the copy. How much
// memory the OS has enabled can only grow, even when we go back.
struct Heap {
    size_t used = 0, live = 0;
    std::array<void*, kSmall + 20> free{};

    void give(void* p) noexcept {
        Block block;
        std::memcpy(&block, static_cast<std::byte*>(p) - sizeof(Block), sizeof(Block));
        void* start = static_cast<std::byte*>(p) - block.padding;
        if (rerun::world::Memory::strict) std::memset(start, 0xdd, block.bucket < kSmall ? (block.bucket + 1) * kUnit : size_t{1} << (block.bucket - kSmall + 11));
        std::memcpy(start, &free[block.bucket], sizeof(void*));
        free[block.bucket] = start;
        --live;
    }
};

struct Arena {
    std::byte* start;
    size_t enabled;
    Heap& heap() const { return *reinterpret_cast<Heap*>(start); }

    void* take(size_t bytes, size_t alignment) {
        if (bytes > kRoom || alignment > kRoom) throw std::bad_alloc();
        const size_t extra = alignment > kUnit ? alignment - kUnit : 0;
        const size_t need = (bytes ? bytes : 1) + extra;
        // Multiples of the ordinary alignment up to 1 KiB, then powers of two.
        const size_t bucket = need <= 1024 ? (need - 1) / kUnit : kSmall + std::bit_width(need - 1) - 11;
        const size_t room = need <= 1024 ? (bucket + 1) * kUnit : std::bit_ceil(need);
        if (room >= kRoom) throw std::bad_alloc();
        Heap& h = heap();
        auto* p = static_cast<std::byte*>(h.free[bucket]);
        if (p) {
            std::memcpy(&h.free[bucket], p, sizeof(void*));
        } else {
            const size_t end = h.used + kUnit + room;
            if (end > kRoom) throw std::bad_alloc();
            if (end > enabled) {
                const size_t to = (end + kChunk - 1) & ~(kChunk - 1);
                rerun::pages::enable(start + enabled, to - enabled);
                enabled = to;
            }
            p = start + h.used + kUnit;
            h.used = end;
        }
        ++h.live;
        const size_t padding = -reinterpret_cast<uintptr_t>(p) & (alignment - 1);
        const Block block{bucket, padding};
        std::memcpy(p + padding - sizeof(Block), &block, sizeof(Block));
        return p + padding;
    }
};

class Mark {
    void* before_;
public:
    explicit Mark(Arena& arena) : before_(std::exchange(matchMemory, &arena)) {}
    ~Mark() { matchMemory = before_; }
};

void* allocate(size_t bytes, size_t alignment) {
    if (matchMemory) return static_cast<Arena*>(matchMemory)->take(bytes, alignment);
    if (!bytes) bytes = 1;
    for (;;) {
        void* p;
        if (alignment <= kUnit) p = std::malloc(bytes);
#ifdef _WIN32
        else p = _aligned_malloc(bytes, alignment);
#else
        else if (bytes > SIZE_MAX - (alignment - 1)) p = nullptr;
        else p = std::aligned_alloc(alignment, (bytes + alignment - 1) & ~(alignment - 1));
#endif
        if (p) return p;
        if (const auto again = std::get_new_handler()) again();
        else throw std::bad_alloc();
    }
}

void release(void* p, [[maybe_unused]] size_t alignment) noexcept {
    if (!p) return;
    const uintptr_t from = base.load(std::memory_order_relaxed);
    const uintptr_t offset = reinterpret_cast<uintptr_t>(p) - from;
    if (from && offset < kSlices * kRoom) {
        reinterpret_cast<Heap*>(from + (offset & ~(kRoom - 1)))->give(p);
        return;
    }
#ifdef _WIN32
    if (alignment > kUnit) return _aligned_free(p);
#endif
    std::free(p);
}

}  // namespace

void* operator new(size_t n) { return allocate(n, kUnit); }
void* operator new[](size_t n) { return allocate(n, kUnit); }
void* operator new(size_t n, std::align_val_t a) { return allocate(n, size_t(a)); }
void* operator new[](size_t n, std::align_val_t a) { return allocate(n, size_t(a)); }
// Temporary buffers (including stable_sort) also use non-throwing new.
// Some runtimes supply these separately instead of forwarding to throwing new.
void* operator new(size_t n, const std::nothrow_t&) noexcept {
    try { return allocate(n, kUnit); } catch (...) { return nullptr; }
}
void* operator new[](size_t n, const std::nothrow_t& t) noexcept { return ::operator new(n, t); }
void* operator new(size_t n, std::align_val_t a, const std::nothrow_t&) noexcept {
    try { return allocate(n, size_t(a)); } catch (...) { return nullptr; }
}
void* operator new[](size_t n, std::align_val_t a, const std::nothrow_t& t) noexcept { return ::operator new(n, a, t); }
void operator delete(void* p, const std::nothrow_t&) noexcept { release(p, kUnit); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { release(p, kUnit); }
void operator delete(void* p, std::align_val_t a, const std::nothrow_t&) noexcept { release(p, size_t(a)); }
void operator delete[](void* p, std::align_val_t a, const std::nothrow_t&) noexcept { release(p, size_t(a)); }
void operator delete(void* p) noexcept { release(p, kUnit); }
void operator delete[](void* p) noexcept { release(p, kUnit); }
void operator delete(void* p, size_t) noexcept { release(p, kUnit); }
void operator delete[](void* p, size_t) noexcept { release(p, kUnit); }
void operator delete(void* p, std::align_val_t a) noexcept { release(p, size_t(a)); }
void operator delete[](void* p, std::align_val_t a) noexcept { release(p, size_t(a)); }
void operator delete(void* p, size_t, std::align_val_t a) noexcept { release(p, size_t(a)); }
void operator delete[](void* p, size_t, std::align_val_t a) noexcept { release(p, size_t(a)); }

namespace rerun::world {

struct Memory::Slice : Arena {
    size_t index = 0;
    Slice() {
        static std::byte* const range = pages::reserve(kRoom * kSlices);
        base.store(reinterpret_cast<uintptr_t>(range), std::memory_order_relaxed);
        while (index < kSlices && busy[index].test_and_set()) ++index;
        if (index == kSlices) throw std::bad_alloc();
        start = range + index * kRoom;
        enabled = kChunk;
        try {
            pages::enable(start, enabled);
        } catch (...) {
            busy[index].clear();
            throw;
        }
        new (start) Heap;
        heap().used = (sizeof(Heap) + kUnit - 1) & ~(kUnit - 1);
    }

    ~Slice() {
        if (heap().live) {
            std::fprintf(stderr, "%zu allocations outlived their world\n", heap().live);
            std::abort();
        }
        pages::discard(start, enabled);
        busy[index].clear();
    }
};

struct Memory::Actors {
    ActorNumbers numbers;

    explicit Actors(const World& world) : numbers(world) {}

    void bind(const Births& births) {
        for (const auto& event : births.events) {
            const auto source = numbers.number(event.source.get());
            if (!source) continue;  // no corresponding actor in the level
            numbers.born(source, event.name, event.pack.get());
        }
    }
};

ActorNumbers& Memory::actors() {
    if (!actors_) throw std::logic_error("this match does not number actors");
    return actors_->numbers;
}

const ActorNumbers& Memory::actors() const {
    if (!actors_) throw std::logic_error("this match does not number actors");
    return actors_->numbers;
}

struct Memory::Scenery {
    std::shared_ptr<const pita::Pack> source, copy;
};

// A generated model can be a cut half (0x1ba790) or part of the
// arena. Mesh order comes from the pack, independent of object order.
static std::shared_ptr<const pita::Pack> pictureCopy(const pita::Pack& from) {
    auto copy = std::make_shared<pita::Pack>();
    copy->layout = from.layout;
    copy->name = from.name;
    copy->version = from.version;
    copy->flags = from.flags;
    copy->root = from.root;
    copy->frames = from.frames;
    copy->functions = from.functions;
    copy->distances = from.distances;
    copy->film = from.film;
    copy->hidesNear = from.hidesNear;
    copy->gameCube = from.gameCube;
    copy->shadowLength = from.shadowLength;
    for (const auto& object : from.objects) {
        auto& made = copy->objects.emplace_back();
        made.info = object.info;
        made.behaviour = object.behaviour;
        made.name = object.name;
        made.values = object.values;
        made.factoryPacks = object.factoryPacks;
        if (object.keyFrames) made.keyFrames = std::make_unique<pita::KeyFrames>(*object.keyFrames);
        if (object.mesh) made.mesh = std::make_unique<pita::Mesh>(*object.mesh);
    }
    for (const auto* mesh : from.meshes) {
        const auto it = std::ranges::find_if(from.objects, [mesh](const auto& o) { return o.mesh.get() == mesh; });
        copy->meshes.push_back(copy->objects.at(it - from.objects.begin()).mesh.get());
    }
    if (!copy->meshes.empty()) copy->mesh = copy->meshes.front();
    return copy;
}

Memory::Memory(const LevelData& data, const match::MatchSetup& setup, bool numberActors)
    : slice_(std::make_unique<Slice>()) {
    if (const char* wrong = match::problem(setup, data.characters.size())) throw FormatError(wrong);
    try {
        Mark mark(*slice_);
        Births births(numberActors);
        world_ = std::make_unique<World>(data);
        world_->setup.rules = setup.rules;
        world_->load(setup.level);
        world_->start(setup);
        if (numberActors) {
            actors_ = std::make_unique<Actors>(*world_);
            actors_->bind(births);
        }
    } catch (const std::exception& error) {
        // An exception's message can itself have been allocated in the slice.
        throw FormatError(error.what());
    }
    // Pin the sources before the first checkpoint. Their addresses and
    // reference counts then stay valid across every possible restore.
    for (const auto& pack : world_->level->packs) {
        const auto& shape = pack->shared->shape;
        if (shape && std::ranges::find(scenery_, shape, &Scenery::source) == scenery_.end())
            scenery_.push_back({shape, pictureCopy(*shape)});
    }
}

Memory::~Memory() = default;

void Memory::step(std::span<const match::PlayerInput> inputs, std::span<const match::DriverChange> changes) {
    try {
        Mark mark(*slice_);
        Births births{bool(actors_)};
        world_->step(inputs, changes);
        if (actors_) {
            actors_->bind(births);
            if (!(world_->ticks() & 127)) actors_->numbers.discardGone();
        }
    } catch (const std::exception& error) {
        throw std::runtime_error(error.what());
    }
}

void Memory::correct(const std::function<void(World&)>& apply) {
    try {
        Mark mark(*slice_);
        apply(*world_);
        world_->space->softBodies().endStep(true);
        world_->quiet();
    } catch (const std::exception& error) {
        throw std::runtime_error(error.what());
    }
}

void Memory::quiet() {
    Mark mark(*slice_);
    world_->quiet();
}

void Memory::beside(const std::function<void(size_t, Camera&, const std::function<bool(const physics::Ray&, physics::RayHit&)>&)>& with) {
    Mark mark(*slice_);
    world_->besideCamera = with;
}

void Memory::halted(uint32_t steps) {
    Mark mark(*slice_);
    world_->beat.goOn(steps);
}

void Memory::see(Picture& out) const {
    std::vector<std::byte> before;
    if (strict) before.assign(bytes().begin(), bytes().end());
    world_->see(out);
    // Most textures belong to LevelData, but an instance can supply its
    // own (for example fog and rain). World::resource stores those in
    // the slice. A picture, including a copy of it, can outlive the slice.
    const auto keepTextures = [&](auto& effects) {
        for (auto& effect : effects) {
            const auto* from = effect.texture;
            if (!from || reinterpret_cast<uintptr_t>(from) - reinterpret_cast<uintptr_t>(slice_->start) >= used()) continue;
            auto copy = std::make_shared<pita::Object>();
            copy->info = from->info;
            copy->behaviour = from->behaviour;
            copy->values = from->values;
            effect.texture = out.textures.emplace_back(std::move(copy)).get();
        }
    };
    keepTextures(out.rain);
    keepTextures(out.fog);
    keepTextures(out.whirls);
    keepTextures(out.ghosts);
    keepTextures(out.rings);
    keepTextures(out.beams);
    keepTextures(out.flashes);
    keepTextures(out.bolts);
    keepTextures(out.burns);

    // The renderer can retain the model through a restore. A cut half
    // made during play could be a different shape at the same address
    // on a second pass, so only reuse copies of the initial scenery.
    for (auto& shape : out.made) {
        const auto* source = shape.get();
        const auto found = std::ranges::find(scenery_, shape, &Scenery::source);
        shape = found == scenery_.end() ? pictureCopy(*source) : found->copy;
        for (SeenPack& pack : out.packs)
            if (pack.pack == source) pack.pack = shape.get();
    }
    if (strict && !std::ranges::equal(before, bytes())) throw std::logic_error("a picture has changed the match");
}

size_t Memory::used() const { return slice_->heap().used; }
size_t Memory::liveBlocks() const { return slice_->heap().live; }
std::span<const std::byte> Memory::bytes() const { return {slice_->start, used()}; }

std::span<const std::byte> Memory::kept(size_t slot) const {
    const Copy& copy = copies_.at(slot);
    if (!copy.size) throw std::out_of_range("empty world checkpoint");
    return {copy.data.get(), copy.size};
}

void Memory::keep(size_t slot) {
    if (slot >= copies_.max_size()) throw std::out_of_range("world checkpoint number");
    if (slot >= copies_.size()) copies_.resize(slot + 1);
    Copy& copy = copies_[slot];
    if (copy.room < used()) {
        const size_t room = (used() + kChunk - 1) & ~(kChunk - 1);
        copy.data = std::make_unique_for_overwrite<std::byte[]>(room);
        copy.room = room;
    }
    copy.size = used();
    std::memcpy(copy.data.get(), slice_->start, copy.size);
}

void Memory::back(size_t slot) {
    const auto copy = kept(slot);
    std::memcpy(slice_->start, copy.data(), copy.size());
}

}  // namespace rerun::world
