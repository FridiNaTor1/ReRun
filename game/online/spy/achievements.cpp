#include "online/spy/achievements.h"

#include "shell/achievements.h"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace rerun::online::spy {
namespace {

constexpr uint8_t kRead = 128, kMerge = 129;
constexpr size_t kRecord = 13;

using Wins = std::array<uint8_t, 70>;

// Fixed HD IDs and the part names from shell/achievement_list.cpp. Only the
// grouped award distinguishes drivers. Unknown entries stay in the local book.
template<class F>
void eachPart(size_t id, F visit) {
    size_t offset;
    switch (id) {
    case 0: offset = 0; break;
    case 2: offset = 5; break;
    case 3: offset = 10; break;
    case 4: offset = 15; break;
    case 5: offset = 20; break;
    case 6: offset = 65; break;
    default: return;
    }
    constexpr std::array modes{"flags", "race", "smacks"};
    for (int driver = 0; driver < (id == 5 ? 10 : 1); ++driver) {
        for (int mode = 0; mode < 3; ++mode) {
            if (id >= 2 && id <= 4 && size_t(mode) != 4 - id) continue;
            for (int i = 0; i < (id == 6 ? 3 : 12); ++i) {
                auto word = std::string(modes[mode]) + "-" + std::to_string(i / 3 + 1) + "-" + std::to_string(i % 3 + 1);
                if (id == 5) word = std::to_string(driver) + "/" + word;
                int bit = driver * 36 + mode * 12 + i;
                visit(word, offset + bit / 8, uint8_t(1u << (bit % 8)));
            }
        }
    }
}

Achievements recordsOf(const shell::Book& book, Wins& wins) {
    Achievements records{};
    auto& list = shell::achievements();
    for (size_t id = 0; id < std::min(records.size(), list.size()); ++id) {
        auto& award = list[id];
        auto& entry = book[award.id];
        auto progress = award.kind == shell::Achievement::Kind::Count ? entry.count : book.progress(award);
        records[id] = {entry.achieved.value_or(0), uint32_t(progress)};
        eachPart(id, [&](const std::string& word, size_t index, uint8_t mask) {
            if (entry.parts.contains(word)) wins[index] |= mask;
        });
    }
    return records;
}

uint8_t exchange(const Server& server, std::string_view device, Achievements& local, uint8_t op, Wins* wins = nullptr) {
    if (device.size() != 32) throw std::invalid_argument("Invalid WarriorSpy device");
    std::vector<std::string_view> fields{{}, device};
    std::string records;
    if (op == kMerge) {
        for (size_t id = 0; id < local.size(); ++id) {
            auto [earned, progress] = local[id];
            if (!earned && !progress) continue;
            if (earned < 0) throw std::invalid_argument("Invalid achievement date");
            records += char(id);
            for (int i = 7; i >= 0; --i) records += char(earned >> (8 * i));
            for (int i = 3; i >= 0; --i) records += char(progress >> (8 * i));
        }
        fields.push_back(records);
        if (wins) fields.emplace_back(reinterpret_cast<const char*>(wins->data()), wins->size());
    }
    auto [status, result] = request(server, op, fields);
    if (status) return status;
    if (result.empty() || result[0].size() % kRecord || result[0].size() > kRecord * local.size())
        throw std::runtime_error("Invalid achievement list");
    Achievements received{};
    int previous = -1;
    auto& bytes = result[0];
    for (size_t i = 0; i < bytes.size(); i += kRecord) {
        auto id = uint8_t(bytes[i]);
        if (id >= local.size() || id <= previous || uint8_t(bytes[i + 1]) > 127)
            throw std::runtime_error("Invalid achievement");
        previous = id;
        auto& [earned, progress] = received[id];
        for (size_t j = 1; j <= 8; ++j) earned = earned * 256 + uint8_t(bytes[i + j]);
        for (size_t j = 9; j < kRecord; ++j) progress = progress << 8 | uint8_t(bytes[i + j]);
    }
    if (wins && result.size() >= 2) {
        if (result[1].size() != wins->size()) throw std::runtime_error("Invalid achievement parts");
        for (size_t i = 0; i < wins->size(); ++i) (*wins)[i] |= uint8_t(result[1][i]);
    }
    unite(local, received);
    return 0;
}

}  // namespace

void unite(Achievements& local, const Achievements& other) {
    for (size_t i = 0; i < local.size(); ++i) {
        auto& current = local[i];
        auto incoming = other[i];
        current.progress = std::max(current.progress, incoming.progress);
        if (incoming.earned > 0 && (!current.earned || incoming.earned < current.earned)) current.earned = incoming.earned;
    }
}

uint8_t sync(const Server& server, std::string_view device, Achievements& local) {
    return exchange(server, device, local, kMerge);
}

uint8_t syncBook(const Server& server, std::string_view device, shell::Book& local, int64_t now) {
    Wins wins{};
    auto records = recordsOf(local, wins);
    if (auto status = exchange(server, device, records, kMerge, &wins)) return status;
    auto& list = shell::achievements();
    shell::Book incoming;
    for (size_t id = 0; id < std::min(records.size(), list.size()); ++id) {
        auto [earned, progress] = records[id];
        if (!earned && !progress) continue;
        shell::Gain gain{0, id};
        if (list[id].kind == shell::Achievement::Kind::Count)
            gain.count = int(std::min(progress, uint32_t(std::numeric_limits<int>::max())));
        eachPart(id, [&](const std::string& word, size_t index, uint8_t mask) {
            if (wins[index] & mask) gain.parts.insert(word);
        });
        incoming.add(list[id], gain, earned ? earned : now);
    }
    local.merge(incoming);
    local.settle(list, now);
    // A union of two partial sets can earn the award for the first time.
    auto merged = recordsOf(local, wins);
    if (merged != records) return exchange(server, device, merged, kMerge, &wins);
    return 0;
}

uint8_t syncRecord(const Server& server, std::string_view device, shell::Record& local) {
    if (device.size() != 32) throw std::invalid_argument("Invalid WarriorSpy device");
    // Operation 130. All bits on the wire are positive, including unlocks.
    const auto fields = [](shell::Record& r, auto visit) {
        for (auto& arenas : r.lockedArenas) visit(arenas, true);
        visit(r.lockedWeapons, true);
        visit(r.lockedCharacters, true);
        visit(r.lockedLooks, true);
        visit(r.films, false);
        for (auto& driver : r.won) for (auto& wins : driver) visit(wins, false);
    };
    std::string bytes;
    fields(local, [&](uint32_t word, bool locked) {
        if (locked) word = ~word;
        for (int i = 3; i >= 0; --i) bytes += char(word >> (8 * i));
    });
    auto [status, reply] = request(server, 130, {{}, device, bytes});
    if (status) return status;
    if (reply.size() != 1 || reply.front().size() != bytes.size()) throw std::runtime_error("Invalid profile reply");
    size_t at = 0;
    fields(local, [&](uint32_t& word, bool locked) {
        uint32_t bits = 0;
        for (int i = 0; i < 4; ++i) bits = bits << 8 | uint8_t(reply.front()[at++]);
        if (locked) word &= ~bits;
        else word |= bits;
    });
    return 0;
}

uint8_t readAchievements(const Server& server, std::string_view device, Achievements& local) {
    return exchange(server, device, local, kRead);
}

}  // namespace rerun::online::spy
