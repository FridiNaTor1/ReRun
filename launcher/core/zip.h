#pragma once
// Unpacks a ZIP archive (the Windows portable package, for the launcher's self-update: update.h), and packs a small one. Stored and deflate
// entries (zlib), no ZIP64, no encryption: what Python's zipfile and the release workflow write. Every entry's CRC-32
// and size is checked; names that would leave the destination ("..", absolute paths, drive letters) are refused.
#include <atomic>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace rerun::launcher::zip {
// Unpacks `archive` into `dest` (created). False with `error` set on any problem; `dest` may then hold part of it.
bool unpack(const std::filesystem::path& archive, const std::filesystem::path& dest, std::string* error,
            const std::atomic<bool>* cancel = nullptr);
// Names (UTF-8, '/' between folders) and what is in the files, which wait in memory: for less than 4 GiB altogether. False when it cannot be written
bool pack(const std::filesystem::path& archive, const std::vector<std::pair<std::string, std::string>>& files);
}  // namespace rerun::launcher::zip
