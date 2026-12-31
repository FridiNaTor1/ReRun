#include "platform/device_login.h"

#ifdef _WIN32
#include <windows.h>
#include <wincred.h>
#elif defined(__APPLE__)
#include <Security/Security.h>
#else
#include <cstdlib>
#include <filesystem>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <SDL.h>
#endif

namespace rerun::platform {
namespace {
bool valid(const std::string& server) {
    return server.size() == 64 && server.find_first_not_of("0123456789abcdef") == server.npos;
}

#if !defined(_WIN32) && !defined(__APPLE__)
// Never use a portable game directory, a save folder or the current directory.
struct PrivateFolder {
    int fd = -1;
    PrivateFolder() {
        char* root = SDL_GetPrefPath("", "ReRun");
        if (!root) return;
        auto folder = std::filesystem::path(root) / "devices";
        SDL_free(root);
        if (!folder.is_absolute()) return;
        mkdir(folder.c_str(), 0700);
        fd = open(folder.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        struct stat st{};
        if (fd >= 0 && (fstat(fd, &st) || st.st_uid != getuid() || (st.st_mode & 077))) {
            close(fd);
            fd = -1;
        }
    }
    ~PrivateFolder() { if (fd >= 0) close(fd); }
};
#endif
}

std::string deviceLogin(const std::string& server) {
    if (!valid(server)) return {};
    std::string result;
#ifdef _WIN32
    PCREDENTIALA entry = nullptr;
    if (CredReadA(("ReRun/" + server).c_str(), CRED_TYPE_GENERIC, 0, &entry)) {
        if (entry->CredentialBlobSize == 32) result.assign(reinterpret_cast<char*>(entry->CredentialBlob), 32);
        CredFree(entry);
    }
#elif defined(__APPLE__)
    CFStringRef pin = CFStringCreateWithCString(nullptr, server.c_str(), kCFStringEncodingASCII);
    const void* keys[]{kSecClass, kSecAttrService, kSecAttrAccount, kSecReturnData};
    const void* values[]{kSecClassGenericPassword, CFSTR("ReRun"), pin, kCFBooleanTrue};
    auto query = CFDictionaryCreate(nullptr, keys, values, 4, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFTypeRef data = nullptr;
    if (SecItemCopyMatching(query, &data) == errSecSuccess) {
        auto bytes = static_cast<CFDataRef>(data);
        if (CFDataGetLength(bytes) == 32) result.assign(reinterpret_cast<const char*>(CFDataGetBytePtr(bytes)), 32);
        CFRelease(data);
    }
    CFRelease(query);
    CFRelease(pin);
#else
    PrivateFolder folder;
    if (folder.fd < 0) return {};
    int fd = openat(folder.fd, server.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return {};
    struct stat st{};
    char bytes[32];
    if (!fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_uid == getuid() && !(st.st_mode & 077) &&
        st.st_size == 32 && read(fd, bytes, sizeof bytes) == 32) result.assign(bytes, 32);
    close(fd);
#endif
    return result;
}

bool keepDeviceLogin(const std::string& server, std::string_view value) {
    if (!valid(server) || (!value.empty() && value.size() != 32)) return false;
#ifdef _WIN32
    std::string target = "ReRun/" + server;
    if (value.empty()) return CredDeleteA(target.c_str(), CRED_TYPE_GENERIC, 0) || GetLastError() == ERROR_NOT_FOUND;
    CREDENTIALA entry{};
    entry.Type = CRED_TYPE_GENERIC;
    entry.TargetName = target.data();
    entry.CredentialBlob = reinterpret_cast<LPBYTE>(const_cast<char*>(value.data()));
    entry.CredentialBlobSize = 32;
    entry.Persist = CRED_PERSIST_LOCAL_MACHINE;
    return CredWriteA(&entry, 0);
#elif defined(__APPLE__)
    CFStringRef pin = CFStringCreateWithCString(nullptr, server.c_str(), kCFStringEncodingASCII);
    const void* keys[]{kSecClass, kSecAttrService, kSecAttrAccount, kSecValueData};
    auto data = CFDataCreate(nullptr, reinterpret_cast<const UInt8*>(value.data()), value.size());
    const void* values[]{kSecClassGenericPassword, CFSTR("ReRun"), pin, data};
    auto query = CFDictionaryCreate(nullptr, keys, values, 3, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    auto status = SecItemDelete(query);
    CFRelease(query);
    bool ok = status == errSecSuccess || status == errSecItemNotFound;
    if (ok && !value.empty()) {
        query = CFDictionaryCreate(nullptr, keys, values, 4, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        ok = SecItemAdd(query, nullptr) == errSecSuccess;
        CFRelease(query);
    }
    CFRelease(data);
    CFRelease(pin);
    return ok;
#else
    PrivateFolder folder;
    if (folder.fd < 0) return false;
    if (value.empty()) return !unlinkat(folder.fd, server.c_str(), 0) || errno == ENOENT;
    auto tmp = server + "." + std::to_string(getpid());
    int fd = openat(folder.fd, tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0) return false;
    bool ok = write(fd, value.data(), value.size()) == 32 && !fsync(fd);
    if (close(fd) || !ok || renameat(folder.fd, tmp.c_str(), folder.fd, server.c_str())) {
        unlinkat(folder.fd, tmp.c_str(), 0);
        return false;
    }
    return true;
#endif
}
}  // namespace rerun::platform
