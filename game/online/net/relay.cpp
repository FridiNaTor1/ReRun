// WarriorSpy's relay framing, adapted from FSWLauncher fsw/network/link.cpp.
#include "online/net/relay.h"

#include <array>
#include <limits>
#include <stdexcept>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/kdf.h>
#include <cstring>


namespace rerun::online::net {
constexpr size_t relayHeader = 25, relayTag = 16, relayMac = 16;
constexpr size_t relayLimit = kMaxPacket - relayHeader - relayTag - relayMac;
constexpr std::string_view dataHeader = "\xfd\xfc\x1e\x66\x6a\xb2\x02\x44";
using Key = std::array<uint8_t, 32>;

struct Relay::State {
    bool hosting = false;
    std::string cookie;
    void derive(const uint8_t* partner);
    EVP_PKEY* secret = nullptr;
    Key ours{};
    bool ready = false;
    std::string token;
    Key serverKey{}, sendKey{}, receiveKey{};
    uint64_t sent = 0, highest = 0, window = 0;
    ~State() {
        EVP_PKEY_free(secret);
        OPENSSL_cleanse(serverKey.data(), serverKey.size());
        OPENSSL_cleanse(sendKey.data(), sendKey.size());
        OPENSSL_cleanse(receiveKey.data(), receiveKey.size());
    }
};

namespace {
void require(bool ok, const char* why) {
    if (!ok) throw std::runtime_error(why);
}
void putCounter(std::string& out, uint64_t value) {
    for (int i = 7; i >= 0; --i) out += char(value >> (8 * i));
}
uint64_t counterAt(std::string_view data, size_t at) {
    uint64_t value = 0;
    for (size_t i = 0; i < 8; ++i) value = value << 8 | uint8_t(data[at + i]);
    return value;
}
std::array<uint8_t, 12> nonce(bool hostSide, uint64_t counter) {
    std::array<uint8_t, 12> iv{};
    iv[0] = hostSide ? 1 : 0;
    for (int i = 0; i < 8; ++i) iv[4 + i] = uint8_t(counter >> (8 * (7 - i)));
    return iv;
}
bool aead(bool seal, const Key& key, const std::array<uint8_t, 12>& iv, std::string_view aad,
          std::string_view in, std::string& out, uint8_t* tag) {
    auto* ctx = EVP_CIPHER_CTX_new();
    if (!ctx) return false;
    int n = 0, done = 0;
    out.assign(in.size(), '\0');
    auto* dst = reinterpret_cast<unsigned char*>(out.data());
    const auto* src = reinterpret_cast<const unsigned char*>(in.data());
    bool ok = EVP_CipherInit_ex(ctx, EVP_chacha20_poly1305(), nullptr, nullptr, nullptr, seal) == 1 &&
              EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_AEAD_SET_IVLEN, int(iv.size()), nullptr) == 1 &&
              EVP_CipherInit_ex(ctx, nullptr, nullptr, key.data(), iv.data(), seal) == 1 &&
              (seal || EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_AEAD_SET_TAG, int(relayTag), tag) == 1) &&
              EVP_CipherUpdate(ctx, nullptr, &n, reinterpret_cast<const unsigned char*>(aad.data()), int(aad.size())) == 1 &&
              (in.empty() || EVP_CipherUpdate(ctx, dst, &n, src, int(in.size())) == 1) &&
              EVP_CipherFinal_ex(ctx, dst + (in.empty() ? 0 : n), &done) == 1 &&
              (!seal || EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_AEAD_GET_TAG, int(relayTag), tag) == 1);
    EVP_CIPHER_CTX_free(ctx);
    return ok;
}
}  // namespace

Relay::Relay(bool host, std::string cookie) : state(std::make_unique<State>()) {
    require(cookie.size() == 4, "Invalid negotiation cookie");
    state->hosting = host;
    state->cookie = std::move(cookie);
    auto* ctx = EVP_PKEY_CTX_new_id(EVP_PKEY_X25519, nullptr);
    const bool ok = ctx && EVP_PKEY_keygen_init(ctx) == 1 && EVP_PKEY_keygen(ctx, &state->secret) == 1;
    EVP_PKEY_CTX_free(ctx);
    size_t size = 32;
    require(ok && EVP_PKEY_get_raw_public_key(state->secret, state->ours.data(), &size) == 1 &&
            size == 32, "Relay key unavailable");
}

Relay::~Relay() = default;

// Both directions' payload keys from the X25519 secret (HKDF-SHA256, salted
// with the server's session token so each relay session has fresh keys).
void Relay::State::derive(const uint8_t* partner) {
    auto& s = *this;
    EVP_PKEY* theirs = EVP_PKEY_new_raw_public_key(EVP_PKEY_X25519, nullptr, partner, 32);
    require(theirs != nullptr, "Invalid relay key");
    uint8_t shared[32];
    size_t sharedSize = sizeof shared;
    auto* ctx = EVP_PKEY_CTX_new(s.secret, nullptr);
    const bool agreed = ctx && EVP_PKEY_derive_init(ctx) == 1 && EVP_PKEY_derive_set_peer(ctx, theirs) == 1 &&
                        EVP_PKEY_derive(ctx, shared, &sharedSize) == 1 && sharedSize == 32;
    EVP_PKEY_CTX_free(ctx);
    EVP_PKEY_free(theirs);
    require(agreed, "Relay key agreement failed");
    uint8_t keys[64];
    size_t keySize = sizeof keys;
    const std::string info = "WarriorSpy relay rerun" + cookie;
    auto* kdf = EVP_PKEY_CTX_new_id(EVP_PKEY_HKDF, nullptr);
    const bool derived = kdf && EVP_PKEY_derive_init(kdf) == 1 && EVP_PKEY_CTX_set_hkdf_md(kdf, EVP_sha256()) == 1 &&
        EVP_PKEY_CTX_set1_hkdf_salt(kdf, reinterpret_cast<const unsigned char*>(s.token.data()), int(s.token.size())) == 1 &&
        EVP_PKEY_CTX_set1_hkdf_key(kdf, shared, int(sharedSize)) == 1 &&
        EVP_PKEY_CTX_add1_hkdf_info(kdf, reinterpret_cast<const unsigned char*>(info.data()), int(info.size())) == 1 &&
        EVP_PKEY_derive(kdf, keys, &keySize) == 1 && keySize == sizeof keys;
    EVP_PKEY_CTX_free(kdf);
    OPENSSL_cleanse(shared, sizeof shared);
    require(derived, "Relay key derivation failed");
    // The first half seals the host's datagrams, the second the guest's.
    std::memcpy(s.sendKey.data(), keys + (hosting ? 0 : 32), 32);
    std::memcpy(s.receiveKey.data(), keys + (hosting ? 32 : 0), 32);
    OPENSSL_cleanse(keys, sizeof keys);
}

std::string Relay::request() const {
    auto request = std::string(kNatMagic) + char(0x40) + state->cookie + char(state->hosting) + char(0);
    request.append(reinterpret_cast<const char*>(state->ours.data()), state->ours.size());
    return request + "rerun" + char(0);
}

bool Relay::accept(std::string_view packet) {
    auto& s = *state;
    if (s.ready || packet.size() < 85 || !packet.starts_with(kNatMagic) || packet[7] != 0x41 ||
        packet.substr(8, 4) != s.cookie || packet[12] != char(s.hosting)) return false;
    try {
        s.token = packet.substr(13, 8);
        std::memcpy(s.serverKey.data(), packet.data() + 21, 32);
        s.derive(reinterpret_cast<const uint8_t*>(packet.data()) + 53);
    } catch (const std::runtime_error&) {
        s.token.clear();
        return false;
    }
    s.ready = true;
    return true;
}

std::string_view Relay::token() const { return state->token; }

std::string Relay::seal(std::string_view payload) {
    auto& s = *state;
    require(s.sent < std::numeric_limits<uint64_t>::max(), "Relay counter exhausted");
    require(s.ready && payload.size() <= relayLimit, "Relay datagram too large");
    std::string frame = std::string(dataHeader) + s.token + char(s.hosting);
    putCounter(frame, ++s.sent);
    std::string sealed;
    uint8_t tag[relayTag];
    require(aead(true, s.sendKey, nonce(s.hosting, s.sent), frame, payload, sealed, tag), "Relay seal failed");
    frame += sealed;
    frame.append(reinterpret_cast<const char*>(tag), relayTag);
    unsigned char mac[EVP_MAX_MD_SIZE];
    unsigned int macSize = 0;
    require(HMAC(EVP_sha256(), s.serverKey.data(), int(s.serverKey.size()),
                 reinterpret_cast<const unsigned char*>(frame.data()), frame.size(), mac, &macSize) != nullptr,
            "Relay MAC failed");
    frame.append(reinterpret_cast<const char*>(mac), relayMac);
    return frame;
}

std::optional<std::string> Relay::open(std::string_view frame) {
    if (!state->ready || frame.size() < relayHeader + relayTag + relayMac ||
        frame.size() > relayHeader + relayLimit + relayTag + relayMac)
        return std::nullopt;
    auto& s = *state;
    const auto head = frame.substr(0, relayHeader);
    if (head.substr(0, 8) != dataHeader || head.substr(8, 8) != s.token ||
        uint8_t(head[16]) != uint8_t(!s.hosting))
        return std::nullopt;
    const auto counter = counterAt(head, 17);
    // 64-datagram replay window, as reordered UDP still arrives.
    if (!counter || (counter <= s.highest && (s.highest - counter >= 64 || (s.window >> (s.highest - counter)) & 1)))
        return std::nullopt;
    const auto body = frame.substr(relayHeader, frame.size() - relayHeader - relayTag - relayMac);
    uint8_t tag[relayTag];
    std::memcpy(tag, frame.data() + relayHeader + body.size(), relayTag);
    std::string plain;
    if (!aead(false, s.receiveKey, nonce(!s.hosting, counter), head, body, plain, tag)) return std::nullopt;
    if (counter > s.highest) {
        const auto shift = counter - s.highest;
        s.window = shift >= 64 ? 1 : (s.window << shift) | 1;
        s.highest = counter;
    } else s.window |= uint64_t(1) << (s.highest - counter);
    return plain;
}

}  // namespace rerun::online::net
