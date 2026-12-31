#pragma once

#include <array>
#include <cstdint>

#include "online/spy/account.h"

namespace rerun::shell { class Book; struct Record; }

namespace rerun::online::spy {

struct Achievement {
    int64_t earned = 0;  // Unix seconds, zero while locked
    uint32_t progress = 0;
    bool operator==(const Achievement&) const = default;
};

using Achievements = std::array<Achievement, 16>;
void unite(Achievements& local, const Achievements& other);

// The profile owns local. Call sync after sign-in and after each confirmed change.
// A failed exchange leaves the profile intact for the next attempt. The caller
// supplies the device credential for this request only.
uint8_t sync(const Server& server, std::string_view device, Achievements& local);
// For the shell worker. Merge the returned book with the live one on the owner thread.
uint8_t syncBook(const Server& server, std::string_view device, shell::Book& local, int64_t now);
uint8_t syncRecord(const Server& server, std::string_view device, shell::Record& local);
uint8_t readAchievements(const Server& server, std::string_view device, Achievements& local);

}  // namespace rerun::online::spy
