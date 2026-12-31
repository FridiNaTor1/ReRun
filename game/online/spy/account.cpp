// Account channel from FSWLauncher fsw/network/account.cpp, with an explicit server pin.
#include "online/spy/account.h"
#include "platform/tcp.h"

#include <array>
#include <chrono>
#include <cstring>
#include <stdexcept>
#include <openssl/evp.h>
#include <openssl/kdf.h>

namespace rerun::online::spy {
std::string hex(std::string_view data) {
    constexpr char digits[] = "0123456789abcdef";
    std::string out;
    for (unsigned char c : data) {
        out += digits[c >> 4];
        out += digits[c & 15];
    }
    return out;
}

namespace {
using Socket = platform::Tcp;
using Clock = std::chrono::steady_clock;
using Key = std::array<uint8_t, 32>;
constexpr std::string_view magic = "WSA1", info = "WarriorSpy account v1";
constexpr size_t tagSize = 16;

void require(bool ok, const char* why) {
    if (!ok) throw std::runtime_error(why);
}
const unsigned char* bytes(std::string_view s) { return reinterpret_cast<const unsigned char*>(s.data()); }
std::string_view view(const Key& key) { return {reinterpret_cast<const char*>(key.data()), key.size()}; }

struct PrivateKey {
    EVP_PKEY* key = nullptr;
    Key pub{};
    PrivateKey() {
        auto* ctx = EVP_PKEY_CTX_new_id(EVP_PKEY_X25519, nullptr);
        const bool ok = ctx && EVP_PKEY_keygen_init(ctx) == 1 && EVP_PKEY_keygen(ctx, &key) == 1;
        EVP_PKEY_CTX_free(ctx);
        size_t size = pub.size();
        require(ok && EVP_PKEY_get_raw_public_key(key, pub.data(), &size) == 1 && size == 32,
                "WarriorSpy account key unavailable");
    }
    ~PrivateKey() { EVP_PKEY_free(key); }
    PrivateKey(const PrivateKey&) = delete;
    PrivateKey& operator=(const PrivateKey&) = delete;
    Key agree(const uint8_t* other) const {
        EVP_PKEY* theirs = EVP_PKEY_new_raw_public_key(EVP_PKEY_X25519, nullptr, other, 32);
        require(theirs != nullptr, "Invalid WarriorSpy server key");
        Key shared{};
        size_t size = shared.size();
        auto* ctx = EVP_PKEY_CTX_new(key, nullptr);
        const bool ok = ctx && EVP_PKEY_derive_init(ctx) == 1 && EVP_PKEY_derive_set_peer(ctx, theirs) == 1 &&
                        EVP_PKEY_derive(ctx, shared.data(), &size) == 1 && size == 32;
        EVP_PKEY_CTX_free(ctx);
        EVP_PKEY_free(theirs);
        require(ok, "WarriorSpy key agreement failed");
        return shared;
    }
};

std::string sha256(std::string_view data) {
    unsigned char md[EVP_MAX_MD_SIZE];
    unsigned int size = 0;
    require(EVP_Digest(data.data(), data.size(), md, &size, EVP_sha256(), nullptr) == 1 && size == 32,
            "SHA-256 unavailable");
    return {reinterpret_cast<char*>(md), size};
}

std::array<uint8_t, 12> recordNonce(uint64_t counter) {
    std::array<uint8_t, 12> iv{};
    for (int i = 0; i < 8; ++i) iv[4 + i] = uint8_t(counter >> (8 * (7 - i)));
    return iv;
}

// ChaCha20-Poly1305: sealing returns ciphertext + tag; opening returns false on a bad tag.
bool aead(bool seal, const Key& key, uint64_t counter, std::string_view aad, std::string_view in, std::string& out) {
    if (!seal && in.size() < tagSize) return false;
    const auto iv = recordNonce(counter);
    const std::string_view body = seal ? in : in.substr(0, in.size() - tagSize);
    auto* ctx = EVP_CIPHER_CTX_new();
    if (!ctx) return false;
    int n = 0, done = 0;
    std::string result(body.size(), '\0');
    unsigned char tag[tagSize];
    if (!seal) std::memcpy(tag, in.data() + body.size(), tagSize);
    auto* dst = reinterpret_cast<unsigned char*>(result.data());
    bool ok = EVP_CipherInit_ex(ctx, EVP_chacha20_poly1305(), nullptr, nullptr, nullptr, seal) == 1 &&
              EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_AEAD_SET_IVLEN, int(iv.size()), nullptr) == 1 &&
              EVP_CipherInit_ex(ctx, nullptr, nullptr, key.data(), iv.data(), seal) == 1 &&
              (seal || EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_AEAD_SET_TAG, int(tagSize), tag) == 1) &&
              (aad.empty() || EVP_CipherUpdate(ctx, nullptr, &n, bytes(aad), int(aad.size())) == 1) &&
              (body.empty() || EVP_CipherUpdate(ctx, dst, &n, bytes(body), int(body.size())) == 1) &&
              EVP_CipherFinal_ex(ctx, dst + (body.empty() ? 0 : n), &done) == 1 &&
              (!seal || EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_AEAD_GET_TAG, int(tagSize), tag) == 1);
    EVP_CIPHER_CTX_free(ctx);
    if (!ok) return false;
    out = std::move(result);
    if (seal) out.append(reinterpret_cast<char*>(tag), tagSize);
    return true;
}

std::string readExactly(Socket& socket, std::string& buffer, size_t count, Clock::time_point deadline) {
    while (buffer.size() < count) {
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
        require(ms > 0 && socket.ready(int(ms)), "WarriorSpy timed out");
        const auto chunk = socket.read();
        require(!chunk.empty(), "WarriorSpy closed the connection");
        buffer += chunk;
    }
    std::string out = buffer.substr(0, count);
    buffer.erase(0, count);
    return out;
}

void field(std::string& out, std::string_view value) {
    require(value.size() < 256, "Invalid WarriorSpy request");
    out += char(value.size());
    out += value;
}

// One connection of the account channel: the server proves the key it shows, then sealed records with a 2-byte
// length; the client counts its records from 0, the server from 1 (one key per direction).
struct Channel {
    Socket socket;
    std::string buffer;
    Key outbound{}, inbound{};
    uint64_t sent = 0, received = 1;
    Clock::time_point deadline;

    explicit Channel(const Server& server)
        : socket({server.ip, server.account}), deadline(Clock::now() + std::chrono::seconds(30)) {
        PrivateKey ephemeral;
        socket.write(std::string(magic) + std::string(view(ephemeral.pub)));
        const auto hello = readExactly(socket, buffer, 64 + tagSize, deadline);
        Key serverStatic{}, serverEphemeral{};
        std::memcpy(serverStatic.data(), hello.data(), 32);
        std::memcpy(serverEphemeral.data(), hello.data() + 32, 32);
        require(server.pin == hex(view(serverStatic)),
                "The WarriorSpy server's key does not match.");
        const auto transcript = sha256(std::string(magic) + std::string(view(ephemeral.pub)) +
                                       std::string(view(serverStatic)) + std::string(view(serverEphemeral)));
        Key first = ephemeral.agree(serverEphemeral.data()), second = ephemeral.agree(serverStatic.data());
        uint8_t ikm[64], keys[64];
        std::memcpy(ikm, first.data(), 32);
        std::memcpy(ikm + 32, second.data(), 32);
        OPENSSL_cleanse(first.data(), first.size());
        OPENSSL_cleanse(second.data(), second.size());
        size_t keySize = sizeof keys;
        auto* kdf = EVP_PKEY_CTX_new_id(EVP_PKEY_HKDF, nullptr);
        const bool derived = kdf && EVP_PKEY_derive_init(kdf) == 1 && EVP_PKEY_CTX_set_hkdf_md(kdf, EVP_sha256()) == 1 &&
            EVP_PKEY_CTX_set1_hkdf_salt(kdf, bytes(transcript), int(transcript.size())) == 1 &&
            EVP_PKEY_CTX_set1_hkdf_key(kdf, ikm, int(sizeof ikm)) == 1 &&
            EVP_PKEY_CTX_add1_hkdf_info(kdf, bytes(info), int(info.size())) == 1 &&
            EVP_PKEY_derive(kdf, keys, &keySize) == 1 && keySize == sizeof keys;
        EVP_PKEY_CTX_free(kdf);
        OPENSSL_cleanse(ikm, sizeof ikm);
        require(derived, "WarriorSpy key derivation failed");
        std::memcpy(outbound.data(), keys, 32);
        std::memcpy(inbound.data(), keys + 32, 32);
        OPENSSL_cleanse(keys, sizeof keys);
        // The server proves it holds the key shown before any password is sent.
        std::string confirmed;
        require(aead(false, inbound, 0, transcript, std::string_view(hello).substr(64), confirmed) && confirmed.empty(),
                "The WarriorSpy server could not prove its key.");
    }
    ~Channel() {
        OPENSSL_cleanse(outbound.data(), outbound.size());
        OPENSSL_cleanse(inbound.data(), inbound.size());
    }
    void send(std::string plain) {
        std::string sealed;
        const bool ok = aead(true, outbound, sent++, {}, plain, sealed);
        OPENSSL_cleanse(plain.data(), plain.size());
        require(ok && sealed.size() <= 0xffff, "WarriorSpy encryption failed");
        socket.write(std::string{char(sealed.size() >> 8), char(sealed.size() & 255)} + sealed);
    }
    std::string receive(size_t limit) {
        const auto size = readExactly(socket, buffer, 2, deadline);
        const size_t length = size_t(uint8_t(size[0])) << 8 | uint8_t(size[1]);
        require(length >= tagSize && length <= limit + tagSize, "Invalid WarriorSpy reply");
        std::string plain;
        require(aead(false, inbound, received++, {}, readExactly(socket, buffer, length, deadline), plain),
                "Invalid WarriorSpy reply");
        return plain;
    }
};

// status, then (length byte, bytes) fields
std::pair<uint8_t, std::vector<std::string>> fields(const std::string& reply) {
    require(!reply.empty(), "Invalid WarriorSpy reply");
    std::vector<std::string> values;
    for (size_t at = 1; at < reply.size();) {
        const size_t n = uint8_t(reply[at]);
        require(at + 1 + n <= reply.size(), "Invalid WarriorSpy reply");
        values.emplace_back(reply.substr(at + 1, n));
        at += 1 + n;
    }
    return {uint8_t(reply[0]), std::move(values)};
}


}  // namespace

std::string ask(const Server& server, uint8_t operation, const std::vector<std::string_view>& values) {
    Channel channel(server);
    std::string plain(1, char(operation));
    field(plain, "rerun");
    for (auto value : values) field(plain, value);
    require(plain.size() <= 496, "WarriorSpy request too long");
    channel.send(std::move(plain));
    return channel.receive(4096);
}

std::pair<uint8_t, std::vector<std::string>> request(const Server& server, uint8_t operation,
                                                      const std::vector<std::string_view>& values) {
    return fields(ask(server, operation, values));
}

Account account(const Server& server, Operation operation, std::string_view name, std::string_view credential) {
    std::vector<std::string_view> values{name, credential, server.version, server.platform};
    if (operation == Operation::Remember) values.push_back(server.platform);
    if (operation == Operation::Forget) values = {credential};
    auto [status, reply] = request(server, uint8_t(operation), values);
    Account result;
    result.status = status;
    if (status == 10 && reply.size() >= 2) {
        result.newest = reply[0];
        result.minimum = reply[1];
    }
    if (status || operation == Operation::Forget) return result;
    const size_t count = operation == Operation::Create ? 2 : operation == Operation::Remember ? 5 : 4;
    require(reply.size() >= count && !reply[0].empty() && reply[0].find_first_not_of("0123456789") == std::string::npos,
            "Invalid account reply");
    result.id = reply[0];
    result.newest = reply[count - 1];
    if (count >= 4) {
        require(!reply[1].empty() && reply[1].size() <= 30 && reply[2].size() == 32, "Invalid sign-in reply");
        result.name = reply[1];
        result.ticket = reply[2];
    }
    if (count == 5) {
        require(reply[3].size() == 32, "Invalid device reply");
        result.device = reply[3];
    }
    return result;
}

}  // namespace rerun::online::spy
