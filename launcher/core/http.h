#pragma once
// HTTP(S) GET for the update check and the download.
//   Linux: libcurl, loaded at run time from the system (every distribution has it), so the AppImage carries no TLS library and certificate store of its own;
//     without it the curl program.
//   Android: the system's HttpsURLConnection, through the activity (only pages in memory; the system installs packages, not the launcher).
//   Windows: WinHTTP (the system's proxy settings and certificate store).
// Nothing but the address and "ReRun/<version>" as the program's name is sent. After FSWLauncher's launcher/core/http.* (same author).
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace rerun::launcher::net {
namespace fs = std::filesystem;

using Progress = std::function<void(uint64_t done, uint64_t total)>;

struct Request {
    std::string url{};             // http:// or https:// (https only with httpsOnly)
    std::string* body = nullptr;   // the answer in memory (at most maxBody bytes) ...
    fs::path file{};               // ... or written to this file
    size_t maxBody = 4u << 20;
    bool api = false;              // GitHub API: its JSON Accept header and a 30 s total limit
    bool httpsOnly = false;        // refuse plain http and redirects to it
    Progress progress{};
    const std::atomic<bool>* cancel = nullptr;
};

// Whether `url` may be asked at all. Before the first public release, and after onlyHere(), that is only a server on this computer; get() refuses everything else
bool allowed(const std::string& url);
void onlyHere();

// The download. Throws Failure: net_unreachable, net_timeout, net_interrupted, net_refused, net_too_large, net_cannot_write, net_no_curl, net_address, net_not_yet, cancelled
void get(const Request& request);

std::string userAgent();
}  // namespace rerun::launcher::net
