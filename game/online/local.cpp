#include "online/local.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <optional>
#include <thread>
#include <openssl/rand.h>

#include "io/text.h"
#include "online/net/udp.h"
#include "online/service.h"
#include "online/session/timeline.h"
#include "platform/vk_display.h"
#include "platform/window.h"
#include "play/controls.h"
#include "view/match_view.h"
#include "online/content.h"

namespace rerun::online {
namespace {
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
constexpr uint32_t kLoopback = 0x7f000001;
constexpr std::string_view kAddress = "127.0.0.1:";

platform::Address localAddress(std::string_view text) {
    if (text.starts_with(kAddress)) {
        text.remove_prefix(kAddress.size());
        uint16_t port = 0;
        const auto end = text.data() + text.size();
        auto parsed = std::from_chars(text.data(), end, port);
        if (parsed.ec == std::errc{} && parsed.ptr == end && port) return {kLoopback, port};
    }
    throw std::invalid_argument("Local play needs 127.0.0.1:PORT");
}

// On loopback only, exchange the two offers directly. The host supplies
// the READY envelopes normally supplied by the staging server. No account
// identity is implied. The game socket uses the usual encrypted route.
class Pair {
public:
    Pair(bool host, platform::Address address)
        : socket(host ? 0 : 1, host ? address : platform::Address{kLoopback, 0}), remote(address), hosting(host) {}

    std::string connect(std::string arena) {
        auto route = std::make_unique<net::Relay>(hosting, "pair");
        const auto request = route->request();
        const auto deadline = Clock::now() + 30s;
        auto retry = Clock::now();
        while (Clock::now() < deadline) {
            if (!hosting && Clock::now() >= retry) {
                socket.socket().send(remote, request);
                retry = Clock::now() + 200ms;
            }
            const auto msg = socket.socket().read();
            if (!msg) {
                std::this_thread::sleep_for(2ms);
                continue;
            }
            if (msg->from.ip != kLoopback) continue;
            const auto& bytes = msg->bytes;
            if (hosting) {
                if (bytes.size() != request.size() || !bytes.starts_with(request.substr(0, 12)) || bytes[12]) continue;
                std::string ready = std::string(net::kNatMagic) + "\x41pair";
                ready.resize(53);
                if (RAND_bytes(reinterpret_cast<unsigned char*>(ready.data() + 13), 40) != 1) throw std::runtime_error("Local negotiation failed");
                response = ready + request.substr(14, 32) + arena;
                ready[12] = 1;
                if (!route->accept(ready + bytes.substr(14, 32))) throw std::runtime_error("Invalid guest offer");
                remote = msg->from;
                offer = bytes;
                socket.socket().send(remote, response);
            } else {
                if (msg->from != remote || bytes.size() <= 85 || bytes.size() > 340) continue;
                const auto level = bytes.substr(85);
                if (level.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") != std::string::npos)
                    throw std::runtime_error("Invalid level name");
                if (!route->accept(bytes)) continue;
                arena = level;
            }
            if (!socket.add(hosting ? 1 : 0, remote, std::move(route))) break;
            return arena;
        }
        throw std::runtime_error("No local peer within 30 seconds");
    }

    void poll(uint64_t now) {
        socket.poll(now, [&](const platform::Datagram& msg) {
            if (hosting && msg.from == remote && msg.bytes == offer) socket.socket().send(remote, response);
        });
    }

    Udp socket;
private:
    platform::Address remote;
    bool hosting;
    std::string offer, response;
};

struct Target {
    gpu::Handle colour = 0, depth = 0;
    gpu::Rect rect{};
    void draw(view::MatchView& view, const view::ViewerOptions& wanted, float fraction) {
        auto& device = gpu::Get();
        int width = 0, height = 0;
        vk::targetSize(&width, &height);
        if (width != rect.w || height != rect.h) {
            if (colour) device.DestroyTexture(colour), device.DestroyTexture(depth);
            gpu::TextureInfo info;
            info.width = width;
            info.height = height;
            info.target = info.scene = true;
            colour = device.CreateTexture(info, nullptr, "picture");
            info.format = gpu::Format::Depth;
            info.discardDepth = true;
            depth = device.CreateTexture(info, nullptr, "depth");
            rect = {0, 0, width, height};
        }
        device.Begin();
        device.SetTarget(colour, depth);
        device.SetViewport(rect);
        device.Clear(7, 0xff000000, 1, 0);
        view::MatchView::Look look;
        look.samples = wanted.samples;
        look.hdLighting = wanted.hdLighting;
        view.draw(rect, look);
        device.End(colour);
        device.SetFraction(fraction);
        if (!vk::frame()) throw std::runtime_error("Failed to display local match");
    }
};
}  // namespace

struct LocalRoom::Impl {
    Pair pair;
    std::shared_ptr<const LevelData> level;
    std::unique_ptr<Service> service;
    std::optional<uint64_t> start;

    Impl(const Disc& disc, const LocalOptions& options, const view::ViewerOptions& wanted)
        : pair(options.hosting, localAddress(options.address)) {
        const bool host = options.hosting;
        const auto arena = pair.connect(wanted.match.level);
        const bool later = disc.hasLaterWeapons() && !(host && options.original);
        if (!later && sameText(arena, "rh_sp4_arena")) throw std::runtime_error(std::string(lobby::reason(lobby::Admission::BossBash)));
        level = std::make_shared<LevelData>(disc.level(arena, later ? ArenaContent::Later : ArenaContent::Xbox));
        auto& link = pair.socket.link();
        const std::string edition = disc.layout() == pita::Layout::HD ? "ps3" : disc.layout() == pita::Layout::Xbox ? "xbox" : "ps2";
        world::StateHash hash;
        addContent(hash, *level);
        lobby::Settings config{"local-1", later ? "ps2" : "xbox", std::to_string(hash.value()), arena};
        config.mode = wanted.match.mode, config.variant = wanted.match.variant;
        config.rules = wanted.match.rules;
        if (!wanted.match.players.empty()) config.difficulty = wanted.match.players.front().difficulty;
        config.sameEditionOnly = options.sameEditionOnly;
        const std::vector<std::string> names{"Host", "Guest"};
        auto name = names[link.self()];
        lobby::Member me{link.self(), name, {{name}}, false, false, edition, false, disc.hasLaterWeapons() ? "ps2" : "xbox"};
        service = host ? std::make_unique<Service>(link, me, config) : std::make_unique<Service>(link, 0, me, config);
        service->staging({{0, names[0]}, {1, names[1]}}, names);
    }
};

LocalRoom::LocalRoom(const Disc& disc, const LocalOptions& options, const view::ViewerOptions& wanted)
    : impl_(std::make_unique<Impl>(disc, options, wanted)) {}
LocalRoom::~LocalRoom() = default;
Service& LocalRoom::service() { return *impl_->service; }
std::shared_ptr<const LevelData> LocalRoom::level() const { return impl_->level; }

void LocalRoom::poll(uint64_t nowMs) {
    if (!impl_->start) impl_->start = nowMs;
    impl_->pair.poll(nowMs - *impl_->start);
    const auto other = service().state().self == 0 ? 1 : 0;
    if (impl_->pair.socket.link().state(other) == State::TimedOut) throw std::runtime_error("Local peer timed out");
}

int localMatch(const Disc& disc, const LocalOptions& options, const view::ViewerOptions& wanted) {
    LocalRoom room(disc, options, wanted);
    auto& service = room.service();
    auto level = room.level();
    const bool host = options.hosting;
    const std::string name = host ? "Host" : "Guest";
    auto car = size_t(service.state().self);
    if (!wanted.drivers.empty()) car = level->character(wanted.drivers.front()).value_or(level->characters.size());
    if (car >= level->characters.size() || wanted.drivers.size() > 1) throw std::invalid_argument("Choose one local driver");
    view::Flat flat(disc);
    view::MatchView view(disc, flat);
    Target target;
    shell::ControlSettings bindings;
    play::Controls controls(1, bindings);
    const auto& state = service.state();
    const auto start = Clock::now();
    uint64_t last = 0, shown = 0;
    bool returnToLobby = false;
    size_t reported = 0;
    bool chose = false;
    for (;;) {
        if (!options.hidden) {
            input::beginFrame();
            for (SDL_Event event; SDL_PollEvent(&event);) {
                if (event.type == SDL_QUIT) return 0;
                if (window::handleEvent(event)) {
                    int w, h;
                    window::drawableSize(&w, &h);
                    vk::resize(w, h);
                }
                input::handleEvent(event);
                controls.look();
            }
            if (input::pressed(SDL_SCANCODE_ESCAPE)) return 0;
        }
        const auto now = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count());
        room.poll(now);
        if (state.phase != Phase::Playing && state.phase != Phase::Results && now > 30000) throw std::runtime_error("Local lobby timed out");
        const auto hands = !options.hidden && service.timeline() ? controls.take() : std::vector<match::PlayerInput>{};
        service.advance(static_cast<uint32_t>(now - last), hands);
        last = now;
        if (state.phase == Phase::Failed) throw std::runtime_error(state.error);
        if (state.phase == Phase::Lobby && returnToLobby) {
            service.advance(0);
            return 0;
        }
        if (state.phase == Phase::Lobby) {
            if (!chose) chose = service.choose(0, static_cast<match::CharacterId>(car), 0, true);
            if (host && state.room.members.size() == 2 && state.room.allReady()) service.start(wanted.match.seed, false);
        }
        if (state.phase == Phase::Loading && !service.timeline()) {
            if ((level->arenaContent() == ArenaContent::Xbox) != state.original()) level = service.load(disc);
            else if (!service.loaded(level)) throw std::runtime_error(state.error);
            if (!level) throw std::runtime_error(state.error);
            controls.overdrive = state.setup.rules.overdrive();
            view.start(*level, state.setup, {{state.local.at(0), 0}});
        }
        if (state.phase == Phase::Playing || state.phase == Phase::Results) {
            const auto& line = *service.timeline();
            const auto& hashes = line.recording().hashes;
            while (reported < hashes.size()) {
                std::printf("second %zu %016llx%s\n", reported + 1, static_cast<unsigned long long>(hashes[reported]), state.following ? " following" : "");
                ++reported;
            }
            const bool end = state.phase == Phase::Results || (options.steps && line.steps() >= options.steps);
            if (!options.hidden || end) {
                if (!shown || line.effects().advanced) view.step(line.picture()), shown = now + 1;
                target.draw(view, wanted, end ? 1.f : std::min(1.f, static_cast<float>(now + 1 - shown) * 0.03f));
            }
            if (end && !returnToLobby) {
                std::printf("%s %u confirmed steps, %zu seats\n", name.c_str(), line.steps(), state.setup.players.size());
                if (!options.screenshot.empty() && !vk::screenshot(options.screenshot)) return 1;
                if (state.phase == Phase::Results) {
                    returnToLobby = service.back();
                    continue;
                }
                // Serve the final acknowledgements and any retransmits.
                for (unsigned i = 0; i < 100 && state.phase != Phase::Lobby; ++i) {
                    std::this_thread::sleep_for(2ms);
                    room.poll(now + 2 * (i + 1));
                    service.advance(2);
                }
                return 0;
            }
        }
        if (options.hidden || state.phase != Phase::Playing) std::this_thread::sleep_for(2ms);
    }
}
}  // namespace rerun::online
